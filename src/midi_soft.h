#ifndef MIDI_SOFT_H
#define MIDI_SOFT_H

#include <stdint.h>

#include "midi_host.h"

/* A dependency-free General MIDI approximation for the game's stream player.
 * It accepts MIDIEVENT buffers exactly as the WINMM MIDI stream API does and
 * delivers MOM_DONE / MOM_POSITIONCB through the supplied event callback. */

typedef struct midi_soft midi_soft;

midi_soft *midi_soft_open(midi_host_event_fn event, void *user);
void midi_soft_close(midi_soft *s);
void midi_soft_restart(midi_soft *s);
void midi_soft_pause(midi_soft *s);
void midi_soft_stop(midi_soft *s);
void midi_soft_reset(midi_soft *s);
void midi_soft_property(midi_soft *s, uint32_t flags, uint32_t value0,
                        uint32_t value1);
void midi_soft_set_volume(midi_soft *s, uint32_t volume);
int midi_soft_out(midi_soft *s, uint32_t guest_header, const void *data,
                  uint32_t length, uint32_t bytes_recorded);

#endif
