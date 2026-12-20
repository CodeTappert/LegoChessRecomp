/* Standalone checks for the Microsoft ADPCM decoder and ACM size rounding. */
#include <stdio.h>
#include <string.h>

#include "msadpcm.h"

static int check(int condition, const char *what) {
    if (!condition) {
        fprintf(stderr, "msadpcm_selftest: %s failed\n", what);
        return 1;
    }
    return 0;
}

static int test_sizes(void) {
    msadpcm_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.channels = 1;
    fmt.block_align = 11;
    fmt.samples_per_block = 10;
    fmt.num_coef = 1;
    fmt.coef[0][0] = 256;

    if (check(msadpcm_pcm_size_upper(&fmt, 0) == 0, "upper(0)")) return 1;
    if (check(msadpcm_pcm_size_exact(&fmt, 0) == 0, "exact(0)")) return 1;
    if (check(msadpcm_pcm_size_upper(&fmt, 11) == 20, "upper(11)")) return 1;
    if (check(msadpcm_pcm_size_exact(&fmt, 11) == 20, "exact(11)")) return 1;
    if (check(msadpcm_pcm_size_upper(&fmt, 20) == 40, "upper(20)")) return 1;
    if (check(msadpcm_pcm_size_exact(&fmt, 20) == 32, "exact(20)")) return 1;
    if (check(msadpcm_source_size(&fmt, 19) == 0, "source(19)")) return 1;
    if (check(msadpcm_source_size(&fmt, 20) == 11, "source(20)")) return 1;
    if (check(msadpcm_source_size(&fmt, 22) == 11, "source(22)")) return 1;
    if (check(msadpcm_source_size(&fmt, 40) == 22, "source(40)")) return 1;
    return 0;
}

static int test_mono(void) {
    msadpcm_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.channels = 1;
    fmt.block_align = 11;
    fmt.samples_per_block = 10;
    fmt.num_coef = 1;
    fmt.coef[0][0] = 256;

    const uint8_t full[11] = {
        0x00, 0x01, 0x00, 0x64, 0x00, 0xC8, 0x00,
        0x00, 0x00, 0x00, 0x00
    };
    const int16_t expected_full[10] = {
        200, 100, 100, 100, 100, 100, 100, 100, 100, 100
    };
    uint8_t pcm[64];
    size_t used = 0;
    if (check(msadpcm_decode(&fmt, full, sizeof full, pcm, sizeof pcm, &used) == 20,
              "mono decode size")) return 1;
    if (check(used == 11, "mono source used")) return 1;
    if (check(memcmp(pcm, expected_full, sizeof expected_full) == 0,
              "mono header/nibble output")) return 1;

    uint8_t partial[20];
    memcpy(partial, full, sizeof full);
    memset(partial + sizeof full, 0, sizeof partial - sizeof full);
    memcpy(partial + sizeof full, full, 7);
    if (check(msadpcm_decode(&fmt, partial, sizeof partial, pcm, sizeof pcm, &used) == 32,
              "mono partial decode size")) return 1;
    if (check(used == 20, "mono partial source used")) return 1;
    if (check(memcmp(pcm, expected_full, sizeof expected_full) == 0,
              "mono partial first block")) return 1;
    const int16_t expected_partial[6] = {200, 100, 100, 100, 100, 100};
    if (check(memcmp(pcm + 20, expected_partial, sizeof expected_partial) == 0,
              "mono partial block")) return 1;
    return 0;
}

static int test_stereo(void) {
    msadpcm_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.channels = 2;
    fmt.block_align = 18;
    fmt.samples_per_block = 6;
    fmt.num_coef = 1;
    fmt.coef[0][0] = 256;

    /* Headers are grouped by field: predictors, deltas, sample1, sample2. */
    const uint8_t block[18] = {
        0x00, 0x00,
        0x01, 0x00, 0x01, 0x00,
        0x64, 0x00, 0xC8, 0x00,
        0x2C, 0x01, 0x90, 0x01,
        0x00, 0x00, 0x00, 0x00
    };
    const int16_t expected[12] = {
        300, 400, 100, 200, 100, 200,
        100, 200, 100, 200, 100, 200
    };
    uint8_t pcm[64];
    size_t used = 0;
    if (check(msadpcm_decode(&fmt, block, sizeof block, pcm, sizeof pcm, &used) == 24,
              "stereo decode size")) return 1;
    if (check(used == 18, "stereo source used")) return 1;
    if (check(memcmp(pcm, expected, sizeof expected) == 0,
              "stereo header/interleave output")) return 1;
    return 0;
}

int main(void) {
    if (test_sizes() || test_mono() || test_stereo()) return 1;
    puts("msadpcm self-test: ok");
    return 0;
}
