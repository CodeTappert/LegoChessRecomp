#include "midi_soft.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The host audio mixer (dsound.c); the platform MIDI backend does not expose
 * these, but the software synth is part of the same host. */
int  hle_audio_stream_open(int rate, int channels);
void hle_audio_stream_push(int id, const int16_t *pcm, int frames);
int  hle_audio_stream_queued(int id);
void hle_audio_stream_gain(int id, float gain);
void hle_audio_stream_set_bus(int id, int bus);
void hle_audio_stream_close(int id);

#define SYNTH_RATE        44100
#define SYNTH_BLOCK       256
#define SYNTH_MAX_VOICES  48
#define SYNTH_QUEUE_TARGET 4096
#define SYNTH_WAVE_SIZE   2048
#define SYNTH_PI          3.14159265358979323846

#define MOM_DONE          0x3C9u
#define MOM_POSITIONCB    0x3CAu
#define MHDR_PREPARED     0x00000002u
#define MHDR_INQUEUE      0x00000004u
#define MHDR_DONE         0x00000001u
#define MEVT_F_CALLBACK   0x40000000u
#define MEVT_F_LONG       0x80000000u

enum { WAVE_SINE, WAVE_SAW, WAVE_SQUARE, WAVE_TRIANGLE };
enum { ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };
enum { EVENT_SHORT, EVENT_DONE, EVENT_CALLBACK };

typedef struct {
    int wave_a, wave_b;
    float harm_b, mix_b;
    float attack, decay, sustain, release;
    float gain;
    int noise;
} instrument;

/* One preset per General MIDI family.  It is deliberately modest: sine/saw/
 * square/triangle tables, a short attack and a simple ADSR envelope. */
static const instrument g_instruments[16] = {
    /* piano */      {WAVE_SINE, WAVE_SINE, 2.0f, 0.30f, 0.002f, 0.35f, 0.05f, 0.15f, 0.85f, 0},
    /* chromatic */  {WAVE_SINE, WAVE_SINE, 3.0f, 0.22f, 0.002f, 0.30f, 0.02f, 0.12f, 0.80f, 0},
    /* organ */      {WAVE_SINE, WAVE_SQUARE, 2.0f, 0.22f, 0.010f, 0.18f, 0.80f, 0.10f, 0.75f, 0},
    /* guitar */     {WAVE_SINE, WAVE_SAW, 2.0f, 0.25f, 0.002f, 0.28f, 0.02f, 0.12f, 0.80f, 0},
    /* bass */       {WAVE_SINE, WAVE_SQUARE, 1.0f, 0.25f, 0.010f, 0.20f, 0.45f, 0.10f, 0.90f, 0},
    /* strings */    {WAVE_SINE, WAVE_SAW, 2.0f, 0.18f, 0.060f, 0.20f, 0.72f, 0.20f, 0.70f, 0},
    /* ensemble */   {WAVE_SINE, WAVE_TRIANGLE, 2.0f, 0.30f, 0.080f, 0.20f, 0.75f, 0.20f, 0.70f, 0},
    /* brass */      {WAVE_SINE, WAVE_SAW, 2.0f, 0.25f, 0.040f, 0.18f, 0.65f, 0.15f, 0.80f, 0},
    /* reed */       {WAVE_SINE, WAVE_SQUARE, 2.0f, 0.22f, 0.020f, 0.18f, 0.70f, 0.10f, 0.75f, 0},
    /* pipe */       {WAVE_SINE, WAVE_TRIANGLE, 2.0f, 0.25f, 0.030f, 0.18f, 0.80f, 0.20f, 0.75f, 0},
    /* synth lead */ {WAVE_SAW, WAVE_SQUARE, 1.0f, 0.30f, 0.005f, 0.12f, 0.65f, 0.10f, 0.75f, 0},
    /* synth pad */  {WAVE_SINE, WAVE_TRIANGLE, 1.0f, 0.40f, 0.150f, 0.30f, 0.80f, 0.30f, 0.65f, 0},
    /* fx */         {WAVE_SINE, WAVE_SAW, 2.0f, 0.30f, 0.010f, 0.20f, 0.30f, 0.20f, 0.65f, 0},
    /* ethnic */     {WAVE_SINE, WAVE_SAW, 2.0f, 0.22f, 0.005f, 0.22f, 0.08f, 0.15f, 0.75f, 0},
    /* percussive */ {WAVE_SINE, WAVE_SINE, 1.0f, 0.00f, 0.001f, 0.10f, 0.00f, 0.05f, 0.70f, 1},
    /* sfx */        {WAVE_SINE, WAVE_SAW, 2.0f, 0.40f, 0.001f, 0.25f, 0.00f, 0.10f, 0.65f, 1},
};

typedef struct synth_event {
    struct synth_event *next;
    double time;
    uint32_t header;
    uint32_t bytes;
    uint32_t offset;
    uint32_t event;
    uint32_t kind;
    uint32_t callback;
} synth_event;

typedef struct {
    int active;
    int channel;
    int note;
    int wave_a, wave_b;
    float mix_b;
    double phase_a, phase_b;
    double inc_a, inc_b;
    float env;
    int stage;
    float attack_inc;
    float decay_coeff;
    float release_coeff;
    float sustain;
    float amp;
    float gl, gr;
    int noise;
    uint32_t rng;
    uint32_t age;
} synth_voice;

struct midi_soft {
    midi_host_event_fn event;
    void *user;
    pthread_t thread;
    pthread_mutex_t lock;
    int thread_started;
    int stop;
    int paused;
    int started;
    int reset_pending;
    int audio;
    uint32_t division;
    double parse_time;
    double parse_tempo;
    double render_time;
    uint32_t volume;
    uint64_t rendered_frames;
    uint32_t voice_age;
    float wave[4][SYNTH_WAVE_SIZE];
    synth_event *head, *tail;
    synth_voice voices[SYNTH_MAX_VOICES];
    uint8_t channel_program[16];
    float channel_volume[16];
    float channel_expression[16];
    float channel_pan[16];
    float channel_bend[16];
    FILE *wav;
    uint32_t wav_bytes;
};

static int media_trace(void) {
    return getenv("LEGOCHESS_MEDIA_TRACE") != NULL;
}

static void wave_init(midi_soft *s) {
    for (int i = 0; i < SYNTH_WAVE_SIZE; ++i) {
        double p = (double)i / SYNTH_WAVE_SIZE;
        s->wave[WAVE_SINE][i] = (float)sin(2.0 * SYNTH_PI * p);
        s->wave[WAVE_SAW][i] = (float)(2.0 * (p < 0.5 ? p : p - 1.0));
        s->wave[WAVE_SQUARE][i] = p < 0.5 ? 1.0f : -1.0f;
        s->wave[WAVE_TRIANGLE][i] = (float)(4.0 * fabs(p - 0.5) - 1.0);
    }
}

static float wave_at(const midi_soft *s, int wave, double phase) {
    uint32_t index = (uint32_t)((phase - floor(phase)) * SYNTH_WAVE_SIZE);
    return s->wave[wave & 3][index & (SYNTH_WAVE_SIZE - 1)];
}

static synth_voice *voice_find(midi_soft *s, int channel, int note) {
    for (int i = 0; i < SYNTH_MAX_VOICES; ++i) {
        synth_voice *v = &s->voices[i];
        if (v->active && v->channel == channel && v->note == note)
            return v;
    }
    return NULL;
}

static synth_voice *voice_alloc(midi_soft *s) {
    synth_voice *oldest = NULL;
    for (int i = 0; i < SYNTH_MAX_VOICES; ++i) {
        if (!s->voices[i].active) return &s->voices[i];
        if (!oldest || s->voices[i].age < oldest->age) oldest = &s->voices[i];
    }
    return oldest;
}

static void set_adsr(synth_voice *v, float attack, float decay, float sustain,
                     float release) {
    if (attack < 0.001f) attack = 0.001f;
    if (decay < 0.001f) decay = 0.001f;
    if (release < 0.001f) release = 0.001f;
    v->attack_inc = 1.0f / (attack * SYNTH_RATE);
    v->decay_coeff = expf(-1.0f / (decay * SYNTH_RATE));
    v->release_coeff = expf(-1.0f / (release * SYNTH_RATE));
    v->sustain = sustain;
    v->stage = ENV_ATTACK;
    v->env = 0.0f;
}

static void note_on(midi_soft *s, int channel, int note, int velocity) {
    const instrument *ins;
    synth_voice *v;
    float attack, decay, sustain, release, gain;
    int wave_a, wave_b, noise;
    float harm_b, mix_b;

    if (channel < 0 || channel > 15 || velocity <= 0) return;
    if (channel == 9) {
        /* A small percussion kit.  Low notes are tonal thumps, the rest are
         * decaying noise bursts. */
        const instrument *perc = &g_instruments[14];
        ins = perc;
        noise = 1;
        wave_a = 0;
        wave_b = 0;
        harm_b = 1.0f;
        mix_b = 0.0f;
        attack = 0.001f;
        decay = 0.12f;
        sustain = 0.0f;
        release = 0.05f;
        gain = 0.85f;
        if (note == 35 || note == 36) {
            noise = 0;
            wave_a = WAVE_SINE;
            decay = 0.16f;
            gain = 0.95f;
        } else if (note == 38 || note == 40) {
            decay = 0.12f;
            gain = 0.85f;
        } else if (note == 42 || note == 44) {
            decay = 0.035f;
            gain = 0.55f;
        } else if (note == 46) {
            decay = 0.12f;
            gain = 0.60f;
        } else if (note == 49 || note == 51 || note == 57) {
            decay = 0.08f;
            gain = 0.55f;
        } else {
            decay = 0.18f;
        }
        (void)perc;
    } else {
        int family;
        int program = s->channel_program[channel];
        if (program < 8) family = 0;
        else if (program < 16) family = 1;
        else if (program < 24) family = 2;
        else if (program < 32) family = 3;
        else if (program < 40) family = 4;
        else if (program < 48) family = 5;
        else if (program < 56) family = 6;
        else if (program < 64) family = 7;
        else if (program < 72) family = 8;
        else if (program < 80) family = 9;
        else if (program < 88) family = 10;
        else if (program < 96) family = 11;
        else if (program < 104) family = 12;
        else if (program < 112) family = 13;
        else if (program < 120) family = 14;
        else family = 15;
        ins = &g_instruments[family];
        wave_a = ins->wave_a;
        wave_b = ins->wave_b;
        harm_b = ins->harm_b;
        mix_b = ins->mix_b;
        attack = ins->attack;
        decay = ins->decay;
        sustain = ins->sustain;
        release = ins->release;
        gain = ins->gain;
        noise = ins->noise;
    }

    v = voice_alloc(s);
    if (!v) return;
    memset(v, 0, sizeof *v);
    v->active = 1;
    v->channel = channel;
    v->note = note;
    v->wave_a = wave_a;
    v->wave_b = wave_b;
    v->mix_b = mix_b;
    v->noise = noise;
    v->rng = 0x9E3779B9u ^ (uint32_t)(note * 2654435761u) ^
             (uint32_t)(channel * 40503u) ^ s->voice_age;
    v->age = ++s->voice_age;
    double f = 440.0 * pow(2.0, (note - 69) / 12.0);
    v->inc_a = f / SYNTH_RATE;
    v->inc_b = v->inc_a * (double)harm_b;
    float vel = (float)velocity / 127.0f;
    float ch_vol = s->channel_volume[channel] * s->channel_expression[channel];
    float pan = s->channel_pan[channel];
    v->amp = gain * vel * ch_vol * 0.24f;
    if (v->amp > 0.8f) v->amp = 0.8f;
    float angle = pan * (float)(SYNTH_PI * 0.5);
    v->gl = cosf(angle);
    v->gr = sinf(angle);
    set_adsr(v, attack, decay, sustain, release);
    if (channel == 9 && (wave_a == WAVE_SINE && !noise)) {
        /* Kick drum: a short pitch-down sine. */
        v->inc_a *= 0.35;
    }
}

static void note_off(midi_soft *s, int channel, int note) {
    for (int i = 0; i < SYNTH_MAX_VOICES; ++i) {
        synth_voice *v = &s->voices[i];
        if (v->active && v->channel == channel && v->note == note &&
            v->stage != ENV_RELEASE)
            v->stage = ENV_RELEASE;
    }
}

static void all_notes_off(midi_soft *s, int channel, int immediate) {
    for (int i = 0; i < SYNTH_MAX_VOICES; ++i) {
        synth_voice *v = &s->voices[i];
        if (!v->active) continue;
        if (channel >= 0 && v->channel != channel) continue;
        if (immediate) {
            v->active = 0;
        } else if (v->stage != ENV_RELEASE) {
            v->stage = ENV_RELEASE;
        }
    }
}

static void channel_reset(midi_soft *s, int channel) {
    s->channel_program[channel] = 0;
    s->channel_volume[channel] = 1.0f;
    s->channel_expression[channel] = 1.0f;
    s->channel_pan[channel] = 0.5f;
    s->channel_bend[channel] = 0.0f;
}

static void control_change(midi_soft *s, int channel, int control, int value) {
    switch (control) {
    case 7:  s->channel_volume[channel] = (float)value / 127.0f; break;
    case 10: s->channel_pan[channel] = (float)value / 127.0f; break;
    case 11: s->channel_expression[channel] = (float)value / 127.0f; break;
    case 64: break; /* sustain pedal is not implemented */
    case 120: all_notes_off(s, channel, 1); break;
    case 121: channel_reset(s, channel); break;
    case 123: all_notes_off(s, channel, 0); break;
    default: break;
    }
}

static void midi_message(midi_soft *s, uint32_t message) {
    int status = message & 0xFF;
    if (status < 0x80 || status >= 0xF0) return;
    int type = status & 0xF0;
    int channel = status & 0x0F;
    int d1 = (message >> 8) & 0x7F;
    int d2 = (message >> 16) & 0x7F;
    switch (type) {
    case 0x80:
        note_off(s, channel, d1);
        break;
    case 0x90:
        if (d2 == 0) note_off(s, channel, d1);
        else note_on(s, channel, d1, d2);
        break;
    case 0xB0:
        control_change(s, channel, d1, d2);
        break;
    case 0xC0:
        s->channel_program[channel] = (uint8_t)d1;
        break;
    case 0xE0: {
        int bend = ((d2 << 7) | d1) - 8192;
        s->channel_bend[channel] = (float)bend / 8192.0f;
        break;
    }
    default:
        break;
    }
    (void)message;
}

static void synth_render(midi_soft *s, int frames, int16_t *out) {
    static float left[SYNTH_BLOCK], right[SYNTH_BLOCK];
    if (frames > SYNTH_BLOCK) frames = SYNTH_BLOCK;
    memset(left, 0, sizeof(float) * (size_t)frames);
    memset(right, 0, sizeof(float) * (size_t)frames);

    for (int i = 0; i < SYNTH_MAX_VOICES; ++i) {
        synth_voice *v = &s->voices[i];
        if (!v->active) continue;
        for (int n = 0; n < frames; ++n) {
            float sample = 0.0f;
            if (v->noise) {
                uint32_t x = v->rng;
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                v->rng = x;
                sample = ((float)(x & 0xFFFFu) / 32768.0f - 1.0f) * 0.55f;
                if (v->wave_b) {
                    sample += wave_at(s, v->wave_b, v->phase_b) * v->mix_b;
                }
                v->phase_b += v->inc_b;
            } else {
                sample = wave_at(s, v->wave_a, v->phase_a);
                if (v->mix_b != 0.0f)
                    sample += wave_at(s, v->wave_b, v->phase_b) * v->mix_b;
                v->phase_a += v->inc_a;
                v->phase_b += v->inc_b;
            }
            float env;
            switch (v->stage) {
            case ENV_ATTACK:
                v->env += v->attack_inc;
                if (v->env >= 1.0f) {
                    v->env = 1.0f;
                    v->stage = ENV_DECAY;
                }
                env = v->env;
                break;
            case ENV_DECAY:
                v->env = v->sustain + (v->env - v->sustain) * v->decay_coeff;
                if (v->env - v->sustain < 0.001f) {
                    v->env = v->sustain;
                    v->stage = ENV_SUSTAIN;
                    if (v->sustain <= 0.0001f) {
                        v->active = 0;
                        env = 0.0f;
                        break;
                    }
                }
                env = v->env;
                break;
            case ENV_SUSTAIN:
                env = v->env;
                break;
            default: /* ENV_RELEASE */
                v->env *= v->release_coeff;
                if (v->env < 0.0005f) {
                    v->active = 0;
                    env = 0.0f;
                    break;
                }
                env = v->env;
                break;
            }
            float val = sample * env * v->amp;
            left[n] += val * v->gl;
            right[n] += val * v->gr;
        }
    }

    for (int n = 0; n < frames; ++n) {
        float l = left[n], r = right[n];
        if (l > 1.0f) l = 1.0f; else if (l < -1.0f) l = -1.0f;
        if (r > 1.0f) r = 1.0f; else if (r < -1.0f) r = -1.0f;
        out[2 * n] = (int16_t)(l * 32767.0f);
        out[2 * n + 1] = (int16_t)(r * 32767.0f);
    }
    s->rendered_frames += (uint64_t)frames;
    if (s->wav && frames > 0) {
        fwrite(out, sizeof(int16_t) * 2u, (size_t)frames, s->wav);
        s->wav_bytes += (uint32_t)(sizeof(int16_t) * 2u * (size_t)frames);
    }
}

static void deliver_event(midi_soft *s, const synth_event *ev) {
    if (ev->kind == EVENT_DONE) {
        s->event(s->user, MOM_DONE, ev->header, 0, MHDR_PREPARED | MHDR_DONE,
                 ev->bytes);
    } else if (ev->kind == EVENT_CALLBACK) {
        s->event(s->user, MOM_POSITIONCB, ev->header, ev->offset,
                 MHDR_PREPARED | MHDR_INQUEUE, ev->bytes);
    } else {
        if (ev->callback)
            s->event(s->user, MOM_POSITIONCB, ev->header, ev->offset,
                     MHDR_PREPARED | MHDR_INQUEUE, ev->bytes);
        midi_message(s, ev->event);
    }
}

static void *synth_thread(void *arg) {
    midi_soft *s = (midi_soft *)arg;
    int16_t pcm[SYNTH_BLOCK * 2];
    for (;;) {
        pthread_mutex_lock(&s->lock);
        if (s->stop) {
            pthread_mutex_unlock(&s->lock);
            break;
        }
        if (s->reset_pending) {
            memset(s->voices, 0, sizeof s->voices);
            s->reset_pending = 0;
        }
        int idle = !s->started || s->paused;
        pthread_mutex_unlock(&s->lock);
        if (idle) {
            usleep(2000);
            continue;
        }

        pthread_mutex_lock(&s->lock);
        synth_event *head = s->head;
        if (!head) {
            pthread_mutex_unlock(&s->lock);
            usleep(1000);
            continue;
        }
        double next_time = head->time;
        double now = s->render_time;
        pthread_mutex_unlock(&s->lock);

        if (next_time <= now + 1e-9) {
            pthread_mutex_lock(&s->lock);
            if (s->head && s->head->time <= s->render_time + 1e-9) {
                synth_event *ev = s->head;
                s->head = ev->next;
                if (!s->head) s->tail = NULL;
                pthread_mutex_unlock(&s->lock);
                deliver_event(s, ev);
                free(ev);
            } else {
                pthread_mutex_unlock(&s->lock);
            }
            continue;
        }

        if (s->audio >= 0 && hle_audio_stream_queued(s->audio) >= SYNTH_QUEUE_TARGET) {
            usleep(1000);
            continue;
        }
        double seconds = next_time - s->render_time;
        int frames = (int)(seconds * SYNTH_RATE);
        if (frames < 1) frames = 1;
        if (frames > SYNTH_BLOCK) frames = SYNTH_BLOCK;
        if (s->audio >= 0) {
            int queued = hle_audio_stream_queued(s->audio);
            if (queued + frames > SYNTH_QUEUE_TARGET &&
                queued > SYNTH_QUEUE_TARGET / 2) {
                usleep(1000);
                continue;
            }
        }
        synth_render(s, frames, pcm);
        if (s->audio >= 0)
            hle_audio_stream_push(s->audio, pcm, frames);
        else
            usleep((useconds_t)((uint64_t)frames * 1000000u / SYNTH_RATE));
        s->render_time += (double)frames / SYNTH_RATE;
    }
    return NULL;
}

static void queue_event(midi_soft *s, const synth_event *ev) {
    synth_event *node = (synth_event *)malloc(sizeof *node);
    if (!node) return;
    *node = *ev;
    node->next = NULL;
    if (s->tail) s->tail->next = node; else s->head = node;
    s->tail = node;
}

static void parse_buffer(midi_soft *s, uint32_t guest_header, const void *data,
                         uint32_t length, uint32_t bytes_recorded) {
    const unsigned char *p = (const unsigned char *)data;
    uint32_t valid = bytes_recorded <= length ? bytes_recorded : length;
    uint32_t off = 0;
    double t = s->parse_time;
    double tempo = s->parse_tempo;
    uint32_t division = s->division ? s->division : 192u;

    while (off + 12u <= valid) {
        uint32_t dt = (uint32_t)p[off] | ((uint32_t)p[off + 1] << 8) |
                      ((uint32_t)p[off + 2] << 16) | ((uint32_t)p[off + 3] << 24);
        uint32_t event = (uint32_t)p[off + 8] | ((uint32_t)p[off + 9] << 8) |
                         ((uint32_t)p[off + 10] << 16) |
                         ((uint32_t)p[off + 11] << 24);
        uint32_t high = event >> 24;
        int is_long = (high & 0x80u) != 0;
        int callback = (high & 0x40u) != 0;
        uint32_t code = high & 0x3Fu;
        uint32_t size = 12u;
        if (is_long) {
            uint32_t payload = event & 0xFFFFFFu;
            size += (payload + 3u) & ~3u;
        }
        if (off + size > valid) break;
        t += (double)dt * tempo / (1000000.0 * division);
        if (!is_long && code == 0u) {
            synth_event ev;
            memset(&ev, 0, sizeof ev);
            ev.time = t;
            ev.header = guest_header;
            ev.bytes = bytes_recorded;
            ev.offset = off;
            ev.event = event & 0xFFFFFFu;
            ev.kind = EVENT_SHORT;
            ev.callback = (uint32_t)callback;
            queue_event(s, &ev);
        } else if (!is_long && code == 1u) {
            uint32_t new_tempo = event & 0xFFFFFFu;
            if (new_tempo) tempo = (double)new_tempo;
            if (callback) {
                synth_event ev;
                memset(&ev, 0, sizeof ev);
                ev.time = t;
                ev.header = guest_header;
                ev.bytes = bytes_recorded;
                ev.offset = off;
                ev.event = event;
                ev.kind = EVENT_CALLBACK;
                ev.callback = 1;
                queue_event(s, &ev);
            }
        } else if (callback) {
            synth_event ev;
            memset(&ev, 0, sizeof ev);
            ev.time = t;
            ev.header = guest_header;
            ev.bytes = bytes_recorded;
            ev.offset = off;
            ev.event = event;
            ev.kind = EVENT_CALLBACK;
            ev.callback = 1;
            queue_event(s, &ev);
        }
        off += size;
    }

    synth_event done;
    memset(&done, 0, sizeof done);
    done.time = t;
    done.header = guest_header;
    done.bytes = bytes_recorded;
    done.kind = EVENT_DONE;
    queue_event(s, &done);
    s->parse_time = t;
    s->parse_tempo = tempo;
    if (media_trace()) {
        fprintf(stderr, "[midi] queued hdr=%08X valid=%u at t=%.3f tempo=%u\n",
                (unsigned)guest_header, (unsigned)valid, t, (unsigned)tempo);
    }
}

midi_soft *midi_soft_open(midi_host_event_fn event, void *user) {
    midi_soft *s = (midi_soft *)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->event = event;
    s->user = user;
    s->division = 192;
    s->parse_tempo = 500000.0;
    s->volume = 0xFFFFFFFFu;
    for (int i = 0; i < 16; ++i) channel_reset(s, i);
    wave_init(s);
    if (pthread_mutex_init(&s->lock, NULL) != 0) {
        free(s);
        return NULL;
    }
    s->audio = hle_audio_stream_open(SYNTH_RATE, 2);
    if (s->audio >= 0) {
        hle_audio_stream_set_bus(s->audio, 1);  /* HLE_AUDIO_BUS_MUSIC */
        hle_audio_stream_gain(s->audio, 0.35f);
    }
    const char *wavpath = getenv("LEGOCHESS_MIDI_WAV");
    if (wavpath && *wavpath) {
        s->wav = fopen(wavpath, "wb");
        if (s->wav) {
            unsigned char hdr[44] = {0};
            memcpy(hdr, "RIFF", 4);
            memcpy(hdr + 8, "WAVEfmt ", 8);
            hdr[16] = 16;
            hdr[20] = 1;
            hdr[22] = 2;
            hdr[24] = (unsigned char)(SYNTH_RATE & 0xFF);
            hdr[25] = (unsigned char)((SYNTH_RATE >> 8) & 0xFF);
            hdr[26] = (unsigned char)((SYNTH_RATE >> 16) & 0xFF);
            hdr[27] = (unsigned char)((SYNTH_RATE >> 24) & 0xFF);
            hdr[28] = (unsigned char)((SYNTH_RATE * 4) & 0xFF);
            hdr[29] = (unsigned char)(((SYNTH_RATE * 4) >> 8) & 0xFF);
            hdr[30] = (unsigned char)(((SYNTH_RATE * 4) >> 16) & 0xFF);
            hdr[31] = (unsigned char)(((SYNTH_RATE * 4) >> 24) & 0xFF);
            hdr[32] = 4;
            hdr[34] = 16;
            memcpy(hdr + 36, "data", 4);
            fwrite(hdr, 1, sizeof hdr, s->wav);
        }
    }
    if (pthread_create(&s->thread, NULL, synth_thread, s) != 0) {
        if (s->audio >= 0) hle_audio_stream_close(s->audio);
        if (s->wav) fclose(s->wav);
        pthread_mutex_destroy(&s->lock);
        free(s);
        return NULL;
    }
    s->thread_started = 1;
    if (media_trace())
        fprintf(stderr, "[midi] software synth ready (audio stream %d)\n", s->audio);
    return s;
}

void midi_soft_close(midi_soft *s) {
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    s->stop = 1;
    pthread_mutex_unlock(&s->lock);
    if (s->thread_started) pthread_join(s->thread, NULL);
    if (s->audio >= 0) hle_audio_stream_close(s->audio);
    while (s->head) {
        synth_event *ev = s->head;
        s->head = ev->next;
        free(ev);
    }
    s->tail = NULL;
    if (s->wav) {
        long end = ftell(s->wav);
        if (end >= 44) {
            uint32_t data_bytes = (uint32_t)(end - 44);
            fseek(s->wav, 4, SEEK_SET);
            uint32_t riff = data_bytes + 36;
            fwrite(&riff, 1, 4, s->wav);
            fseek(s->wav, 40, SEEK_SET);
            fwrite(&data_bytes, 1, 4, s->wav);
        }
        fclose(s->wav);
    }
    if (media_trace())
        fprintf(stderr, "[midi] software synth closed after %llu frames\n",
                (unsigned long long)s->rendered_frames);
    pthread_mutex_destroy(&s->lock);
    free(s);
}

void midi_soft_restart(midi_soft *s) {
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    s->started = 1;
    s->paused = 0;
    pthread_mutex_unlock(&s->lock);
}

void midi_soft_pause(midi_soft *s) {
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    s->paused = 1;
    pthread_mutex_unlock(&s->lock);
}

void midi_soft_stop(midi_soft *s) {
    midi_soft_pause(s);
}

void midi_soft_reset(midi_soft *s) {
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    s->paused = 1;
    while (s->head) {
        synth_event *ev = s->head;
        s->head = ev->next;
        free(ev);
    }
    s->tail = NULL;
    s->parse_time = 0.0;
    s->render_time = 0.0;
    s->parse_tempo = 500000.0;
    s->reset_pending = 1;
    pthread_mutex_unlock(&s->lock);
}

void midi_soft_property(midi_soft *s, uint32_t flags, uint32_t value0,
                        uint32_t value1) {
    (void)value0;
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    if ((flags & 0x80000000u) && value1) {
        /* Both MIDIPROP_TIMEDIV and MIDIPROP_TEMPO are a pair of DWORDs; the
         * game only sets the time division here. */
        if ((flags & 0xFFu) == 1u) s->division = value1;
    }
    pthread_mutex_unlock(&s->lock);
}

void midi_soft_set_volume(midi_soft *s, uint32_t volume) {
    if (!s) return;
    float gain;
    if (volume == 0xFFFFFFFFu) gain = 0.35f;
    else {
        float left = (float)(volume & 0xFFFFu) / 65535.0f;
        float right = (float)(volume >> 16) / 65535.0f;
        gain = 0.35f * (left + right) * 0.5f;
    }
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;
    pthread_mutex_lock(&s->lock);
    s->volume = volume;
    pthread_mutex_unlock(&s->lock);
    if (s->audio >= 0) hle_audio_stream_gain(s->audio, gain);
}

int midi_soft_out(midi_soft *s, uint32_t guest_header, const void *data,
                  uint32_t length, uint32_t bytes_recorded) {
    if (!s || !data || !length) return 11;
    pthread_mutex_lock(&s->lock);
    if (s->stop) {
        pthread_mutex_unlock(&s->lock);
        return 1;
    }
    parse_buffer(s, guest_header, data, length, bytes_recorded);
    pthread_mutex_unlock(&s->lock);
    return 0;
}
