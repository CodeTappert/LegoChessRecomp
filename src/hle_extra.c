/* Additional Win32 shims needed by LEGO Chess beyond pcrecomp's registry. */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "win32hle.h"

/* The 2.06B international executable selects its language from the primary
 * Windows language.  Default to English; the host can override this from the
 * command line for localized game-data directories. */
static uint16_t g_system_langid = 0x0409u;

void hle_extra_set_system_language(uint16_t langid) {
    g_system_langid = langid;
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

/* AVI movie playback: defer real video support. Initialization succeeds, but
 * every attempt to open a movie or stream fails, which the engine treats as
 * "no intro". */
#define AVIERR_FILECANTOPEN 0x80044000u

static void x_AVIFileInit(void) { RET(0, 0); }
static void x_AVIFileExit(void) { RET(0, 0); }
static void x_AVIFileOpenA(void) {
    if (A32(0)) MEM32(A32(0)) = 0;
    RET(AVIERR_FILECANTOPEN, 4);
}
static void x_AVIFileRelease(void) { RET(0, 1); }
static void x_AVIFileInfoA(void) { RET(AVIERR_FILECANTOPEN, 3); }
static void x_AVIFileGetStream(void) {
    if (A32(1)) MEM32(A32(1)) = 0;
    RET(AVIERR_FILECANTOPEN, 4);
}
static void x_AVIStreamRelease(void) { RET(0, 1); }
static void x_AVIStreamAddRef(void) { RET(0, 1); }
static void x_AVIStreamLength(void) { RET(0, 1); }
static void x_AVIStreamStart(void) { RET(0, 1); }
static void x_AVIStreamReadFormat(void) { RET(AVIERR_FILECANTOPEN, 4); }
static void x_AVIStreamRead(void) { RET(AVIERR_FILECANTOPEN, 7); }
static void x_AVIStreamInfoA(void) { RET(AVIERR_FILECANTOPEN, 3); }
static void x_AVIStreamGetFrameOpen(void) { RET(0, 2); }
static void x_AVIStreamGetFrame(void) { RET(0, 2); }
static void x_AVIStreamGetFrameClose(void) { RET(0, 1); }

/* MMRESULT timeGetSystemTime(MMTIME *pmmt, UINT cbmmt) */
static void x_timeGetSystemTime(void) {
    uint32_t p = A32(0);
    if (p) {
        MEM32(p) = 1u;                    /* TIME_MS */
        MEM32(p + 4) = hle_ticks_ms();
    }
    RET(0u, 2);
}

/* MIDI playback. No stream device for now: the game treats this as a no-driver
 * system and runs without music. */
#define MMSYSERR_NODRIVER 6u

static void x_midiOutGetDevCapsA(void) {
    if (A32(1) && A32(2)) memset(hle_ptr(A32(1)), 0, A32(2));
    RET(MMSYSERR_NODRIVER, 3);
}
static void x_midiOutSetVolume(void) { RET(MMSYSERR_NODRIVER, 2); }
static void x_midiOutReset(void) { RET(MMSYSERR_NODRIVER, 1); }
static void x_midiOutPrepareHeader(void) { RET(MMSYSERR_NODRIVER, 3); }
static void x_midiOutUnprepareHeader(void) { RET(MMSYSERR_NODRIVER, 3); }
static void x_midiStreamOpen(void) {
    if (A32(0)) MEM32(A32(0)) = 0;
    RET(MMSYSERR_NODRIVER, 6);
}
static void x_midiStreamClose(void) { RET(MMSYSERR_NODRIVER, 1); }
static void x_midiStreamOut(void) { RET(MMSYSERR_NODRIVER, 3); }
static void x_midiStreamPause(void) { RET(MMSYSERR_NODRIVER, 1); }
static void x_midiStreamRestart(void) { RET(MMSYSERR_NODRIVER, 1); }
static void x_midiStreamStop(void) { RET(MMSYSERR_NODRIVER, 1); }
static void x_midiStreamProperty(void) { RET(MMSYSERR_NODRIVER, 3); }

/* Audio Compression Manager: bring-up stub only.
 *
 * The game feeds mono, 4-bit ADPCM buffers (tag 2, 22050/11025 Hz) into ACM
 * and expects 16-bit PCM.  These shims report success and full buffer
 * consumption so initialization can continue, but they do not decode audio.
 * Sound effects are therefore not really implemented yet; this must be
 * replaced with a real 4-bit ADPCM decoder (or a functioning ACM equivalent).
 */
#define ACMERR_NOTPOSSIBLE 0x200u

static void x_acmStreamOpen(void) {
    uint32_t src = A32(2), dst = A32(3);
    if (A32(0)) MEM32(A32(0)) = 0x4AC50001u;
    if (src && dst)
        fprintf(stderr, "[acm] open src tag=%u ch=%u rate=%u bits=%u -> dst tag=%u ch=%u rate=%u bits=%u\n",
                MEM16(src), MEM16(src + 2), MEM32(src + 4), MEM16(src + 14),
                MEM16(dst), MEM16(dst + 2), MEM32(dst + 4), MEM16(dst + 14));
    RET(0u, 8);
}
static void x_acmStreamPrepareHeader(void) {
    uint32_t hdr = A32(1);
    if (hdr) MEM32(hdr + 4) |= 0x00020000u;   /* fdwStatus |= PREPARED */
    RET(0u, 3);
}
static void x_acmStreamConvert(void) {
    uint32_t hdr = A32(1);
    if (hdr) {
        fprintf(stderr, "[acm] convert hdr=%08X src=%08X len=%u dst=%08X len=%u\n",
                hdr, MEM32(hdr + 12), MEM32(hdr + 16), MEM32(hdr + 28), MEM32(hdr + 32));
        MEM32(hdr + 20) = MEM32(hdr + 16);     /* cbSrcLengthUsed */
        MEM32(hdr + 36) = MEM32(hdr + 32);     /* cbDstLengthUsed */
        MEM32(hdr + 4) |= 0x00010000u;         /* fdwStatus |= DONE */
    }
    RET(0u, 3);
}
static void x_acmStreamUnprepareHeader(void) {
    uint32_t hdr = A32(1);
    if (hdr) MEM32(hdr + 4) &= ~(0x00010000u | 0x00020000u);
    RET(0u, 3);
}
static void x_acmStreamSize(void) {
    if (A32(2)) MEM32(A32(2)) = A32(1);
    RET(0u, 4);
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
    {"acmStreamOpen", x_acmStreamOpen},
    {"acmStreamPrepareHeader", x_acmStreamPrepareHeader},
    {"acmStreamConvert", x_acmStreamConvert},
    {"acmStreamUnprepareHeader", x_acmStreamUnprepareHeader},
    {"acmStreamSize", x_acmStreamSize},
    {NULL, NULL},
};
