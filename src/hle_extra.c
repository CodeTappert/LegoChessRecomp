/* Additional Win32 shims needed by LEGO Chess beyond pcrecomp's registry. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avi_host.h"
#include "msadpcm.h"
#include "midi_host.h"
#include "win32hle.h"

/* The 2.06B international executable selects its language from the primary
 * Windows language.  Default to English; the host can override this from the
 * command line for localized game-data directories. */
static uint16_t g_system_langid = 0x0409u;

void hle_extra_set_system_language(uint16_t langid) {
    g_system_langid = langid;
}

/* Port-side click assist. A torso click can land on the empty tile two ranks
 * behind a tall piece. When no piece is selected, find the frontmost friendly
 * piece in the same file that is within two ranks and let the normal selection
 * path run on that square. Destination clicks (selected state != 0) are never
 * touched. Disabled by default; enable with --click-assist or
 * LEGOCHESS_CLICK_ASSIST=1. */
typedef struct {
    uint32_t selected;   /* selected-piece state; non-zero means a move target */
    uint32_t piece;      /* piece type at the mapped square (0xFFFFFFFF = none) */
    uint32_t row;        /* mapped board row */
    uint32_t col;        /* mapped board column */
    uint32_t board;      /* 8x8 byte piece array */
    uint32_t index;      /* board index used by the engine for the mapped tile */
} click_board_layout;

static const click_board_layout g_click_layout_206b = {
    0x653C44u, 0x4846F4u, 0x6A0340u, 0x6A0344u, 0x5B1AC0u, 0x52EEBCu
};
static const click_board_layout g_click_layout_enbase = {
    0x620AA4u, 0x479F00u, 0x66B920u, 0x66B924u, 0x57E920u, 0x51E210u
};
static const click_board_layout g_click_layout_debase = {
    0x622A44u, 0x47BEC0u, 0x66D8C0u, 0x66D8C4u, 0x5808C0u, 0x5201B0u
};

static int g_click_assist = -1;
static uint32_t g_engine_entry;
void hle_extra_set_click_assist(int enabled) { g_click_assist = enabled; }
void hle_extra_set_engine_entry(uint32_t entry) { g_engine_entry = entry; }
static int media_trace(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_MEDIA_TRACE") ? 1 : 0;
    return value;
}
static int click_trace(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_CLICK_ASSIST_TRACE") ? 1 : 0;
    return value;
}
static int click_assist_enabled(void) {
    if (g_click_assist < 0) {
        const char *v = getenv("LEGOCHESS_CLICK_ASSIST");
        g_click_assist = v && v[0] &&
            (!strcmp(v, "1") || !strcmp(v, "on") || !strcmp(v, "true") ||
             !strcmp(v, "yes"));
    }
    return g_click_assist;
}
static const click_board_layout *click_assist_layout(void) {
    switch (g_engine_entry) {
    case 0x004678C0u: return &g_click_layout_enbase;
    case 0x00467BD0u: return &g_click_layout_debase;
    case 0x004712D4u: return &g_click_layout_206b;
    default: return NULL;
    }
}
int click_assist(void) {
    const click_board_layout *layout = click_assist_layout();
    if (click_trace()) {
        fprintf(stderr, "[click-assist] engine=%08X enabled=%d", g_engine_entry,
                click_assist_enabled());
        if (layout) {
            fprintf(stderr, " selected=%08X piece=%08X row=%u col=%u",
                    MEM32(layout->selected), MEM32(layout->piece),
                    MEM32(layout->row), MEM32(layout->col));
        }
        fprintf(stderr, "\n");
    }
    if (!click_assist_enabled()) return 0;
    if (!layout) return 0;
    if (MEM32(layout->selected) != 0) return 0;
    if (MEM32(layout->piece) != 0xFFFFFFFFu) return 0;
    unsigned row = MEM32(layout->row), col = MEM32(layout->col);
    if (row >= 8 || col >= 7) return 0;
    if (MEM8(layout->board + row * 8 + col) != 0) return 0;

    /* The player's side is the one occupying the near (high-column) ranks. */
    int player_high = -1;
    for (int c = 7; c >= 0 && player_high < 0; --c) {
        int high = 0, low = 0;
        for (int r = 0; r < 8; ++r) {
            unsigned p = MEM8(layout->board + r * 8 + c);
            if (!p) continue;
            if (p > 0x10u) ++high; else ++low;
        }
        if (high || low) player_high = high > low;
    }
    if (player_high < 0) return 0;

    for (int c = 7; c > (int)col; --c) {
        unsigned p = MEM8(layout->board + row * 8 + c);
        if (!p) continue;
        if (c - (int)col > 2) continue;
        if ((p > 0x10u) != (player_high != 0)) return 0;
        MEM32(layout->col) = (uint32_t)c;
        MEM32(layout->index) = row * 8 + (7 - c);
        if (click_trace())
            fprintf(stderr, "[click-assist] redirect row=%u col=%u -> col=%d\n",
                    row, col, c);
        return 1;
    }
    return 0;
}

/* Developer test aid: dump the engine-specific board state. */
void hle_extra_dump_board(void) {
    const click_board_layout *layout = click_assist_layout();
    if (!layout) {
        fprintf(stderr, "[click-assist] board dump: no engine layout\n");
        return;
    }
    fprintf(stderr, "[click-assist] board engine=%08X selected=%08X piece=%08X "
            "row=%u col=%u index=%u\n", g_engine_entry,
            MEM32(layout->selected), MEM32(layout->piece),
            MEM32(layout->row), MEM32(layout->col), MEM32(layout->index));
    for (int r = 0; r < 8; ++r) {
        fprintf(stderr, "[click-assist] row %d:", r);
        for (int c = 0; c < 8; ++c)
            fprintf(stderr, " %02X", MEM8(layout->board + r * 8 + c));
        fprintf(stderr, "\n");
    }
}

/* BOOL GetClipCursor(LPRECT lpRect) */
static void x_GetClipCursor(void) {
    uint32_t rect = A32(0);
    if (rect) {
        int w = 0, h = 0, bpp = 0;
        hle_dd_mode(&w, &h, &bpp);
        if (w <= 0 || h <= 0) {
            w = 1024;
            h = 768;
        }
        MEM32(rect) = 0;
        MEM32(rect + 4) = 0;
        MEM32(rect + 8) = (uint32_t)w;
        MEM32(rect + 12) = (uint32_t)h;
    }
    RET(rect ? 1 : 0, 1);
}

/* LANGID GetSystemDefaultLangID(void) */
static void x_GetSystemDefaultLangID(void) {
    fprintf(stderr, "[extra] GetSystemDefaultLangID -> 0x%04X\n",
            (unsigned)g_system_langid);
    RET((uint32_t)g_system_langid, 0);
}

/* The original checks for a CD-ROM with filesystem CDFS and volume label
 * LEGOCHESS. D: is mapped by the host to the extracted data directory, so
 * present it as that disc without needing a mounted image. */
static char drive_letter(const char *root) {
    if (!root || !root[0] || root[1] != ':') return 0;
    char c = root[0];
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* DWORD GetLogicalDrives(void) */
static void x_GetLogicalDrives(void) {
    fprintf(stderr, "[extra] GetLogicalDrives -> A: C: D: Z:\n");
    /* The 2.06B scanner uses only bit 0 to decide whether to scan the drive
     * letters; bit 0 set makes it inspect A:..Z:. */
    RET(0x1u | 0x4u | 0x8u | (1u << 25), 0);   /* A:, C:, D: (fake CD), Z: */
}

/* UINT GetDriveTypeA(LPCSTR root) */
static void x_GetDriveTypeA(void) {
    char d = drive_letter(ASTR(0));
    unsigned type = d == 'D' ? 5u : (d == 'C' || d == 'Z') ? 3u : 1u;
    fprintf(stderr, "[extra] GetDriveTypeA(\"%s\") -> %u\n", ASTR(0) ? ASTR(0) : "", type);
    RET(type, 1);
}

/* BOOL GetVolumeInformationA(root, vol, volN, serial, maxComp, flags, fs, fsN) */
static void x_GetVolumeInformationA(void) {
    char *vol = ASTR(1);
    char *fs = ASTR(6);
    uint32_t vol_n = A32(2), fs_n = A32(7);
    int cd = drive_letter(ASTR(0)) == 'D';
    if (vol && vol_n) snprintf(vol, vol_n, "%s", cd ? "LEGOCHESS" : "HLE");
    if (A32(3)) MEM32(A32(3)) = 0x1234ABCDu;
    if (A32(4)) MEM32(A32(4)) = 255u;
    if (A32(5)) MEM32(A32(5)) = 0x3u;
    if (fs && fs_n) snprintf(fs, fs_n, "%s", cd ? "CDFS" : "NTFS");
    fprintf(stderr, "[extra] GetVolumeInformationA(\"%s\") -> volume=\"%s\" fs=\"%s\"\n",
            ASTR(0) ? ASTR(0) : "", vol ? vol : "", fs ? fs : "");
    RET(1u, 8);
}

/* AVI movie playback: the engine uses AVIFile/AVIStream for the file and
 * stream handles, AVIStreamRead for PCM audio, AVIStreamGetFrame for video
 * frames, and the KLib movie draw slot for presentation.  The FFmpeg-backed
 * implementation is in avi_host.c; it degrades to the old "no movie" behavior
 * if the host was built without FFmpeg. */
static void x_AVIFileInit(void) { avi_hle_init(); RET(0, 0); }
static void x_AVIFileExit(void) { avi_hle_exit(); RET(0, 0); }
static void x_AVIFileOpenA(void) {
    if (media_trace())
        fprintf(stderr, "[media] AVIFileOpenA(file=\"%s\", flags=0x%X)\n",
                ASTR(1) ? ASTR(1) : "", (unsigned)A32(2));
    RET(avi_hle_file_open(A32(0), A32(1), A32(2), A32(3)), 4);
}
static void x_AVIFileInfoA(void) {
    RET(avi_hle_file_info(A32(0), A32(1), A32(2)), 3);
}
static void x_AVIFileGetStream(void) {
    if (media_trace())
        fprintf(stderr, "[media] AVIFileGetStream(file=%08X, type=%c%c%c%c, lParam=%u)\n",
                (unsigned)A32(0), (int)(A32(2) & 0xFF), (int)((A32(2) >> 8) & 0xFF),
                (int)((A32(2) >> 16) & 0xFF), (int)((A32(2) >> 24) & 0xFF),
                (unsigned)A32(3));
    RET(avi_hle_file_get_stream(A32(0), A32(1), A32(2), A32(3)), 4);
}
static void x_AVIFileRelease(void) {
    RET(avi_hle_file_release(A32(0)), 1);
}
static void x_AVIStreamRelease(void) {
    RET(avi_hle_stream_release(A32(0)), 1);
}
static void x_AVIStreamAddRef(void) {
    RET(avi_hle_stream_addref(A32(0)), 1);
}
static void x_AVIStreamLength(void) {
    RET(avi_hle_stream_length(A32(0)), 1);
}
static void x_AVIStreamStart(void) {
    RET(avi_hle_stream_start(A32(0)), 1);
}
static void x_AVIStreamReadFormat(void) {
    RET(avi_hle_stream_read_format(A32(0), (int32_t)A32(1), A32(2), A32(3)), 4);
}
static void x_AVIStreamRead(void) {
    RET(avi_hle_stream_read(A32(0), (int32_t)A32(1), (int32_t)A32(2),
                            A32(3), A32(4), A32(5), A32(6)), 7);
}
static void x_AVIStreamInfoA(void) {
    RET(avi_hle_stream_info(A32(0), A32(1), A32(2)), 3);
}
static void x_AVIStreamGetFrameOpen(void) {
    if (media_trace())
        fprintf(stderr, "[media] AVIStreamGetFrameOpen(stream=%08X, wanted=%08X)\n",
                (unsigned)A32(0), (unsigned)A32(1));
    RET(avi_hle_stream_get_frame_open(A32(0), A32(1)), 2);
}
static void x_AVIStreamGetFrame(void) {
    RET(avi_hle_stream_get_frame(A32(0), (int32_t)A32(1)), 2);
}
static void x_AVIStreamGetFrameClose(void) {
    RET(avi_hle_stream_get_frame_close(A32(0)), 1);
}

/* MMRESULT timeGetSystemTime(MMTIME *pmmt, UINT cbmmt) */
static void x_timeGetSystemTime(void) {
    uint32_t p = A32(0);
    if (p) {
        MEM32(p) = 1u;                    /* TIME_MS */
        MEM32(p + 4) = hle_ticks_ms();
    }
    RET(0u, 2);
}

/* MIDI playback. The game opens a WINMM MIDI stream, fills two 0x800-byte
 * MIDIHDR buffers and relies on MOM_DONE/MOM_POSITIONCB callbacks to refill
 * them. The platform backend supplies the actual device. */
#define MMSYSERR_NOERROR 0u
#define MMSYSERR_ALLOCATED 4u
#define MMSYSERR_INVALHANDLE 5u
#define MMSYSERR_NODRIVER 6u
#define MMSYSERR_INVALPARAM 11u
#define MOM_DONE 0x3C9u
#define MOM_POSITIONCB 0x3CAu
#define MHDR_DONE 0x1u
#define MHDR_PREPARED 0x2u
#define MHDR_INQUEUE 0x4u
#define CALLBACK_FUNCTION 0x00030000u
#define CALLBACK_WINDOW 0x00010000u
#define CALLBACK_EVENT 0x00050000u
#define MIDI_HLE_STREAMS 4

typedef struct {
    int used;
    uint32_t handle;
    midi_host *host;
    uint32_t callback;
    uint32_t instance;
    uint32_t callback_type;
} midi_hle_stream;

static midi_hle_stream g_midi_streams[MIDI_HLE_STREAMS];
static uint32_t g_next_midi_handle = 0x4D490001u;

static midi_hle_stream *midi_stream_find(uint32_t handle) {
    for (int i = 0; i < MIDI_HLE_STREAMS; ++i) {
        if (g_midi_streams[i].used && g_midi_streams[i].handle == handle)
            return &g_midi_streams[i];
    }
    return NULL;
}

static void midi_event(void *user, unsigned msg, uint32_t header,
                       uint32_t offset, uint32_t flags, uint32_t bytes) {
    midi_hle_stream *s = (midi_hle_stream *)user;
    static unsigned trace_count;
    if (!s) return;
    mach_enter();
    if (!s->used) {
        mach_leave();
        return;
    }
    if (media_trace() && (msg != MOM_POSITIONCB || trace_count < 8u)) {
        fprintf(stderr,
                "[media] midi event msg=0x%X hdr=%08X offset=%u flags=%08X bytes=%u\n",
                (unsigned)msg, (unsigned)header, (unsigned)offset,
                (unsigned)flags, (unsigned)bytes);
    }
    ++trace_count;
    if (header) {
        if (msg == MOM_DONE) {
            uint32_t guest_flags = MEM32(header + 0x10u);
            guest_flags = (guest_flags & ~(MHDR_DONE | MHDR_INQUEUE)) |
                          (flags & (MHDR_DONE | MHDR_INQUEUE));
            MEM32(header + 0x10u) = guest_flags;
        }
        MEM32(header + 0x1Cu) = offset;
        MEM32(header + 0x08u) = bytes;
    }
    if (s->callback_type == CALLBACK_FUNCTION) {
        uint32_t args[5] = {s->handle, (uint32_t)msg, s->instance, header, 0};
        hle_call_guest(s->callback, 5, args);
    } else if (s->callback_type == CALLBACK_WINDOW) {
        hle_post_message(s->callback, (uint32_t)msg, s->handle, header);
    } else if (s->callback_type == CALLBACK_EVENT) {
        hle_set_event(s->callback);
    }
    mach_leave();
}

static void x_midiOutGetDevCapsA(void) {
    uint32_t device = A32(0), caps = A32(1), size = A32(2);
    midi_host_caps host_caps;
    unsigned result = midi_host_dev_caps(device, &host_caps);
    if (caps && size) {
        memset(hle_ptr(caps), 0, size);
        if (result == MMSYSERR_NOERROR) {
            uint32_t copy = size < sizeof host_caps ? size : (uint32_t)sizeof host_caps;
            memcpy(hle_ptr(caps), &host_caps, copy);
        }
    }
    if (media_trace())
        fprintf(stderr, "[media] midiOutGetDevCapsA(dev=%u, caps=%08X, size=%u) -> %u\n",
                (unsigned)device, (unsigned)caps, (unsigned)size, (unsigned)result);
    RET(result, 3);
}

static void x_midiOutSetVolume(void) {
    midi_hle_stream *s = midi_stream_find(A32(0));
    unsigned result = s ? midi_host_set_volume(s->host, A32(1)) : MMSYSERR_INVALHANDLE;
    if (media_trace())
        fprintf(stderr, "[media] midiOutSetVolume(dev=%08X, vol=%08X) -> %u\n",
                (unsigned)A32(0), (unsigned)A32(1), (unsigned)result);
    RET(result, 2);
}

static void x_midiOutReset(void) {
    midi_hle_stream *s = midi_stream_find(A32(0));
    unsigned result = s ? midi_host_reset(s->host) : MMSYSERR_INVALHANDLE;
    if (media_trace())
        fprintf(stderr, "[media] midiOutReset(dev=%08X) -> %u\n",
                (unsigned)A32(0), (unsigned)result);
    RET(result, 1);
}

static void x_midiOutPrepareHeader(void) {
    uint32_t handle = A32(0), header = A32(1), size = A32(2);
    midi_hle_stream *s = midi_stream_find(handle);
    unsigned result = MMSYSERR_INVALHANDLE;
    if (s && header && size >= 0x40u) {
        uint32_t data = MEM32(header);
        uint32_t length = MEM32(header + 4u);
        uint32_t flags = MEM32(header + 0x10u);
        uint32_t offset = MEM32(header + 0x1Cu);
        uint32_t bytes = MEM32(header + 8u);
        uint32_t out_flags = 0;
        if (data && length) {
            result = midi_host_prepare(s->host, header, hle_ptr(data), length,
                                       flags, offset, bytes, &out_flags);
            if (result == MMSYSERR_NOERROR) {
                uint32_t guest_flags = MEM32(header + 0x10u);
                guest_flags = (guest_flags & ~(MHDR_DONE | MHDR_PREPARED | MHDR_INQUEUE)) |
                              (out_flags & (MHDR_DONE | MHDR_PREPARED | MHDR_INQUEUE));
                MEM32(header + 0x10u) = guest_flags;
            }
        }
    }
    if (media_trace())
        fprintf(stderr,
                "[media] midiOutPrepareHeader(dev=%08X, hdr=%08X, size=%u) -> %u\n",
                (unsigned)handle, (unsigned)header, (unsigned)size, (unsigned)result);
    RET(result, 3);
}

static void x_midiOutUnprepareHeader(void) {
    uint32_t handle = A32(0), header = A32(1), size = A32(2);
    midi_hle_stream *s = midi_stream_find(handle);
    unsigned result = s ? midi_host_unprepare(s->host, header) : MMSYSERR_INVALHANDLE;
    if (result == MMSYSERR_NOERROR && header) {
        uint32_t guest_flags = MEM32(header + 0x10u);
        guest_flags &= ~(MHDR_DONE | MHDR_PREPARED | MHDR_INQUEUE);
        MEM32(header + 0x10u) = guest_flags;
    }
    if (media_trace())
        fprintf(stderr,
                "[media] midiOutUnprepareHeader(dev=%08X, hdr=%08X, size=%u) -> %u\n",
                (unsigned)handle, (unsigned)header, (unsigned)size, (unsigned)result);
    RET(result, 3);
}

static void x_midiStreamOpen(void) {
    uint32_t out = A32(0), device_ptr = A32(1), callback = A32(3);
    uint32_t instance = A32(4), flags = A32(5);
    midi_hle_stream *s = NULL;
    for (int i = 0; i < MIDI_HLE_STREAMS; ++i) {
        if (!g_midi_streams[i].used) {
            s = &g_midi_streams[i];
            break;
        }
    }
    unsigned result = MMSYSERR_ALLOCATED;
    if (s && out) {
        unsigned device = device_ptr ? MEM32(device_ptr) : 0;
        if (device >= midi_host_num_devs()) device = 0;
        memset(s, 0, sizeof *s);
        s->used = 1;
        s->handle = g_next_midi_handle++;
        s->callback = callback;
        s->instance = instance;
        s->callback_type = flags & 0x00070000u;
        unsigned error = MMSYSERR_NODRIVER;
        s->host = midi_host_open(device, midi_event, s, &error);
        if (s->host) {
            MEM32(out) = s->handle;
            if (device_ptr) MEM32(device_ptr) = device;
            result = MMSYSERR_NOERROR;
        } else {
            s->used = 0;
            MEM32(out) = 0;
            result = error;
        }
    }
    if (media_trace())
        fprintf(stderr,
                "[media] midiStreamOpen(out=%08X, devid=%08X, cMidi=%u, cb=%08X, inst=%08X, flags=%08X) -> %u\n",
                (unsigned)out, (unsigned)device_ptr, (unsigned)A32(2),
                (unsigned)callback, (unsigned)instance, (unsigned)flags,
                (unsigned)result);
    RET(result, 6);
}

static void x_midiStreamClose(void) {
    uint32_t handle = A32(0);
    midi_hle_stream *s = midi_stream_find(handle);
    unsigned result = s ? MMSYSERR_NOERROR : MMSYSERR_INVALHANDLE;
    if (s) {
        midi_host *host = s->host;
        s->used = 0;
        s->host = NULL;
        /* Closing a software stream joins its audio thread, and a native
         * WinMM close can deliver callbacks.  Release the guest machine while
         * waiting so those callbacks can finish. */
        hle_block_begin();
        midi_host_close(host);
        hle_block_end();
    }
    if (media_trace())
        fprintf(stderr, "[media] midiStreamClose(stream=%08X) -> %u\n",
                (unsigned)handle, (unsigned)result);
    RET(result, 1);
}

static void x_midiStreamOut(void) {
    uint32_t handle = A32(0), header = A32(1), size = A32(2);
    midi_hle_stream *s = midi_stream_find(handle);
    unsigned result = MMSYSERR_INVALHANDLE;
    if (s && header && size >= 0x40u) {
        uint32_t data = MEM32(header);
        uint32_t length = MEM32(header + 4u);
        uint32_t flags = MEM32(header + 0x10u);
        uint32_t offset = MEM32(header + 0x1Cu);
        uint32_t bytes = MEM32(header + 8u);
        if (data && length) {
            uint32_t out_flags = 0;
            result = midi_host_out(s->host, header, hle_ptr(data), length,
                                   flags, offset, bytes, &out_flags);
            if (result == MMSYSERR_NOERROR) {
                uint32_t guest_flags = MEM32(header + 0x10u);
                guest_flags = (guest_flags & ~(MHDR_DONE | MHDR_PREPARED | MHDR_INQUEUE)) |
                              (out_flags & (MHDR_DONE | MHDR_PREPARED | MHDR_INQUEUE));
                MEM32(header + 0x10u) = guest_flags;
            }
        } else {
            result = MMSYSERR_INVALPARAM;
        }
    }
    if (media_trace())
        fprintf(stderr,
                "[media] midiStreamOut(stream=%08X, hdr=%08X, size=%u, data=%08X len=%u bytes=%u flags=%08X off=%u) -> %u\n",
                (unsigned)handle, (unsigned)header, (unsigned)size,
                (unsigned)(header ? MEM32(header) : 0),
                (unsigned)(header ? MEM32(header + 4u) : 0),
                (unsigned)(header ? MEM32(header + 8u) : 0),
                (unsigned)(header ? MEM32(header + 0x10u) : 0),
                (unsigned)(header ? MEM32(header + 0x1Cu) : 0),
                (unsigned)result);
    RET(result, 3);
}

static void x_midiStreamPause(void) {
    midi_hle_stream *s = midi_stream_find(A32(0));
    unsigned result = s ? midi_host_pause(s->host) : MMSYSERR_INVALHANDLE;
    if (media_trace())
        fprintf(stderr, "[media] midiStreamPause(stream=%08X) -> %u\n",
                (unsigned)A32(0), (unsigned)result);
    RET(result, 1);
}

static void x_midiStreamRestart(void) {
    midi_hle_stream *s = midi_stream_find(A32(0));
    unsigned result = s ? midi_host_restart(s->host) : MMSYSERR_INVALHANDLE;
    if (media_trace())
        fprintf(stderr, "[media] midiStreamRestart(stream=%08X) -> %u\n",
                (unsigned)A32(0), (unsigned)result);
    RET(result, 1);
}

static void x_midiStreamStop(void) {
    midi_hle_stream *s = midi_stream_find(A32(0));
    unsigned result = s ? midi_host_stop(s->host) : MMSYSERR_INVALHANDLE;
    if (media_trace())
        fprintf(stderr, "[media] midiStreamStop(stream=%08X) -> %u\n",
                (unsigned)A32(0), (unsigned)result);
    RET(result, 1);
}

static void x_midiStreamProperty(void) {
    uint32_t handle = A32(0), property = A32(1);
    midi_hle_stream *s = midi_stream_find(handle);
    unsigned result = s ? midi_host_property(s->host, A32(2),
                                             property ? MEM32(property) : 0,
                                             property ? MEM32(property + 4u) : 0)
                        : MMSYSERR_INVALHANDLE;
    if (media_trace())
        fprintf(stderr,
                "[media] midiStreamProperty(stream=%08X, prop=%08X, flags=%08X, p1=%08X p2=%08X) -> %u\n",
                (unsigned)handle, (unsigned)property, (unsigned)A32(2),
                (unsigned)(property ? MEM32(property) : 0),
                (unsigned)(property ? MEM32(property + 4u) : 0),
                (unsigned)result);
    RET(result, 3);
}

/* MCI is registered here so its calls can be traced (the default winmm shim
 * would otherwise answer first). */
static void x_mciSendCommandA(void) {
    if (media_trace())
        fprintf(stderr, "[media] mciSendCommandA(dev=%08X, msg=0x%X, flags=0x%X, param=%08X)\n",
                (unsigned)A32(0), (unsigned)A32(1), (unsigned)A32(2), (unsigned)A32(3));
    RET(1u, 4);   /* MCIERR_INVALID_DEVICE_ID / failure, as the default stub */
}

/* Audio Compression Manager.
 *
 * The game's WAV assets are Microsoft ADPCM (format tag 2, 4-bit) and the
 * game asks ACM for 16-bit PCM. Decode them natively; sizes follow Windows
 * ACM's whole-block rounding (source mode rounds up, destination mode rounds
 * down). Unsupported formats fall back to the original pass-through stub.
 */
#define ACMERR_NOTPOSSIBLE 0x200u
#define ACM_MAX_STREAMS 512u
#define ACM_STREAMSIZEF_DESTINATION 1u

typedef struct {
    int active;
    uint32_t handle;
    int supported;
    msadpcm_format fmt;
} acm_stream;

static acm_stream g_acm_streams[ACM_MAX_STREAMS];
static uint32_t g_acm_next_handle = 0x4AC50001u;

static acm_stream *acm_find_stream(uint32_t handle) {
    if (!handle) return NULL;
    for (unsigned i = 0; i < ACM_MAX_STREAMS; ++i)
        if (g_acm_streams[i].active && g_acm_streams[i].handle == handle)
            return &g_acm_streams[i];
    return NULL;
}

static acm_stream *acm_alloc_stream(void) {
    for (unsigned i = 0; i < ACM_MAX_STREAMS; ++i)
        if (!g_acm_streams[i].active)
            return &g_acm_streams[i];
    acm_stream *oldest = &g_acm_streams[0];
    for (unsigned i = 1; i < ACM_MAX_STREAMS; ++i)
        if (g_acm_streams[i].handle < oldest->handle)
            oldest = &g_acm_streams[i];
    return oldest;
}

static void x_acmStreamOpen(void) {
    uint32_t phas = A32(0);
    uint32_t src = A32(2), dst = A32(3);
    acm_stream *stream = acm_alloc_stream();
    if (!stream) {
        RET(ACMERR_NOTPOSSIBLE, 8);
    }
    memset(stream, 0, sizeof *stream);
    stream->active = 1;
    stream->handle = g_acm_next_handle++;
    if (stream->handle == 0) stream->handle = g_acm_next_handle++;

    if (src && dst) {
        uint32_t src_tag = MEM16(src + 0);
        uint32_t src_ch = MEM16(src + 2);
        uint32_t src_rate = MEM32(src + 4);
        uint32_t src_block = MEM16(src + 12);
        uint32_t src_bits = MEM16(src + 14);
        uint32_t src_cb = MEM16(src + 16);
        uint32_t dst_tag = MEM16(dst + 0);
        uint32_t dst_ch = MEM16(dst + 2);
        uint32_t dst_rate = MEM32(dst + 4);
        uint32_t dst_bits = MEM16(dst + 14);
        fprintf(stderr, "[acm] open src tag=%u ch=%u rate=%u bits=%u -> dst tag=%u ch=%u rate=%u bits=%u\n",
                (unsigned)src_tag, (unsigned)src_ch, (unsigned)src_rate,
                (unsigned)src_bits, (unsigned)dst_tag, (unsigned)dst_ch,
                (unsigned)dst_rate, (unsigned)dst_bits);
        if (src_tag == 2u && src_bits == 4u &&
            (src_ch == 1u || src_ch == 2u) && dst_tag == 1u &&
            dst_bits == 16u && dst_ch == src_ch && dst_rate == src_rate &&
            src_block >= 7u * src_ch && src_cb >= 4u) {
            uint32_t spb = MEM16(src + 18);
            uint32_t ncoef = MEM16(src + 20);
            if (spb == 0u)
                spb = 2u + ((src_block - 7u * src_ch) * 2u) / src_ch;
            if (spb >= 2u && ncoef >= 1u && ncoef <= MSADPCM_MAX_COEF &&
                src_cb >= 4u + 4u * ncoef) {
                stream->fmt.channels = (unsigned)src_ch;
                stream->fmt.block_align = (unsigned)src_block;
                stream->fmt.samples_per_block = (unsigned)spb;
                stream->fmt.num_coef = (unsigned)ncoef;
                for (uint32_t i = 0; i < ncoef; ++i) {
                    stream->fmt.coef[i][0] =
                        (int16_t)MEM16(src + 22u + i * 4u);
                    stream->fmt.coef[i][1] =
                        (int16_t)MEM16(src + 24u + i * 4u);
                }
                stream->supported = 1;
            }
        }
    }
    if (phas) MEM32(phas) = stream->handle;
    RET(0u, 8);
}
static void x_acmStreamPrepareHeader(void) {
    uint32_t hdr = A32(1);
    if (hdr) MEM32(hdr + 4) |= 0x00020000u;   /* fdwStatus |= PREPARED */
    RET(0u, 3);
}
static void x_acmStreamConvert(void) {
    uint32_t has = A32(0);
    uint32_t hdr = A32(1);
    if (!hdr) {
        RET(0u, 3);
    }
    uint32_t src = MEM32(hdr + 12);
    uint32_t src_len = MEM32(hdr + 16);
    uint32_t dst = MEM32(hdr + 28);
    uint32_t dst_len = MEM32(hdr + 32);
    acm_stream *stream = acm_find_stream(has);
    int decoded = 0;

    if (stream && stream->supported && src && dst && src_len && dst_len) {
        size_t exact = msadpcm_pcm_size_exact(&stream->fmt, src_len);
        if (exact > 0) {
            uint8_t *src_host = (uint8_t *)hle_ptr(src);
            uint8_t *dst_host = (uint8_t *)hle_ptr(dst);
            uint8_t *pcm = (uint8_t *)malloc(exact);
            if (src_host && dst_host && pcm) {
                size_t src_used = 0;
                size_t made = msadpcm_decode(&stream->fmt, src_host, src_len,
                                             pcm, exact, &src_used);
                if (made > 0) {
                    uint32_t copy = (uint32_t)(made < dst_len ? made : dst_len);
                    memcpy(dst_host, pcm, copy);
                    if (dst_len > copy)
                        memset(dst_host + copy, 0, dst_len - copy);
                    MEM32(hdr + 20) = (uint32_t)(src_used ? src_used : src_len);
                    MEM32(hdr + 36) = copy;
                    MEM32(hdr + 4) |= 0x00010000u;
                    fprintf(stderr,
                            "[acm] convert hdr=%08X src=%u dst=%u -> src_used=%u dst_used=%u\n",
                            (unsigned)hdr, (unsigned)src_len, (unsigned)dst_len,
                            (unsigned)(src_used ? src_used : src_len),
                            (unsigned)copy);
                    decoded = 1;
                }
            }
            if (pcm) free(pcm);
        }
    }
    if (!decoded) {
        /* Unsupported format or failed allocation: preserve the original
         * pass-through behavior so initialization still completes. */
        MEM32(hdr + 20) = src_len;
        MEM32(hdr + 36) = dst_len;
        MEM32(hdr + 4) |= 0x00010000u;
        fprintf(stderr,
                "[acm] convert hdr=%08X src=%u dst=%u (fallback, dst_used=%u)\n",
                (unsigned)hdr, (unsigned)src_len, (unsigned)dst_len,
                (unsigned)dst_len);
    }
    RET(0u, 3);
}
static void x_acmStreamUnprepareHeader(void) {
    uint32_t hdr = A32(1);
    if (hdr) MEM32(hdr + 4) &= ~(0x00010000u | 0x00020000u);
    RET(0u, 3);
}
static void x_acmStreamSize(void) {
    uint32_t has = A32(0);
    uint32_t input = A32(1);
    uint32_t outptr = A32(2);
    uint32_t flags = A32(3) & 0xFu;
    acm_stream *stream = acm_find_stream(has);
    uint32_t result = input;
    if (stream && stream->supported) {
        if (flags & ACM_STREAMSIZEF_DESTINATION)
            result = (uint32_t)msadpcm_source_size(&stream->fmt, input);
        else
            result = (uint32_t)msadpcm_pcm_size_upper(&stream->fmt, input);
        fprintf(stderr, "[acm] size %s in=%u -> %u\n",
                (flags & ACM_STREAMSIZEF_DESTINATION) ? "dst->src" : "src->dst",
                (unsigned)input, (unsigned)result);
    }
    if (outptr) MEM32(outptr) = result;
    RET(0u, 4);
}
static void x_acmStreamClose(void) {
    uint32_t has = A32(0);
    acm_stream *stream = acm_find_stream(has);
    if (stream) stream->active = 0;
    RET(0u, 2);
}

const win32hle_shim win32hle_extra[] = {
    {"GetClipCursor", x_GetClipCursor},
    {"GetSystemDefaultLangID", x_GetSystemDefaultLangID},
    {"GetLogicalDrives", x_GetLogicalDrives},
    {"GetDriveTypeA", x_GetDriveTypeA},
    {"GetVolumeInformationA", x_GetVolumeInformationA},
    {"AVIFileInit", x_AVIFileInit},
    {"AVIFileExit", x_AVIFileExit},
    {"AVIFileOpenA", x_AVIFileOpenA},
    {"AVIFileRelease", x_AVIFileRelease},
    {"AVIFileInfoA", x_AVIFileInfoA},
    {"AVIFileGetStream", x_AVIFileGetStream},
    {"AVIStreamRelease", x_AVIStreamRelease},
    {"AVIStreamAddRef", x_AVIStreamAddRef},
    {"AVIStreamLength", x_AVIStreamLength},
    {"AVIStreamStart", x_AVIStreamStart},
    {"AVIStreamReadFormat", x_AVIStreamReadFormat},
    {"AVIStreamRead", x_AVIStreamRead},
    {"AVIStreamInfoA", x_AVIStreamInfoA},
    {"AVIStreamGetFrameOpen", x_AVIStreamGetFrameOpen},
    {"AVIStreamGetFrame", x_AVIStreamGetFrame},
    {"AVIStreamGetFrameClose", x_AVIStreamGetFrameClose},
    {"timeGetSystemTime", x_timeGetSystemTime},
    {"midiOutGetDevCapsA", x_midiOutGetDevCapsA},
    {"midiOutSetVolume", x_midiOutSetVolume},
    {"midiOutReset", x_midiOutReset},
    {"midiOutPrepareHeader", x_midiOutPrepareHeader},
    {"midiOutUnprepareHeader", x_midiOutUnprepareHeader},
    {"midiStreamOpen", x_midiStreamOpen},
    {"midiStreamClose", x_midiStreamClose},
    {"midiStreamOut", x_midiStreamOut},
    {"midiStreamPause", x_midiStreamPause},
    {"midiStreamRestart", x_midiStreamRestart},
    {"midiStreamStop", x_midiStreamStop},
    {"midiStreamProperty", x_midiStreamProperty},
    {"mciSendCommandA", x_mciSendCommandA},
    {"acmStreamOpen", x_acmStreamOpen},
    {"acmStreamPrepareHeader", x_acmStreamPrepareHeader},
    {"acmStreamConvert", x_acmStreamConvert},
    {"acmStreamUnprepareHeader", x_acmStreamUnprepareHeader},
    {"acmStreamSize", x_acmStreamSize},
    {"acmStreamClose", x_acmStreamClose},
    {NULL, NULL},
};
