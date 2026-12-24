/*
 * AVIFile/AVIStream HLE backed by FFmpeg.
 *
 * The engine opens its AVI movies with AVIFileOpenA, enumerates the file's
 * streams, reads the PCM audio with AVIStreamRead, and obtains decompressed
 * video frames as packed DIBs from AVIStreamGetFrame.  Those frames are then
 * handed to the KLib movie draw slot, which presents them.
 *
 * This file owns the guest-visible AVIFile handles and the FFmpeg decoding.
 * Video frames are produced on demand in the packed DIB format requested by the
 * engine through AVIStreamGetFrameOpen (the retail executables request 16-bit
 * RGB555 for movies and 24-bit BGR for advisors, with a 32-bit BGRA fallback),
 * bottom-up unless a negative wanted height requests top-down. RGB555 sources
 * converted to 24/32-bit frames use the original shift-only 5-to-8-bit
 * expansion so the engine's advisor chromakey value 0x00808090 matches. Audio
 * is normalized to 16-bit interleaved PCM so the engine's DirectSound movie
 * buffer has one consistent format for every AVI.
 */

#define _GNU_SOURCE

#include "avi_host.h"
#include "win32hle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>

#ifdef LEGOCHESS_HAVE_FFMPEG

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/pixfmt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
#include <libavutil/rational.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>

#define AVIERR_OK             0u
#define AVIERR_FILECANTOPEN   0x80044000u
#define AVIERR_BADFORMAT      0x80044002u
#define AVIERR_MEMORY         0x80044003u
#define AVIERR_BADHANDLE      0x80044008u
#define AVIERR_BADPARAM       0x80044006u
#define AVIERR_BADSIZE        0x80044007u

#define AVI_MAGIC_FILE        0x41564946u
#define AVI_MAGIC_STREAM      0x41565354u
#define AVI_MAGIC_GETTER      0x41564746u

#define FCC_VIDS              0x73646976u
#define FCC_AUDS              0x73647561u

typedef struct {
    int32_t left, top, right, bottom;
} avi_rect;

typedef struct {
    uint32_t dwMaxBytesPerSec;
    uint32_t dwFlags;
    uint32_t dwCaps;
    uint32_t dwStreams;
    uint32_t dwSuggestedBufferSize;
    uint32_t dwWidth;
    uint32_t dwHeight;
    uint32_t dwScale;
    uint32_t dwRate;
    uint32_t dwLength;
    uint32_t dwEditCount;
    char szFileType[64];
} avi_file_info;

typedef struct {
    uint32_t fccType;
    uint32_t fccHandler;
    uint32_t dwFlags;
    uint32_t dwCaps;
    uint16_t wPriority;
    uint16_t wLanguage;
    uint32_t dwScale;
    uint32_t dwRate;
    uint32_t dwStart;
    uint32_t dwLength;
    uint32_t dwInitialFrames;
    uint32_t dwSuggestedBufferSize;
    uint32_t dwQuality;
    uint32_t dwSampleSize;
    avi_rect rcFrame;
    uint32_t dwEditCount;
    uint32_t dwFormatChangeCount;
    char szName[64];
} avi_stream_info;

typedef struct {
    uint32_t biSize;
    int32_t biWidth;
    int32_t biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t biXPelsPerMeter;
    int32_t biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
} avi_bitmap_info_header;

typedef struct {
    uint16_t wFormatTag;
    uint16_t nChannels;
    uint32_t nSamplesPerSec;
    uint32_t nAvgBytesPerSec;
    uint16_t nBlockAlign;
    uint16_t wBitsPerSample;
    uint16_t cbSize;
} __attribute__((packed)) avi_wave_format;

typedef struct {
    int fd;
    AVIOContext *pb;
    AVFormatContext *fmt;
} avi_media;

typedef struct {
    uint32_t ff_index;
    uint32_t fcc_type;
    uint32_t fcc_handler;
    int kind;              /* 0 video, 1 audio, 2 other */
    uint32_t start;
    uint32_t length;
    uint32_t sample_size;
    uint32_t width, height;
    uint32_t fps_num, fps_den;
    uint32_t frame_count;
    uint32_t audio_rate;
    uint32_t audio_channels;
    uint32_t audio_block_align;
    uint32_t audio_sample_count;
    int16_t *audio;
} avi_stream_meta;

typedef struct avi_file {
    uint32_t magic;
    struct avi_file *next;
    avi_file_info info;
    avi_stream_meta *streams;
    uint32_t stream_count;
    int refs;
    int movie_audio;        /* this file armed the next FMV audio buffer */
    char *host_path;
} avi_file;

typedef struct avi_stream {
    uint32_t magic;
    struct avi_stream *next;
    avi_file *file;
    uint32_t index;
    int refs;
} avi_stream;

typedef struct avi_getter {
    uint32_t magic;
    struct avi_getter *next;
    avi_stream *stream;
    char *host_path;
    uint32_t ff_index;
    uint32_t width, height;
    uint32_t frame_count;
    int next_index;
    int last_index;
    int eof;
    int trace_count;
    uint8_t *dib;
    uint32_t dib_va;
    uint32_t dib_capacity;
    uint32_t dib_stride;
    uint16_t dib_bitcount;
    int dib_topdown;
    avi_media media;
    AVCodecContext *dec;
    AVFrame *frame;
    AVPacket *pkt;
    struct SwsContext *sws;
} avi_getter;

_Static_assert(sizeof(avi_file_info) == 0x6C, "AVIFILEINFO layout");
_Static_assert(sizeof(avi_stream_info) == 0x8C, "AVISTREAMINFO layout");
_Static_assert(sizeof(avi_bitmap_info_header) == 40, "BITMAPINFOHEADER layout");
_Static_assert(sizeof(avi_wave_format) == 18, "WAVEFORMATEX layout");

static avi_file *g_files;
static avi_stream *g_streams;
static avi_getter *g_getters;

static int g_media_skip_override = -1;

void avi_host_set_media_skip(int enabled) {
    g_media_skip_override = enabled ? 1 : 0;
}

static int media_skip(void) {
    const char *v;
    if (g_media_skip_override >= 0) return g_media_skip_override;
    v = getenv("LEGOCHESS_MEDIA_SKIP");
    return v && *v && strcmp(v, "0") != 0;
}

static int media_trace(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_MEDIA_TRACE") ? 1 : 0;
    return value;
}

static char *dup_string(const char *text) {
    size_t n = strlen(text) + 1;
    char *copy = (char *)malloc(n);
    if (copy) memcpy(copy, text, n);
    return copy;
}

static void fourcc_text(uint32_t value, char out[5]) {
    out[0] = (char)(value & 0xFFu);
    out[1] = (char)((value >> 8) & 0xFFu);
    out[2] = (char)((value >> 16) & 0xFFu);
    out[3] = (char)((value >> 24) & 0xFFu);
    out[4] = '\0';
}

static uint32_t ffmpeg_fourcc(const AVCodecParameters *par) {
    if (par && par->codec_tag) return (uint32_t)par->codec_tag;
    return 0;
}

static uint32_t ffmpeg_fcc(const AVCodecParameters *par) {
    if (!par) return 0;
    switch (par->codec_type) {
    case AVMEDIA_TYPE_VIDEO: return FCC_VIDS;
    case AVMEDIA_TYPE_AUDIO: return FCC_AUDS;
    case AVMEDIA_TYPE_SUBTITLE: return 0x73747874u; /* 'txts' */
    default: return 0;
    }
}

static avi_file *file_find(uint32_t handle) {
    avi_file *f;
    for (f = g_files; f; f = f->next) {
        if (hle_va(f) == handle) return f;
    }
    return NULL;
}

static avi_stream *stream_find(uint32_t handle) {
    avi_stream *s;
    for (s = g_streams; s; s = s->next) {
        if (hle_va(s) == handle) return s;
    }
    return NULL;
}

static avi_getter *getter_find(uint32_t handle) {
    avi_getter *g;
    for (g = g_getters; g; g = g->next) {
        if (hle_va(g) == handle) return g;
    }
    return NULL;
}

static void media_close(avi_media *m) {
    if (!m) return;
    if (m->fmt) avformat_close_input(&m->fmt);
    if (m->pb) {
        av_freep(&m->pb->buffer);
        avio_context_free(&m->pb);
    }
    if (m->fd >= 0) {
        close(m->fd);
        m->fd = -1;
    }
    memset(m, 0, sizeof *m);
    m->fd = -1;
}

static int io_read(void *opaque, uint8_t *buffer, int size) {
    int fd = *(int *)opaque;
    ssize_t got = read(fd, buffer, (size_t)size);
    return got > 0 ? (int)got : AVERROR_EOF;
}

static int64_t io_seek(void *opaque, int64_t offset, int whence) {
    int fd = *(int *)opaque;
    if (whence == AVSEEK_SIZE) {
        off_t current = lseek(fd, 0, SEEK_CUR);
        off_t end = lseek(fd, 0, SEEK_END);
        if (current >= 0) lseek(fd, current, SEEK_SET);
        return end < 0 ? -1 : (int64_t)end;
    }
    whence &= ~AVSEEK_FORCE;
    {
        off_t result = lseek(fd, (off_t)offset, whence);
        return result < 0 ? -1 : (int64_t)result;
    }
}

static int media_open(avi_media *m, const char *host_path) {
    const AVInputFormat *format;
    uint8_t *buffer;

    memset(m, 0, sizeof *m);
    m->fd = -1;
    m->fd = open(host_path, O_RDONLY | O_CLOEXEC);
    if (m->fd < 0) return 0;

    buffer = (uint8_t *)av_malloc(65536);
    if (!buffer) {
        media_close(m);
        return 0;
    }
    m->pb = avio_alloc_context(buffer, 65536, 0, &m->fd, io_read, NULL,
                               io_seek);
    if (!m->pb) {
        av_free(buffer);
        media_close(m);
        return 0;
    }
    m->fmt = avformat_alloc_context();
    if (!m->fmt) {
        media_close(m);
        return 0;
    }
    m->fmt->pb = m->pb;
    m->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    format = av_find_input_format("avi");
    if (!format) {
        media_close(m);
        return 0;
    }
    if (avformat_open_input(&m->fmt, NULL, format, NULL) < 0) {
        media_close(m);
        return 0;
    }
    if (avformat_find_stream_info(m->fmt, NULL) < 0) {
        media_close(m);
        return 0;
    }
    return 1;
}

static void meta_destroy(avi_stream_meta *meta) {
    if (!meta) return;
    free(meta->audio);
    meta->audio = NULL;
}

static void file_unlink(avi_file *f) {
    avi_file **link = &g_files;
    while (*link) {
        if (*link == f) {
            *link = f->next;
            return;
        }
        link = &(*link)->next;
    }
}

static void file_destroy(avi_file *f) {
    uint32_t i;
    if (!f) return;
    if (f->movie_audio) hle_audio_set_movie_format(0, 0, 0);
    file_unlink(f);
    if (f->streams) {
        for (i = 0; i < f->stream_count; ++i) meta_destroy(&f->streams[i]);
        free(f->streams);
    }
    free(f->host_path);
    f->magic = 0;
    hle_free(f);
}

static void file_addref(avi_file *f) {
    if (f) f->refs++;
}

static void file_release(avi_file *f) {
    if (!f) return;
    if (--f->refs <= 0) file_destroy(f);
}

static avi_file *file_create(void) {
    avi_file *f = (avi_file *)hle_alloc((uint32_t)sizeof *f);
    if (!f) return NULL;
    memset(f, 0, sizeof *f);
    f->magic = AVI_MAGIC_FILE;
    f->refs = 1;
    f->next = g_files;
    g_files = f;
    return f;
}

static void stream_unlink(avi_stream *s) {
    avi_stream **link = &g_streams;
    while (*link) {
        if (*link == s) {
            *link = s->next;
            return;
        }
        link = &(*link)->next;
    }
}

static void stream_destroy(avi_stream *s) {
    avi_file *file;
    if (!s) return;
    stream_unlink(s);
    file = s->file;
    s->magic = 0;
    hle_free(s);
    file_release(file);
}

static void stream_addref(avi_stream *s) {
    if (s) s->refs++;
}

static void stream_release(avi_stream *s) {
    if (!s) return;
    if (--s->refs <= 0) stream_destroy(s);
}

static void getter_unlink(avi_getter *g) {
    avi_getter **link = &g_getters;
    while (*link) {
        if (*link == g) {
            *link = g->next;
            return;
        }
        link = &(*link)->next;
    }
}

static void getter_destroy(avi_getter *g) {
    avi_stream *stream;
    if (!g) return;
    getter_unlink(g);
    if (g->sws) sws_freeContext(g->sws);
    if (g->frame) av_frame_free(&g->frame);
    if (g->pkt) av_packet_free(&g->pkt);
    if (g->dec) avcodec_free_context(&g->dec);
    media_close(&g->media);
    if (g->dib) hle_free(g->dib);
    stream = g->stream;
    free(g->host_path);
    g->magic = 0;
    hle_free(g);
    stream_release(stream);
}

static void getter_close_media(avi_getter *g) {
    if (g->sws) {
        sws_freeContext(g->sws);
        g->sws = NULL;
    }
    if (g->frame) av_frame_free(&g->frame);
    if (g->pkt) av_packet_free(&g->pkt);
    if (g->dec) avcodec_free_context(&g->dec);
    media_close(&g->media);
    g->next_index = 0;
    g->last_index = -1;
    g->eof = 0;
}

static int decode_audio_stream(avi_media *media, uint32_t ff_index,
                               avi_stream_meta *meta) {
    int draining = 0;
    AVFormatContext *fmt = media->fmt;
    AVStream *stream;
    AVCodecParameters *par;
    const AVCodec *codec;
    AVCodecContext *dec = NULL;
    AVFrame *frame = NULL;
    AVPacket *pkt = NULL;
    SwrContext *swr = NULL;
    AVChannelLayout out_layout;
    uint8_t *pcm = NULL;
    size_t pcm_used = 0;
    size_t pcm_capacity = 0;
    uint32_t out_channels;
    uint32_t out_rate;
    int failed = 0;

    memset(&out_layout, 0, sizeof out_layout);
    if (!fmt || ff_index >= fmt->nb_streams) return 0;
    stream = fmt->streams[ff_index];
    par = stream->codecpar;
    out_channels = (uint32_t)par->ch_layout.nb_channels;
    out_rate = (uint32_t)par->sample_rate;
    if (out_channels == 0 || out_rate == 0) return 0;

    if (par->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
        av_channel_layout_default(&out_layout, (int)out_channels);
    } else if (av_channel_layout_copy(&out_layout, &par->ch_layout) < 0) {
        return 0;
    }

    codec = avcodec_find_decoder(par->codec_id);
    if (!codec) {
        av_channel_layout_uninit(&out_layout);
        return 0;
    }
    dec = avcodec_alloc_context3(codec);
    if (!dec) {
        av_channel_layout_uninit(&out_layout);
        return 0;
    }
    if (avcodec_parameters_to_context(dec, par) < 0 ||
        avcodec_open2(dec, codec, NULL) < 0) {
        avcodec_free_context(&dec);
        av_channel_layout_uninit(&out_layout);
        return 0;
    }
    frame = av_frame_alloc();
    pkt = av_packet_alloc();
    if (!frame || !pkt) {
        goto done;
    }

    /* find_stream_info may have consumed packets; put the demuxer back at the
     * start of the AVI before decoding this audio stream. */
    av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD);

    for (;;) {
        int ret = avcodec_receive_frame(dec, frame);
        if (ret == AVERROR_EOF) break;
        if (ret == 0) {
            int in_channels = frame->ch_layout.nb_channels;
            AVChannelLayout in_layout;
            int in_rate = frame->sample_rate;
            enum AVSampleFormat in_format =
                (enum AVSampleFormat)frame->format;
            int max_out;
            size_t bytes;
            int16_t *temp;
            uint8_t *out_ptr;
            int got;

            if (in_channels <= 0) {
                av_frame_unref(frame);
                continue;
            }
            memset(&in_layout, 0, sizeof in_layout);
            if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
                av_channel_layout_default(&in_layout, in_channels);
            } else if (av_channel_layout_copy(&in_layout, &frame->ch_layout) < 0) {
                av_frame_unref(frame);
                continue;
            }
            if (!in_rate) in_rate = (int)out_rate;
            if (!swr) {
                int config = swr_alloc_set_opts2(
                    &swr, &out_layout, AV_SAMPLE_FMT_S16, (int)out_rate,
                    &in_layout, in_format, in_rate, 0, NULL);
                if (config < 0 || !swr || swr_init(swr) < 0) {
                    av_channel_layout_uninit(&in_layout);
                    failed = 1;
                    av_frame_unref(frame);
                    break;
                }
            }
            max_out = swr_get_out_samples(swr, frame->nb_samples);
            if (max_out > 0) {
                bytes = (size_t)max_out * out_channels * sizeof(int16_t);
                temp = (int16_t *)malloc(bytes);
                if (!temp) {
                    av_channel_layout_uninit(&in_layout);
                    failed = 1;
                    av_frame_unref(frame);
                    break;
                }
                out_ptr = (uint8_t *)temp;
                got = swr_convert(swr, &out_ptr, max_out,
                                  (const uint8_t **)frame->extended_data,
                                  frame->nb_samples);
                if (got > 0) {
                    size_t frame_bytes =
                        (size_t)got * out_channels * sizeof(int16_t);
                    if (pcm_used + frame_bytes > pcm_capacity) {
                        size_t new_capacity = pcm_capacity ? pcm_capacity : 65536;
                        uint8_t *grown;
                        while (new_capacity < pcm_used + frame_bytes)
                            new_capacity *= 2;
                        grown = (uint8_t *)realloc(pcm, new_capacity);
                        if (!grown) {
                            free(temp);
                            av_channel_layout_uninit(&in_layout);
                            failed = 1;
                            av_frame_unref(frame);
                            break;
                        }
                        pcm = grown;
                        pcm_capacity = new_capacity;
                    }
                    memcpy(pcm + pcm_used, temp, frame_bytes);
                    pcm_used += frame_bytes;
                }
                free(temp);
            }
            av_channel_layout_uninit(&in_layout);
            av_frame_unref(frame);
            continue;
        }
        if (ret != AVERROR(EAGAIN)) {
            failed = 1;
            break;
        }
        if (draining) break;

        {
            int packet_found = 0;
            while (av_read_frame(fmt, pkt) >= 0) {
                if (pkt->stream_index == (int)ff_index) {
                    packet_found = 1;
                    break;
                }
                av_packet_unref(pkt);
            }
            if (!packet_found) {
                if (avcodec_send_packet(dec, NULL) < 0) {
                    failed = 1;
                    break;
                }
                draining = 1;
            } else {
                ret = avcodec_send_packet(dec, pkt);
                av_packet_unref(pkt);
                if (ret < 0 && ret != AVERROR(EAGAIN)) {
                    failed = 1;
                    break;
                }
            }
        }
    }

done:
    if (failed)
        fprintf(stderr, "[avi] audio decode failed for stream %u\n",
                (unsigned)ff_index);
    swr_free(&swr);
    if (frame) av_frame_free(&frame);
    if (pkt) av_packet_free(&pkt);
    if (dec) avcodec_free_context(&dec);
    av_channel_layout_uninit(&out_layout);

    meta->audio_rate = out_rate;
    meta->audio_channels = out_channels;
    meta->audio_block_align = out_channels * 2u;
    meta->audio = (int16_t *)pcm;
    meta->audio_sample_count = (uint32_t)(pcm_used /
                                          (out_channels * 2u));
    meta->length = meta->audio_sample_count;
    meta->start = 0;
    meta->sample_size = meta->audio_block_align;
    if (!failed && media_trace()) {
        fprintf(stderr,
                "[avi] audio stream %u: %u Hz, %u ch, %u sample frames\n",
                (unsigned)ff_index, (unsigned)meta->audio_rate,
                (unsigned)meta->audio_channels,
                (unsigned)meta->audio_sample_count);
    }
    return !failed || pcm_used != 0;
}

uint32_t avi_hle_file_open(uint32_t ppfile, uint32_t path, uint32_t mode,
                          uint32_t handler) {
    const char *guest_path;
    char host_path[1024];
    avi_media media;
    avi_file *f = NULL;
    uint32_t i;
    uint32_t video_index = 0xFFFFFFFFu;
    int have_video = 0;
    uint32_t movie_audio_rate = 0, movie_audio_channels = 0;
    int movie_audio = 0;

    (void)mode;
    (void)handler;
    if (ppfile) {
        uint32_t *out = (uint32_t *)hle_ptr(ppfile);
        if (out) *out = 0;
    }
    guest_path = (const char *)hle_ptr(path);
    if (!ppfile || !guest_path) return AVIERR_FILECANTOPEN;
    if (media_skip()) {
        if (media_trace())
            fprintf(stderr, "[avi] LEGOCHESS_MEDIA_SKIP: skipping \"%s\"\n",
                    guest_path);
        return AVIERR_FILECANTOPEN;
    }
    if (!hle_host_path(guest_path, host_path, sizeof host_path)) {
        if (media_trace())
            fprintf(stderr, "[avi] cannot resolve \"%s\"\n", guest_path);
        return AVIERR_FILECANTOPEN;
    }
    if (media_trace())
        fprintf(stderr, "[avi] open guest=\"%s\" host=\"%s\"\n",
                guest_path, host_path);
    if (!media_open(&media, host_path)) {
        if (media_trace())
            fprintf(stderr, "[avi] FFmpeg could not open \"%s\"\n", host_path);
        return AVIERR_FILECANTOPEN;
    }

    f = file_create();
    if (!f) {
        media_close(&media);
        return AVIERR_MEMORY;
    }
    f->host_path = dup_string(host_path);
    if (!f->host_path) {
        media_close(&media);
        file_destroy(f);
        return AVIERR_MEMORY;
    }
    f->stream_count = media.fmt->nb_streams;
    f->streams = (avi_stream_meta *)calloc(f->stream_count,
                                           sizeof *f->streams);
    if (!f->streams) {
        media_close(&media);
        file_destroy(f);
        return AVIERR_MEMORY;
    }

    for (i = 0; i < f->stream_count; ++i) {
        AVStream *stream = media.fmt->streams[i];
        AVCodecParameters *par = stream->codecpar;
        avi_stream_meta *meta = &f->streams[i];
        AVRational fps;

        meta->ff_index = i;
        meta->fcc_type = ffmpeg_fcc(par);
        meta->fcc_handler = ffmpeg_fourcc(par);
        meta->start = 0;
        meta->length = 0;
        meta->kind = 2;

        if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
            meta->kind = 0;
            meta->width = (uint32_t)par->width;
            meta->height = (uint32_t)par->height;
            fps = av_guess_frame_rate(media.fmt, stream, NULL);
            if (fps.num <= 0 || fps.den <= 0) fps = stream->avg_frame_rate;
            if (fps.num <= 0 || fps.den <= 0) {
                fps.num = 15;
                fps.den = 1;
            }
            meta->fps_num = (uint32_t)fps.num;
            meta->fps_den = (uint32_t)fps.den;
            if (stream->nb_frames > 0) {
                meta->frame_count = (uint32_t)stream->nb_frames;
            } else if (stream->duration > 0) {
                int64_t frames = av_rescale_q(stream->duration,
                                              stream->time_base,
                                              av_inv_q(fps));
                meta->frame_count = frames > 0 ? (uint32_t)frames : 0;
            }
            meta->length = meta->frame_count;
            if (!have_video) {
                have_video = 1;
                video_index = i;
            }
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
            meta->kind = 1;
            meta->audio_rate = (uint32_t)par->sample_rate;
            meta->audio_channels = (uint32_t)par->ch_layout.nb_channels;
            if (meta->audio_channels) {
                meta->audio_block_align = meta->audio_channels * 2u;
                meta->sample_size = meta->audio_block_align;
            }
        }
    }

    /* Decode each audio stream once into a PCM buffer.  The engine reads audio
     * per video frame with AVIStreamRead, so random access into a complete
     * buffer is cheap and avoids codec seeking. */
    for (i = 0; i < f->stream_count; ++i) {
        if (f->streams[i].kind == 1) {
            decode_audio_stream(&media, i, &f->streams[i]);
        }
    }
    for (i = 0; i < f->stream_count; ++i) {
        avi_stream_meta *meta = &f->streams[i];
        if (meta->kind == 1 && meta->audio && meta->audio_sample_count > 0 &&
            meta->audio_rate > 0 && meta->audio_channels > 0) {
            movie_audio = 1;
            movie_audio_rate = meta->audio_rate;
            movie_audio_channels = meta->audio_channels;
            break;
        }
    }

    f->info.dwStreams = f->stream_count;
    f->info.dwMaxBytesPerSec = media.fmt->bit_rate > 0 ?
        (uint32_t)(media.fmt->bit_rate / 8) : 0;
    f->info.dwCaps = 1;                  /* AVIFILECAPS_CANREAD */
    f->info.dwSuggestedBufferSize = 0;
    if (have_video) {
        avi_stream_meta *meta = &f->streams[video_index];
        f->info.dwWidth = meta->width;
        f->info.dwHeight = meta->height;
        f->info.dwScale = meta->fps_den;
        f->info.dwRate = meta->fps_num;
        f->info.dwLength = meta->frame_count;
    }
    memcpy(f->info.szFileType, "AVI", 4);

    media_close(&media);

    {
        uint32_t *out = (uint32_t *)hle_ptr(ppfile);
        if (!out) {
            file_release(f);
            return AVIERR_BADPARAM;
        }
        *out = hle_va(f);
    }
    if (movie_audio) {
        f->movie_audio = 1;
        hle_audio_set_movie_format((int)movie_audio_rate,
                                   (int)movie_audio_channels, 16);
        if (media_trace())
            fprintf(stderr, "[avi] movie audio bus: %u Hz, %u ch, 16-bit\n",
                    (unsigned)movie_audio_rate,
                    (unsigned)movie_audio_channels);
    }
    if (media_trace()) {
        fprintf(stderr, "[avi] opened: %u streams, video=%s %ux%u, %u frames\n",
                (unsigned)f->stream_count, have_video ? "yes" : "no",
                (unsigned)f->info.dwWidth, (unsigned)f->info.dwHeight,
                (unsigned)f->info.dwLength);
        for (i = 0; i < f->stream_count; ++i) {
            avi_stream_meta *meta = &f->streams[i];
            char fcc[5];
            fourcc_text(meta->fcc_type, fcc);
            fprintf(stderr,
                    "[avi]   stream %u: type=%s kind=%d start=%u length=%u",
                    (unsigned)i, fcc, meta->kind, (unsigned)meta->start,
                    (unsigned)meta->length);
            if (meta->kind == 0) {
                fprintf(stderr, " %ux%u %u/%u fps",
                        (unsigned)meta->width, (unsigned)meta->height,
                        (unsigned)meta->fps_num, (unsigned)meta->fps_den);
            } else if (meta->kind == 1) {
                fprintf(stderr, " %u Hz %u ch (%u samples)",
                        (unsigned)meta->audio_rate,
                        (unsigned)meta->audio_channels,
                        (unsigned)meta->audio_sample_count);
            }
            fputc('\n', stderr);
        }
    }
    return AVIERR_OK;
}

uint32_t avi_hle_file_release(uint32_t handle) {
    avi_file *f = file_find(handle);
    if (!f) return AVIERR_BADHANDLE;
    file_release(f);
    return AVIERR_OK;
}

uint32_t avi_hle_file_info(uint32_t handle, uint32_t info, uint32_t size) {
    avi_file *f = file_find(handle);
    uint8_t *dst;
    uint32_t required = (uint32_t)sizeof(avi_file_info);
    if (!f || !info) return AVIERR_BADHANDLE;
    if (size > required) size = required;
    dst = (uint8_t *)hle_ptr(info);
    if (!dst) return AVIERR_BADPARAM;
    memcpy(dst, &f->info, size);
    return AVIERR_OK;
}

uint32_t avi_hle_file_get_stream(uint32_t handle, uint32_t ppstream,
                                 uint32_t fcc_type, uint32_t lparam) {
    avi_file *f = file_find(handle);
    avi_stream *s;
    uint32_t index = 0xFFFFFFFFu;
    uint32_t i;
    uint32_t seen = 0;

    if (!f || !ppstream) return AVIERR_BADPARAM;
    if (fcc_type == 0) {
        if (lparam < f->stream_count) index = lparam;
    } else {
        for (i = 0; i < f->stream_count; ++i) {
            if (f->streams[i].fcc_type == fcc_type) {
                if (seen == lparam) {
                    index = i;
                    break;
                }
                ++seen;
            }
        }
    }
    {
        uint32_t *out = (uint32_t *)hle_ptr(ppstream);
        if (out) *out = 0;
    }
    if (index == 0xFFFFFFFFu) return AVIERR_BADPARAM;
    s = (avi_stream *)hle_alloc((uint32_t)sizeof *s);
    if (!s) return AVIERR_MEMORY;
    memset(s, 0, sizeof *s);
    s->magic = AVI_MAGIC_STREAM;
    s->file = f;
    s->index = index;
    s->refs = 1;
    s->next = g_streams;
    g_streams = s;
    file_addref(f);
    {
        uint32_t *out = (uint32_t *)hle_ptr(ppstream);
        if (!out) {
            stream_release(s);
            return AVIERR_BADPARAM;
        }
        *out = hle_va(s);
    }
    return AVIERR_OK;
}

uint32_t avi_hle_stream_release(uint32_t handle) {
    avi_stream *s = stream_find(handle);
    if (!s) return AVIERR_BADHANDLE;
    stream_release(s);
    return AVIERR_OK;
}

uint32_t avi_hle_stream_addref(uint32_t handle) {
    avi_stream *s = stream_find(handle);
    if (!s) return AVIERR_BADHANDLE;
    stream_addref(s);
    return AVIERR_OK;
}

uint32_t avi_hle_stream_length(uint32_t handle) {
    avi_stream *s = stream_find(handle);
    if (!s) return 0;
    return s->file->streams[s->index].length;
}

uint32_t avi_hle_stream_start(uint32_t handle) {
    avi_stream *s = stream_find(handle);
    if (!s) return 0;
    return s->file->streams[s->index].start;
}

uint32_t avi_hle_stream_info(uint32_t handle, uint32_t info, uint32_t size) {
    avi_stream *s = stream_find(handle);
    avi_stream_meta *meta;
    avi_stream_info out;
    uint8_t *dst;
    if (!s || !info) return AVIERR_BADHANDLE;
    meta = &s->file->streams[s->index];
    memset(&out, 0, sizeof out);
    out.fccType = meta->fcc_type;
    out.fccHandler = meta->fcc_handler;
    out.wPriority = 0xFFFF;
    out.wLanguage = 0xFFFF;
    out.dwQuality = 0xFFFFFFFFu;
    out.dwEditCount = 0;
    out.dwFormatChangeCount = 0;
    if (meta->kind == 0) {
        out.dwScale = meta->fps_den;
        out.dwRate = meta->fps_num;
        out.dwStart = meta->start;
        out.dwLength = meta->length;
        out.dwSampleSize = 0;
        out.rcFrame.right = (int32_t)meta->width;
        out.rcFrame.bottom = (int32_t)meta->height;
        strcpy(out.szName, "Video");
    } else if (meta->kind == 1) {
        out.dwScale = 1;
        out.dwRate = meta->audio_rate;
        out.dwStart = meta->start;
        out.dwLength = meta->length;
        out.dwSampleSize = meta->sample_size;
        strcpy(out.szName, "Audio");
    } else {
        strcpy(out.szName, "Stream");
    }
    if (size > sizeof out) size = sizeof out;
    dst = (uint8_t *)hle_ptr(info);
    if (!dst) return AVIERR_BADPARAM;
    memcpy(dst, &out, size);
    return AVIERR_OK;
}

static int get_format_size(const avi_stream_meta *meta) {
    if (meta->kind == 1) return (int)sizeof(avi_wave_format);
    if (meta->kind == 0) return (int)sizeof(avi_bitmap_info_header);
    return 0;
}

uint32_t avi_hle_stream_read_format(uint32_t handle, int32_t position,
                                    uint32_t format, uint32_t cb_format) {
    avi_stream *s = stream_find(handle);
    avi_stream_meta *meta;
    uint32_t required;
    uint32_t capacity;
    uint8_t *dst;

    (void)position;
    if (!s) return AVIERR_BADHANDLE;
    meta = &s->file->streams[s->index];
    required = (uint32_t)get_format_size(meta);
    if (!required) return AVIERR_BADFORMAT;
    if (!cb_format) return AVIERR_BADPARAM;
    capacity = *(uint32_t *)hle_ptr(cb_format);
    if (!format) {
        *(uint32_t *)hle_ptr(cb_format) = required;
        return AVIERR_OK;
    }
    if (capacity < required) {
        *(uint32_t *)hle_ptr(cb_format) = required;
        return AVIERR_BADSIZE;
    }
    dst = (uint8_t *)hle_ptr(format);
    if (!dst) return AVIERR_BADPARAM;
    if (meta->kind == 1) {
        avi_wave_format wf;
        memset(&wf, 0, sizeof wf);
        wf.wFormatTag = 1; /* WAVE_FORMAT_PCM, normalized 16-bit */
        wf.nChannels = (uint16_t)meta->audio_channels;
        wf.nSamplesPerSec = meta->audio_rate;
        wf.nBlockAlign = (uint16_t)meta->audio_block_align;
        wf.nAvgBytesPerSec = meta->audio_rate * meta->audio_block_align;
        wf.wBitsPerSample = 16;
        wf.cbSize = 0;
        memcpy(dst, &wf, sizeof wf);
    } else {
        avi_bitmap_info_header bi;
        uint32_t stride = (meta->width * 2u + 3u) & ~3u;
        memset(&bi, 0, sizeof bi);
        bi.biSize = (uint32_t)sizeof bi;
        bi.biWidth = (int32_t)meta->width;
        bi.biHeight = (int32_t)meta->height;
        bi.biPlanes = 1;
        bi.biBitCount = 16;
        bi.biCompression = 0; /* BI_RGB */
        bi.biSizeImage = stride * meta->height;
        memcpy(dst, &bi, sizeof bi);
    }
    *(uint32_t *)hle_ptr(cb_format) = required;
    return AVIERR_OK;
}

uint32_t avi_hle_stream_read(uint32_t handle, int32_t start, int32_t length,
                             uint32_t buffer, uint32_t cb_buffer,
                             uint32_t out_bytes, uint32_t out_samples) {
    avi_stream *s = stream_find(handle);
    avi_stream_meta *meta;
    uint32_t frames;
    uint32_t available;
    uint32_t max_frames;
    uint32_t bytes;
    uint8_t *dst;

    if (!s) return AVIERR_BADHANDLE;
    meta = &s->file->streams[s->index];
    if (meta->kind != 1) return AVIERR_BADFORMAT;
    if (out_bytes) *(uint32_t *)hle_ptr(out_bytes) = 0;
    if (out_samples) *(uint32_t *)hle_ptr(out_samples) = 0;
    if (!meta->audio || !meta->audio_block_align) return AVIERR_OK;
    if (start < 0) start = 0;
    if (length < 0) length = 0;
    {
        static int read_trace_count;
        if (media_trace() && (read_trace_count < 3 ||
                              (read_trace_count % 120) == 0)) {
            fprintf(stderr,
                    "[avi] audio read start=%d length=%d cb=%u (total=%u)\n",
                    (int)start, (int)length, (unsigned)cb_buffer,
                    (unsigned)meta->audio_sample_count);
        }
        ++read_trace_count;
    }
    max_frames = meta->audio_block_align ?
        cb_buffer / meta->audio_block_align : 0;
    frames = (uint32_t)length;
    if (frames > max_frames) frames = max_frames;
    available = meta->audio_sample_count > (uint32_t)start ?
        meta->audio_sample_count - (uint32_t)start : 0;
    if (frames > available) frames = available;
    if (!frames || !buffer) return AVIERR_OK;
    dst = (uint8_t *)hle_ptr(buffer);
    if (!dst) return AVIERR_BADPARAM;
    bytes = frames * meta->audio_block_align;
    memcpy(dst, (const uint8_t *)meta->audio +
                (size_t)(uint32_t)start * meta->audio_block_align, bytes);
    if (out_bytes) *(uint32_t *)hle_ptr(out_bytes) = bytes;
    if (out_samples) *(uint32_t *)hle_ptr(out_samples) = frames;
    return AVIERR_OK;
}

static int getter_ensure_dib(avi_getter *g, uint32_t width, uint32_t height) {
    uint64_t needed;
    uint32_t stride, bytes_per_pixel;
    uint8_t *dib;
    avi_bitmap_info_header *bi;

    if (!width || !height || width > 8192 || height > 8192) return 0;
    if (g->dib_bitcount != 16 && g->dib_bitcount != 24 &&
        g->dib_bitcount != 32) return 0;
    bytes_per_pixel = g->dib_bitcount == 16 ? 2u :
                      g->dib_bitcount == 24 ? 3u : 4u;
    stride = (width * bytes_per_pixel + 3u) & ~3u;
    needed = (uint64_t)sizeof(avi_bitmap_info_header) +
             (uint64_t)stride * height;
    if (needed > 0x7FFFFFFFu) return 0;
    if (g->dib && g->dib_capacity >= (uint32_t)needed) {
        bi = (avi_bitmap_info_header *)g->dib;
        bi->biWidth = (int32_t)width;
        bi->biHeight = g->dib_topdown ? -(int32_t)height : (int32_t)height;
        bi->biBitCount = g->dib_bitcount;
        bi->biCompression = 0;
        bi->biSizeImage = stride * height;
        g->dib_stride = stride;
        return 1;
    }
    if (g->dib) {
        hle_free(g->dib);
        g->dib = NULL;
        g->dib_va = 0;
        g->dib_capacity = 0;
    }
    dib = (uint8_t *)hle_alloc((uint32_t)needed);
    if (!dib) return 0;
    g->dib = dib;
    g->dib_va = hle_va(dib);
    g->dib_capacity = (uint32_t)needed;
    bi = (avi_bitmap_info_header *)dib;
    memset(bi, 0, sizeof *bi);
    bi->biSize = (uint32_t)sizeof *bi;
    bi->biWidth = (int32_t)width;
    bi->biHeight = g->dib_topdown ? -(int32_t)height : (int32_t)height;
    bi->biPlanes = 1;
    bi->biBitCount = g->dib_bitcount;
    bi->biCompression = 0;
    bi->biSizeImage = stride * height;
    g->dib_stride = stride;
    return 1;
}

static int rgb555_source_format(enum AVPixelFormat format) {
    return format == AV_PIX_FMT_RGB555LE || format == AV_PIX_FMT_RGB555BE ||
           format == AV_PIX_FMT_BGR555LE || format == AV_PIX_FMT_BGR555BE;
}

static int getter_convert(avi_getter *g) {
    AVFrame *frame = g->frame;
    uint32_t width = g->width, height = g->height;
    uint32_t src_width, src_height;
    enum AVPixelFormat target_format;
    struct SwsContext *sws;
    uint8_t *dst_data[4];
    int dst_linesize[4];
    static int format_logged;

    if (!frame) return 0;
    src_width = (uint32_t)frame->width;
    src_height = (uint32_t)frame->height;
    if (media_trace() && !format_logged) {
        format_logged = 1;
        fprintf(stderr, "[avi] first frame format %d (%s)\n",
                (int)frame->format,
                av_get_pix_fmt_name((enum AVPixelFormat)frame->format));
    }
    if (!getter_ensure_dib(g, width, height)) return 0;
    target_format = g->dib_bitcount == 16 ? AV_PIX_FMT_RGB555LE :
                    g->dib_bitcount == 24 ? AV_PIX_FMT_BGR24 : AV_PIX_FMT_BGRA;
    sws = sws_getCachedContext(g->sws, (int)src_width, (int)src_height,
                               (enum AVPixelFormat)frame->format,
                               (int)width, (int)height, target_format,
                               SWS_BILINEAR, NULL, NULL, NULL);
    if (!sws) return 0;
    g->sws = sws;
    dst_data[0] = g->dib + sizeof(avi_bitmap_info_header);
    dst_data[1] = NULL;
    dst_data[2] = NULL;
    dst_data[3] = NULL;
    dst_linesize[0] = (int)g->dib_stride;
    dst_linesize[1] = 0;
    dst_linesize[2] = 0;
    dst_linesize[3] = 0;
    sws_scale(sws, (const uint8_t * const *)frame->data, frame->linesize, 0,
              (int)src_height, dst_data, dst_linesize);
    /* The engine keys 24-bit advisor frames against 0x00808090. Its original
     * RGB555-to-24-bit decoder zero-extended each 5-bit channel (v << 3), while
     * swscale replicates the high bits (e.g. 0x84 for 5-bit 16), which breaks
     * the key. Quantize the converted channels back to the original 5-bit grid. */
    if (g->dib_bitcount >= 24 && rgb555_source_format((enum AVPixelFormat)frame->format)) {
        uint8_t *base = g->dib + sizeof(avi_bitmap_info_header);
        uint32_t pixel_bytes = g->dib_bitcount / 8u;
        uint32_t y;
        for (y = 0; y < height; ++y) {
            uint8_t *row = base + (size_t)y * g->dib_stride;
            uint32_t x;
            for (x = 0; x < width; ++x) {
                uint8_t *pixel = row + (size_t)x * pixel_bytes;
                pixel[0] &= 0xF8u;
                pixel[1] &= 0xF8u;
                pixel[2] &= 0xF8u;
            }
        }
    }
    if (!g->dib_topdown) {
        uint8_t *base = g->dib + sizeof(avi_bitmap_info_header);
        uint32_t y;
        for (y = 0; y < height / 2u; ++y) {
            uint8_t *a = base + (size_t)y * g->dib_stride;
            uint8_t *b = base + (size_t)(height - 1u - y) * g->dib_stride;
            uint32_t x;
            for (x = 0; x < g->dib_stride; ++x) {
                uint8_t t = a[x];
                a[x] = b[x];
                b[x] = t;
            }
        }
    }
    return 1;
}

static int getter_open_media(avi_getter *g) {
    AVFormatContext *fmt;
    AVStream *stream = NULL;
    AVCodecParameters *par;
    const AVCodec *codec;
    uint32_t i;
    int found = -1;

    getter_close_media(g);
    if (!media_open(&g->media, g->host_path)) return 0;
    fmt = g->media.fmt;
    if (g->ff_index < fmt->nb_streams &&
        fmt->streams[g->ff_index]->codecpar->codec_type ==
            AVMEDIA_TYPE_VIDEO) {
        found = (int)g->ff_index;
    } else {
        for (i = 0; i < fmt->nb_streams; ++i) {
            if (fmt->streams[i]->codecpar->codec_type ==
                AVMEDIA_TYPE_VIDEO) {
                found = (int)i;
                break;
            }
        }
    }
    if (found < 0) goto fail;
    g->ff_index = (uint32_t)found;
    stream = fmt->streams[found];
    par = stream->codecpar;
    codec = avcodec_find_decoder(par->codec_id);
    if (!codec) goto fail;
    g->dec = avcodec_alloc_context3(codec);
    if (!g->dec) goto fail;
    if (avcodec_parameters_to_context(g->dec, par) < 0 ||
        avcodec_open2(g->dec, codec, NULL) < 0) {
        goto fail;
    }
    g->frame = av_frame_alloc();
    g->pkt = av_packet_alloc();
    if (!g->frame || !g->pkt) goto fail;
    g->next_index = 0;
    g->last_index = -1;
    g->eof = 0;
    av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
    if (media_trace()) {
        fprintf(stderr, "[avi] getter open stream %u: %ux%u, %u frames\n",
                (unsigned)g->ff_index, (unsigned)g->width,
                (unsigned)g->height, (unsigned)g->frame_count);
    }
    return 1;
fail:
    getter_close_media(g);
    return 0;
}

static int getter_decode_next(avi_getter *g) {
    AVFormatContext *fmt = g->media.fmt;
    AVCodecContext *dec = g->dec;
    AVFrame *frame = g->frame;
    AVPacket *pkt = g->pkt;

    if (!fmt || !dec || !frame || !pkt) return 0;
    for (;;) {
        int ret;
        av_frame_unref(frame);
        ret = avcodec_receive_frame(dec, frame);
        if (ret == 0) return 1;
        if (ret == AVERROR_EOF) {
            g->eof = 1;
            return 0;
        }
        if (ret != AVERROR(EAGAIN)) return 0;
        if (g->eof) return 0;
        {
            int packet_found = 0;
            while (av_read_frame(fmt, pkt) >= 0) {
                if (pkt->stream_index == (int)g->ff_index) {
                    packet_found = 1;
                    break;
                }
                av_packet_unref(pkt);
            }
            if (!packet_found) {
                if (avcodec_send_packet(dec, NULL) < 0) {
                    g->eof = 1;
                    return 0;
                }
                g->eof = 1;
            } else {
                ret = avcodec_send_packet(dec, pkt);
                av_packet_unref(pkt);
                if (ret < 0 && ret != AVERROR(EAGAIN)) {
                    g->eof = 1;
                    return 0;
                }
            }
        }
    }
}

uint32_t avi_hle_stream_get_frame_open(uint32_t handle, uint32_t wanted) {
    avi_stream *s = stream_find(handle);
    avi_getter *g;
    avi_stream_meta *meta;
    const avi_bitmap_info_header *wanted_bi = NULL;
    uint32_t req_width, req_height;
    uint16_t requested_bits = 32;
    int requested_topdown = 0;
    if (!s) return 0;
    if (s->file->streams[s->index].kind != 0) return 0;
    meta = &s->file->streams[s->index];
    req_width = meta->width;
    req_height = meta->height;
    if (wanted) {
        wanted_bi = (const avi_bitmap_info_header *)hle_ptr(wanted);
        if (wanted_bi && wanted_bi->biSize >= sizeof *wanted_bi) {
            int32_t wanted_height = wanted_bi->biHeight;
            if (wanted_bi->biWidth > 0) req_width = (uint32_t)wanted_bi->biWidth;
            if (wanted_height != 0) {
                if (wanted_height < 0) wanted_height = -wanted_height;
                req_height = (uint32_t)wanted_height;
                requested_topdown = wanted_bi->biHeight < 0;
            }
            if (wanted_bi->biCompression == 0 &&
                (wanted_bi->biBitCount == 16 || wanted_bi->biBitCount == 24 ||
                 wanted_bi->biBitCount == 32))
                requested_bits = wanted_bi->biBitCount;
        }
    }
    g = (avi_getter *)hle_alloc((uint32_t)sizeof *g);
    if (!g) return 0;
    memset(g, 0, sizeof *g);
    g->magic = AVI_MAGIC_GETTER;
    g->stream = s;
    g->ff_index = meta->ff_index;
    g->width = req_width;
    g->height = req_height;
    g->dib_bitcount = requested_bits;
    g->dib_topdown = requested_topdown;
    g->frame_count = meta->frame_count;
    g->host_path = dup_string(s->file->host_path);
    g->next_index = 0;
    g->last_index = -1;
    g->media.fd = -1;
    if (!g->host_path) {
        hle_free(g);
        return 0;
    }
    g->next = g_getters;
    g_getters = g;
    stream_addref(s);
    if (!getter_open_media(g)) {
        getter_destroy(g);
        return 0;
    }
    if (media_trace()) {
        if (wanted_bi && wanted_bi->biSize >= sizeof *wanted_bi) {
            fprintf(stderr,
                    "[avi] getter wanted: size=%u w=%d h=%d planes=%u bits=%u "
                    "comp=0x%X\n",
                    (unsigned)wanted_bi->biSize, (int)wanted_bi->biWidth,
                    (int)wanted_bi->biHeight, (unsigned)wanted_bi->biPlanes,
                    (unsigned)wanted_bi->biBitCount,
                    (unsigned)wanted_bi->biCompression);
        }
        fprintf(stderr, "[avi] getter format: wanted=%08X -> %ux%u %u-bit %s\n",
                (unsigned)wanted, (unsigned)g->width, (unsigned)g->height,
                (unsigned)g->dib_bitcount,
                g->dib_topdown ? "top-down" : "bottom-up");
    }
    return hle_va(g);
}

uint32_t avi_hle_stream_get_frame(uint32_t handle, int32_t position) {
    avi_getter *g = getter_find(handle);
    if (!g) return 0;
    if (position < 0) position = 0;
    if (g->frame_count > 0 && (uint32_t)position >= g->frame_count)
        position = (int32_t)(g->frame_count - 1);
    if (position == g->last_index) return g->dib_va;

    if ((uint32_t)position < (uint32_t)g->next_index) {
        if (!getter_open_media(g)) return 0;
    }

    while ((uint32_t)position >= (uint32_t)g->next_index) {
        int index;
        if (!getter_decode_next(g)) break;
        index = g->next_index++;
        if (index == position) {
            if (!getter_convert(g)) return 0;
            g->last_index = position;
            if (media_trace() && (g->trace_count < 3 ||
                                  (g->trace_count % 120) == 0)) {
                fprintf(stderr, "[avi] frame %d (%ux%u)\n", index,
                        (unsigned)g->width, (unsigned)g->height);
            }
            g->trace_count++;
            return g->dib_va;
        }
    }
    if (g->last_index >= 0 && g->dib_va) return g->dib_va;
    return 0;
}

uint32_t avi_hle_stream_get_frame_close(uint32_t handle) {
    avi_getter *g = getter_find(handle);
    if (!g) return 0;
    getter_destroy(g);
    return 0;
}

/* Reference-counted handles may still be alive when the engine tears down the
 * AVIFile DLL.  Drop whatever is left so a missed Release cannot keep a movie's
 * FFmpeg contexts or audio buffers alive for the rest of the process. */
void avi_hle_init(void) {
    static int once;
    if (!once) {
        once = 1;
        av_log_set_level(media_trace() ? AV_LOG_INFO : AV_LOG_ERROR);
    }
}

void avi_hle_exit(void) {
    while (g_getters) getter_destroy(g_getters);
    while (g_streams) stream_destroy(g_streams);
    while (g_files) file_destroy(g_files);
}

#else /* !LEGOCHESS_HAVE_FFMPEG */

void avi_hle_init(void) {}
void avi_hle_exit(void) {}
void avi_host_set_media_skip(int enabled) { (void)enabled; }

static void avi_no_ffmpeg(void) {
    static int said;
    if (!said) {
        said = 1;
        fprintf(stderr, "[avi] host was built without FFmpeg; movie playback disabled\n");
    }
}

uint32_t avi_hle_file_open(uint32_t ppfile, uint32_t path, uint32_t mode,
                          uint32_t handler) {
    (void)path; (void)mode; (void)handler;
    avi_no_ffmpeg();
    if (ppfile) *(uint32_t *)hle_ptr(ppfile) = 0;
    return 0x80044000u;
}
uint32_t avi_hle_file_release(uint32_t f) { (void)f; return 0x80044008u; }
uint32_t avi_hle_file_info(uint32_t f, uint32_t i, uint32_t s) {
    (void)f; (void)i; (void)s; return 0x80044008u;
}
uint32_t avi_hle_file_get_stream(uint32_t f, uint32_t pp, uint32_t t,
                                 uint32_t l) {
    (void)f; (void)t; (void)l; if (pp) *(uint32_t *)hle_ptr(pp) = 0;
    return 0x80044006u;
}
uint32_t avi_hle_stream_release(uint32_t s) { (void)s; return 0x80044008u; }
uint32_t avi_hle_stream_addref(uint32_t s) { (void)s; return 0x80044008u; }
uint32_t avi_hle_stream_length(uint32_t s) { (void)s; return 0; }
uint32_t avi_hle_stream_start(uint32_t s) { (void)s; return 0; }
uint32_t avi_hle_stream_read_format(uint32_t s, int32_t p, uint32_t f,
                                    uint32_t c) {
    (void)s; (void)p; (void)f; (void)c; return 0x80044006u;
}
uint32_t avi_hle_stream_read(uint32_t s, int32_t a, int32_t l, uint32_t b,
                             uint32_t cb, uint32_t ob, uint32_t os) {
    (void)s; (void)a; (void)l; (void)b; (void)cb;
    if (ob) *(uint32_t *)hle_ptr(ob) = 0;
    if (os) *(uint32_t *)hle_ptr(os) = 0;
    return 0x80044006u;
}
uint32_t avi_hle_stream_info(uint32_t s, uint32_t i, uint32_t z) {
    (void)s; (void)i; (void)z; return 0x80044008u;
}
uint32_t avi_hle_stream_get_frame_open(uint32_t s, uint32_t w) {
    (void)s; (void)w; return 0;
}
uint32_t avi_hle_stream_get_frame(uint32_t g, int32_t p) {
    (void)g; (void)p; return 0;
}
uint32_t avi_hle_stream_get_frame_close(uint32_t g) {
    (void)g; return 0;
}

#endif
