#include "midi_host.h"
#include "midi_soft.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#ifndef MHDR_DONE
#define MHDR_DONE      0x00000001u
#endif
#ifndef MHDR_PREPARED
#define MHDR_PREPARED  0x00000002u
#endif
#ifndef MHDR_INQUEUE
#define MHDR_INQUEUE   0x00000004u
#endif

#define MIDI_HOST_MAX_HEADERS 32

struct midi_host {
    midi_host_event_fn event;
    void *user;
    midi_soft *soft;
    int native;
#ifdef _WIN32
    HMIDISTRM stream;
    volatile LONG closing;
#endif
    uint32_t last_volume;
    int have_volume;
    struct midi_host *native_next;
};

static int g_native_midi_enabled = -1;
static float g_master_gain = 1.0f;
#ifdef _WIN32
static midi_host *g_native_hosts;

static unsigned native_apply_volume(midi_host *m, uint32_t volume) {
    if (!m || !m->stream) return 11u;
    uint32_t left = volume & 0xFFFFu;
    uint32_t right = (volume >> 16) & 0xFFFFu;
    left = (uint32_t)(left * g_master_gain);
    right = (uint32_t)(right * g_master_gain);
    return (unsigned)midiOutSetVolume((HMIDIOUT)m->stream,
                                      left | (right << 16));
}

static void native_hosts_add(midi_host *m) {
    m->native_next = g_native_hosts;
    g_native_hosts = m;
}

static void native_hosts_remove(midi_host *m) {
    midi_host **link = &g_native_hosts;
    while (*link) {
        if (*link == m) {
            *link = m->native_next;
            m->native_next = NULL;
            return;
        }
        link = &(*link)->native_next;
    }
}
#endif

void midi_host_set_master(float gain) {
    if (!(gain >= 0.0f)) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;
    g_master_gain = gain;
#ifdef _WIN32
    for (midi_host *m = g_native_hosts; m; m = m->native_next) {
        if (m->have_volume)
            native_apply_volume(m, m->last_volume);
    }
#endif
}

void midi_host_set_native_enabled(int enabled) {
    g_native_midi_enabled = enabled;
}

static int native_midi_requested(void) {
    if (g_native_midi_enabled >= 0) return g_native_midi_enabled;
    const char *value = getenv("LEGOCHESS_MIDI_NATIVE");
    if (!value || !*value) return 0;
    return strcmp(value, "0") != 0 && strcmp(value, "off") != 0 &&
           strcmp(value, "false") != 0 && strcmp(value, "no") != 0;
}

#ifdef _WIN32

typedef struct {
    int used;
    midi_host *owner;
    uint32_t guest_header;
    MIDIHDR hdr;
    unsigned char *data;
    uint32_t capacity;
} midi_host_header;

static midi_host_header g_midi_headers[MIDI_HOST_MAX_HEADERS];

static midi_host_header *header_find(midi_host *m, uint32_t guest_header) {
    for (int i = 0; i < MIDI_HOST_MAX_HEADERS; ++i) {
        midi_host_header *h = &g_midi_headers[i];
        if (h->used && h->owner == m && h->guest_header == guest_header)
            return h;
    }
    return NULL;
}

static midi_host_header *header_alloc(midi_host *m, uint32_t guest_header) {
    for (int i = 0; i < MIDI_HOST_MAX_HEADERS; ++i) {
        midi_host_header *h = &g_midi_headers[i];
        if (!h->used) {
            memset(h, 0, sizeof *h);
            h->used = 1;
            h->owner = m;
            h->guest_header = guest_header;
            return h;
        }
    }
    return NULL;
}

static void header_release(midi_host_header *h) {
    free(h->data);
    memset(h, 0, sizeof *h);
}

static void CALLBACK midi_host_callback(HMIDISTRM stream, UINT msg,
                                        DWORD_PTR instance, DWORD_PTR param1,
                                        DWORD_PTR param2) {
    midi_host *m = (midi_host *)(uintptr_t)instance;
    (void)stream;
    (void)param2;
    if (!m || InterlockedCompareExchange(&m->closing, 0, 0)) return;
    if (msg != MOM_DONE && msg != MOM_POSITIONCB) return;
    MIDIHDR *hdr = (MIDIHDR *)(uintptr_t)param1;
    if (!hdr || !m->event) return;
    uint32_t guest_header = (uint32_t)(uintptr_t)hdr->dwUser;
    m->event(m->user, msg, guest_header, (uint32_t)hdr->dwOffset,
             (uint32_t)hdr->dwFlags, (uint32_t)hdr->dwBytesRecorded);
}

static int native_open(midi_host *m, unsigned device_id, unsigned *error) {
    /* The built-in software synth is the portable default.  A host that has a
     * working WinMM MIDI device can opt into it. */
    if (!native_midi_requested() || getenv("LEGOCHESS_MIDI_SOFTWARE"))
        return 0;
    UINT dev = device_id;
    HMIDISTRM stream = NULL;
    MMRESULT result = midiStreamOpen(&stream, &dev, 1,
                                     (DWORD_PTR)(uintptr_t)midi_host_callback,
                                     (DWORD_PTR)(uintptr_t)m,
                                     CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR) {
        if (error) *error = (unsigned)result;
        return 0;
    }
    m->stream = stream;
    m->native = 1;
    if (error) *error = MMSYSERR_NOERROR;
    return 1;
}

static void native_close(midi_host *m) {
    InterlockedExchange(&m->closing, 1);
    if (!m->stream) return;
    midiStreamStop(m->stream);
    midiOutReset((HMIDIOUT)m->stream);
    for (int i = 0; i < MIDI_HOST_MAX_HEADERS; ++i) {
        midi_host_header *h = &g_midi_headers[i];
        if (h->used && h->owner == m) {
            midiOutUnprepareHeader((HMIDIOUT)m->stream, &h->hdr,
                                   sizeof h->hdr);
            header_release(h);
        }
    }
    midiStreamClose(m->stream);
}

#endif

static void software_caps(midi_host_caps *caps) {
    memset(caps, 0, sizeof *caps);
    caps->wMid = 0;
    caps->wPid = 0;
    caps->vDriverVersion = 0x0100;
    snprintf(caps->szPname, sizeof caps->szPname, "%s",
             "LEGO Chess Software Synth");
    caps->wTechnology = 7; /* MOD_SYNTH */
    caps->wVoices = 32;
    caps->wNotes = 32;
    caps->wChannelMask = 0xFFFF;
    caps->dwSupport = 1;
}

midi_host *midi_host_open(unsigned device_id, midi_host_event_fn event,
                          void *user, unsigned *error) {
    if (error) *error = 6u;
    if (!event) return NULL;
    midi_host *m = (midi_host *)calloc(1, sizeof *m);
    if (!m) return NULL;
    m->event = event;
    m->user = user;
#ifdef _WIN32
    if (native_open(m, device_id, error)) {
        native_hosts_add(m);
        return m;
    }
#else
    (void)device_id;
#endif
    m->soft = midi_soft_open(event, user);
    if (!m->soft) {
        free(m);
        if (error) *error = 6u;
        return NULL;
    }
    m->native = 0;
    if (error) *error = 0;
    return m;
}

void midi_host_close(midi_host *m) {
    if (!m) return;
#ifdef _WIN32
    if (m->native) native_hosts_remove(m);
#endif
    if (m->soft) {
        midi_soft_close(m->soft);
    } else {
#ifdef _WIN32
        native_close(m);
#endif
    }
    free(m);
}

unsigned midi_host_num_devs(void) {
#ifdef _WIN32
    unsigned n = (unsigned)midiOutGetNumDevs();
    return n ? n : 1u;
#else
    return 1u;
#endif
}

unsigned midi_host_dev_caps(unsigned device_id, midi_host_caps *caps) {
    if (!caps) return 11u;
#ifdef _WIN32
    MIDIOUTCAPSA native;
    memset(&native, 0, sizeof native);
    MMRESULT result = midiOutGetDevCapsA((UINT_PTR)device_id, &native,
                                         sizeof native);
    if (result == MMSYSERR_NOERROR) {
        memset(caps, 0, sizeof *caps);
        caps->wMid = native.wMid;
        caps->wPid = native.wPid;
        caps->vDriverVersion = native.vDriverVersion;
        memcpy(caps->szPname, native.szPname, sizeof caps->szPname);
        caps->wTechnology = native.wTechnology;
        caps->wVoices = native.wVoices;
        caps->wNotes = native.wNotes;
        caps->wChannelMask = native.wChannelMask;
        caps->dwSupport = native.dwSupport;
        return 0;
    }
#else
    (void)device_id;
#endif
    software_caps(caps);
    return 0;
}

unsigned midi_host_prepare(midi_host *m, uint32_t guest_header,
                           const void *data, uint32_t length, uint32_t flags,
                           uint32_t offset, uint32_t bytes_recorded,
                           uint32_t *out_flags) {
    if (!m || !data || !length) return 11u;
    if (m->soft) {
        (void)guest_header;
        (void)flags;
        (void)offset;
        (void)bytes_recorded;
        if (out_flags) *out_flags = MHDR_PREPARED;
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    midi_host_header *h = header_find(m, guest_header);
    if (h) {
        if (length > h->capacity) {
            unsigned char *grown = (unsigned char *)realloc(h->data, length);
            if (!grown) return 7u;
            h->data = grown;
            h->capacity = length;
        }
        memcpy(h->data, data, length);
        h->hdr.dwBufferLength = length;
        h->hdr.dwBytesRecorded = bytes_recorded;
        h->hdr.dwOffset = offset;
        h->hdr.dwFlags = flags | MHDR_PREPARED;
        if (out_flags) *out_flags = h->hdr.dwFlags;
        return 0;
    }
    h = header_alloc(m, guest_header);
    if (!h) return 7u;
    h->data = (unsigned char *)malloc(length);
    if (!h->data) {
        header_release(h);
        return 7u;
    }
    h->capacity = length;
    memcpy(h->data, data, length);
    memset(&h->hdr, 0, sizeof h->hdr);
    h->hdr.lpData = (LPSTR)h->data;
    h->hdr.dwBufferLength = length;
    h->hdr.dwBytesRecorded = bytes_recorded;
    h->hdr.dwUser = (DWORD_PTR)(uintptr_t)guest_header;
    h->hdr.dwFlags = flags;
    h->hdr.dwOffset = offset;
    MMRESULT result = midiOutPrepareHeader((HMIDIOUT)m->stream, &h->hdr,
                                           sizeof h->hdr);
    if (result != MMSYSERR_NOERROR) {
        header_release(h);
        return (unsigned)result;
    }
    if (out_flags) *out_flags = h->hdr.dwFlags;
    return 0;
#else
    (void)guest_header; (void)flags; (void)offset; (void)bytes_recorded;
    (void)out_flags;
    return 11u;
#endif
}

unsigned midi_host_out(midi_host *m, uint32_t guest_header, const void *data,
                       uint32_t length, uint32_t flags, uint32_t offset,
                       uint32_t bytes_recorded, uint32_t *out_flags) {
    if (!m || !data || !length) return 11u;
    if (m->soft) {
        int result = midi_soft_out(m->soft, guest_header, data, length,
                                   bytes_recorded);
        if (out_flags)
            *out_flags = (flags & ~MHDR_DONE) | MHDR_PREPARED | MHDR_INQUEUE;
        return (unsigned)result;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    midi_host_header *h = header_find(m, guest_header);
    if (!h) return 11u;
    if (length > h->capacity) {
        unsigned char *grown = (unsigned char *)realloc(h->data, length);
        if (!grown) return 7u;
        h->data = grown;
        h->capacity = length;
    }
    memcpy(h->data, data, length);
    h->hdr.dwBufferLength = length;
    h->hdr.dwBytesRecorded = bytes_recorded;
    h->hdr.dwOffset = offset;
    h->hdr.dwFlags = (flags & ~(MHDR_DONE | MHDR_INQUEUE)) | MHDR_PREPARED;
    MMRESULT result = midiStreamOut(m->stream, &h->hdr, sizeof h->hdr);
    if (out_flags) *out_flags = h->hdr.dwFlags;
    return (unsigned)result;
#else
    (void)guest_header; (void)flags; (void)offset; (void)bytes_recorded;
    (void)out_flags;
    return 11u;
#endif
}

unsigned midi_host_unprepare(midi_host *m, uint32_t guest_header) {
    if (!m) return 11u;
    if (m->soft) {
        (void)guest_header;
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    midi_host_header *h = header_find(m, guest_header);
    if (!h) return 11u;
    MMRESULT result = midiOutUnprepareHeader((HMIDIOUT)m->stream, &h->hdr,
                                             sizeof h->hdr);
    if (result == MMSYSERR_NOERROR) header_release(h);
    return (unsigned)result;
#else
    (void)guest_header;
    return 11u;
#endif
}

unsigned midi_host_reset(midi_host *m) {
    if (!m) return 11u;
    if (m->soft) {
        midi_soft_reset(m->soft);
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    return (unsigned)midiOutReset((HMIDIOUT)m->stream);
#else
    return 11u;
#endif
}

unsigned midi_host_pause(midi_host *m) {
    if (!m) return 11u;
    if (m->soft) {
        midi_soft_pause(m->soft);
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    return (unsigned)midiStreamPause(m->stream);
#else
    return 11u;
#endif
}

unsigned midi_host_restart(midi_host *m) {
    if (!m) return 11u;
    if (m->soft) {
        midi_soft_restart(m->soft);
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    return (unsigned)midiStreamRestart(m->stream);
#else
    return 11u;
#endif
}

unsigned midi_host_stop(midi_host *m) {
    if (!m) return 11u;
    if (m->soft) {
        midi_soft_stop(m->soft);
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    return (unsigned)midiStreamStop(m->stream);
#else
    return 11u;
#endif
}

unsigned midi_host_set_volume(midi_host *m, uint32_t volume) {
    if (!m) return 11u;
    if (m->soft) {
        midi_soft_set_volume(m->soft, volume);
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    m->last_volume = volume;
    m->have_volume = 1;
    return native_apply_volume(m, volume);
#else
    (void)volume;
    return 11u;
#endif
}

unsigned midi_host_property(midi_host *m, uint32_t flags, uint32_t value0,
                            uint32_t value1) {
    if (!m) return 11u;
    if (m->soft) {
        midi_soft_property(m->soft, flags, value0, value1);
        return 0;
    }
#ifdef _WIN32
    if (!m->stream) return 11u;
    MIDIPROPTIMEDIV property;
    property.cbStruct = value0;
    property.dwTimeDiv = value1;
    return (unsigned)midiStreamProperty(m->stream, (LPBYTE)&property, flags);
#else
    (void)flags; (void)value0; (void)value1;
    return 11u;
#endif
}
