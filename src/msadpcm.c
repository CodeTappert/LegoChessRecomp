/* Microsoft ADPCM (WAVE_FORMAT_ADPCM, tag 2) decoder.
 *
 * Blocks start with 7 bytes of header per channel (grouped by field across
 * channels), followed by packed 4-bit nibbles. The first two samples of each
 * channel come from the header; the nibbles are decoded with the predictor
 * coefficients carried in the WAVEFORMATEX extension. This matches the Windows
 * ACM output used by the original game. */
#include "msadpcm.h"

static const int16_t adaptation_table[16] = {
    230, 230, 230, 230, 307, 409, 512, 614,
    768, 614, 512, 409, 307, 230, 230, 230
};

static uint16_t get_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int16_t get_s16(const uint8_t *p) {
    return (int16_t)get_u16(p);
}

static void put_s16(uint8_t *p, int value) {
    p[0] = (uint8_t)(value & 0xFF);
    p[1] = (uint8_t)((value >> 8) & 0xFF);
}

static int format_valid(const msadpcm_format *fmt) {
    if (!fmt) return 0;
    if (fmt->channels != 1 && fmt->channels != 2) return 0;
    if (fmt->block_align < 7u * fmt->channels) return 0;
    if (fmt->samples_per_block < 2) return 0;
    if (fmt->num_coef == 0 || fmt->num_coef > MSADPCM_MAX_COEF) return 0;
    return 1;
}

/* Number of samples per channel this source block yields. A partial final
 * block only yields the samples its remaining bytes contain. */
static size_t block_frames(const msadpcm_format *fmt, size_t block_src) {
    size_t header = 7u * fmt->channels;
    if (block_src < header) return 0;
    size_t frames = 2u + ((block_src - header) * 2u) / fmt->channels;
    if (frames > fmt->samples_per_block) frames = fmt->samples_per_block;
    return frames;
}

size_t msadpcm_pcm_size_upper(const msadpcm_format *fmt, size_t src_bytes) {
    if (!format_valid(fmt) || src_bytes == 0) return 0;
    size_t blocks = (src_bytes + fmt->block_align - 1) / fmt->block_align;
    return blocks * fmt->samples_per_block * fmt->channels * 2u;
}

size_t msadpcm_pcm_size_exact(const msadpcm_format *fmt, size_t src_bytes) {
    if (!format_valid(fmt) || src_bytes == 0) return 0;
    size_t full = src_bytes / fmt->block_align;
    size_t rem = src_bytes % fmt->block_align;
    size_t frames = full * fmt->samples_per_block;
    if (rem) frames += block_frames(fmt, rem);
    return frames * fmt->channels * 2u;
}

size_t msadpcm_source_size(const msadpcm_format *fmt, size_t dst_bytes) {
    if (!format_valid(fmt)) return 0;
    size_t frames = dst_bytes / (fmt->channels * 2u);
    size_t blocks = frames / fmt->samples_per_block;
    return blocks * fmt->block_align;
}

size_t msadpcm_decode(const msadpcm_format *fmt, const uint8_t *src,
                      size_t src_bytes, uint8_t *dst, size_t dst_bytes,
                      size_t *src_used) {
    if (src_used) *src_used = 0;
    if (!format_valid(fmt) || !src || !dst || src_bytes == 0) return 0;
    size_t exact = msadpcm_pcm_size_exact(fmt, src_bytes);
    if (exact == 0 || dst_bytes < exact) return 0;

    size_t frame_bytes = fmt->channels * 2u;
    size_t out_frames = 0;
    size_t src_pos = 0;
    while (src_pos < src_bytes) {
        size_t remaining = src_bytes - src_pos;
        size_t block_src = remaining < fmt->block_align ? remaining : fmt->block_align;
        size_t frames = block_frames(fmt, block_src);
        if (frames < 2) break;

        const uint8_t *block = src + src_pos;
        int32_t sample1[2] = {0, 0};
        int32_t sample2[2] = {0, 0};
        int32_t delta[2] = {0, 0};
        unsigned coef_index[2] = {0, 0};
        /* The 7-byte-per-channel header is grouped by field across channels:
         * predictors, deltas, sample1 pairs, then sample2 pairs. */
        for (unsigned ch = 0; ch < fmt->channels; ++ch) {
            unsigned predictor = block[ch];
            if (predictor >= fmt->num_coef) predictor = 0;
            coef_index[ch] = predictor;
            delta[ch] = get_s16(block + fmt->channels + 2u * ch);
            sample1[ch] = get_s16(block + 3u * fmt->channels + 2u * ch);
            sample2[ch] = get_s16(block + 5u * fmt->channels + 2u * ch);
        }

        for (unsigned ch = 0; ch < fmt->channels; ++ch)
            put_s16(dst + (out_frames + 0u) * frame_bytes + ch * 2u,
                    (int)sample2[ch]);
        for (unsigned ch = 0; ch < fmt->channels; ++ch)
            put_s16(dst + (out_frames + 1u) * frame_bytes + ch * 2u,
                    (int)sample1[ch]);
        out_frames += 2u;

        const uint8_t *data = block + 7u * fmt->channels;
        for (size_t frame = 2; frame < frames; ++frame) {
            uint8_t *out = dst + (out_frames + (frame - 2u)) * frame_bytes;
            for (unsigned ch = 0; ch < fmt->channels; ++ch) {
                size_t nib_idx = (frame - 2u) * fmt->channels + ch;
                uint8_t byte = data[nib_idx >> 1];
                uint8_t nibble = (nib_idx & 1u) ? (uint8_t)(byte & 0x0Fu)
                                                : (uint8_t)(byte >> 4);
                int32_t pred = (sample1[ch] * (int32_t)fmt->coef[coef_index[ch]][0] +
                                sample2[ch] * (int32_t)fmt->coef[coef_index[ch]][1]) >> 8;
                int32_t signed_nibble = (nibble & 8u) ? (int32_t)nibble - 16
                                                     : (int32_t)nibble;
                int32_t sample = pred + signed_nibble * delta[ch];
                if (sample > 32767) sample = 32767;
                else if (sample < -32768) sample = -32768;
                sample2[ch] = sample1[ch];
                sample1[ch] = sample;
                int32_t next_delta = (adaptation_table[nibble] * delta[ch]) >> 8;
                if (next_delta < 16) next_delta = 16;
                delta[ch] = next_delta;
                put_s16(out + ch * 2u, (int)sample);
            }
        }
        out_frames += frames - 2u;
        src_pos += block_src;
        if (block_src < fmt->block_align) break;
    }

    if (src_used) *src_used = src_pos;
    return out_frames * frame_bytes;
}
