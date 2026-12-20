#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include "midi_soft.h"
#include "recomp_types.h"

/* pcrecomp_hle's host spine references the program dispatch table; this test
 * has no lifted program. */
const recomp_dispatch_entry_t recomp_dispatch_table[1];
const uint32_t recomp_dispatch_count = 0;

typedef struct {
    uint32_t delta;
    uint32_t stream;
    uint32_t event;
} test_event;

static volatile int g_position;
static volatile int g_done;

static void on_event(void *user, unsigned msg, uint32_t header, uint32_t offset,
                     uint32_t flags, uint32_t bytes) {
    (void)user;
    (void)header;
    (void)offset;
    (void)flags;
    (void)bytes;
    if (msg == 0x3CAu) __atomic_add_fetch(&g_position, 1, __ATOMIC_RELAXED);
    if (msg == 0x3C9u) __atomic_add_fetch(&g_done, 1, __ATOMIC_RELAXED);
}

int main(void) {
    static test_event events[] = {
        {0, 0, 0x010F4240u}, /* MEVT_TEMPO: 1,000,000 us per quarter */
        {0, 0, 0x406E07B0u}, /* control 7 with MEVT_F_CALLBACK */
        {0, 0, 0x00643C90u}, /* note on C4, velocity 100 */
        {96, 0, 0x00003C80u}, /* note off C4, 96 ticks later */
    };
    midi_soft *s = midi_soft_open(on_event, NULL);
    if (!s) {
        fprintf(stderr, "midi_selftest: cannot open software synth\n");
        return 1;
    }
    midi_soft_property(s, 0x80000001u, 8, 192);
    int result = midi_soft_out(s, 0x1234u, events, (uint32_t)sizeof events,
                               (uint32_t)sizeof events);
    if (result != 0) {
        fprintf(stderr, "midi_selftest: submit failed (%d)\n", result);
        midi_soft_close(s);
        return 1;
    }
    midi_soft_restart(s);
    for (int i = 0; i < 300 && __atomic_load_n(&g_done, __ATOMIC_RELAXED) == 0; ++i)
        usleep(10000);
    int position = __atomic_load_n(&g_position, __ATOMIC_RELAXED);
    int done = __atomic_load_n(&g_done, __ATOMIC_RELAXED);
    midi_soft_pause(s);
    midi_soft_reset(s);
    midi_soft_close(s);
    if (position < 1 || done < 1) {
        fprintf(stderr, "midi_selftest: callbacks missing (position=%d done=%d)\n",
                position, done);
        return 1;
    }
    printf("midi_selftest: ok (position=%d done=%d)\n", position, done);
    return 0;
}
