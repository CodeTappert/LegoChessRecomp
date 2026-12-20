#ifndef LEGOCHESS_MSADPCM_H
#define LEGOCHESS_MSADPCM_H

#include <stddef.h>
#include <stdint.h>

#define MSADPCM_MAX_COEF 32

/* Decoder parameters taken from a Microsoft ADPCM (format tag 2) WAVEFORMATEX
 * and its ADPCMWAVEFORMAT extension. The output is always 16-bit PCM with the
 * same channel count. */
typedef struct {
    unsigned channels;
    unsigned block_align;
    unsigned samples_per_block;
    unsigned num_coef;
    int16_t coef[MSADPCM_MAX_COEF][2];
} msadpcm_format;

/* acmStreamSize in source mode: the upper-bound PCM bytes for a source length,
 * rounded up to whole blocks, matching Windows ACM. */
size_t msadpcm_pcm_size_upper(const msadpcm_format *fmt, size_t src_bytes);

/* Exact PCM bytes decoded from a source length, including a partial last
 * block. This is the value Windows ACM reports as cbDstLengthUsed. */
size_t msadpcm_pcm_size_exact(const msadpcm_format *fmt, size_t src_bytes);

/* acmStreamSize in destination mode: whole source blocks needed for a
 * destination size, matching Windows ACM. */
size_t msadpcm_source_size(const msadpcm_format *fmt, size_t dst_bytes);

/* Decode a whole source buffer into 16-bit PCM. dst_bytes must be at least
 * msadpcm_pcm_size_exact(); src_used receives the source bytes processed. */
size_t msadpcm_decode(const msadpcm_format *fmt, const uint8_t *src,
                      size_t src_bytes, uint8_t *dst, size_t dst_bytes,
                      size_t *src_used);

#endif
