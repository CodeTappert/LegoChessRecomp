#ifndef MIDI_HOST_H
#define MIDI_HOST_H

#include <stdint.h>

/* Host-side MIDI output used by the game's WINMM midiStream shims.  The
 * interface is deliberately small and type-free so the platform backends can
 * use their own headers (WinMM on Windows; a software synth or ALSA later on
 * POSIX). */

typedef struct midi_host midi_host;

/* msg is a MOM_* value; guest_header is the 32-bit guest MIDIHDR address,
 * and offset/flags/bytes_recorded are the fields the game's position callback
 * reads from that header. */
typedef void (*midi_host_event_fn)(void *user, unsigned msg,
                                   uint32_t guest_header, uint32_t offset,
                                   uint32_t flags, uint32_t bytes_recorded);

/* Matches the 52-byte MIDIOUTCAPSA layout the game passes to
 * midiOutGetDevCapsA. */
typedef struct {
    uint16_t wMid;
    uint16_t wPid;
    uint32_t vDriverVersion;
    char szPname[32];
    uint16_t wTechnology;
    uint16_t wVoices;
    uint16_t wNotes;
    uint16_t wChannelMask;
    uint32_t dwSupport;
} midi_host_caps;

/* Launcher/CLI preference; -1 leaves the environment/default in charge. */
void midi_host_set_native_enabled(int enabled);
/* Host master volume for the native backend; the software synth is scaled by
 * the DirectSound mixer master. 0..1. */
void midi_host_set_master(float gain);

midi_host *midi_host_open(unsigned device_id, midi_host_event_fn event,
                          void *user, unsigned *error);
void midi_host_close(midi_host *m);
unsigned midi_host_num_devs(void);
unsigned midi_host_dev_caps(unsigned device_id, midi_host_caps *caps);
unsigned midi_host_prepare(midi_host *m, uint32_t guest_header,
                           const void *data, uint32_t length, uint32_t flags,
                           uint32_t offset, uint32_t bytes_recorded,
                           uint32_t *out_flags);
unsigned midi_host_out(midi_host *m, uint32_t guest_header, const void *data,
                       uint32_t length, uint32_t flags, uint32_t offset,
                       uint32_t bytes_recorded, uint32_t *out_flags);
unsigned midi_host_unprepare(midi_host *m, uint32_t guest_header);
unsigned midi_host_reset(midi_host *m);
unsigned midi_host_pause(midi_host *m);
unsigned midi_host_restart(midi_host *m);
unsigned midi_host_stop(midi_host *m);
unsigned midi_host_set_volume(midi_host *m, uint32_t volume);
unsigned midi_host_property(midi_host *m, uint32_t flags,
                            uint32_t value0, uint32_t value1);

#endif
