#ifndef LEGOCHESS_AVI_HOST_H
#define LEGOCHESS_AVI_HOST_H

#include <stdint.h>

/* AVI/AVIFile HLE entry points.  Guest handles and pointers are 32-bit
 * addresses in the recomp guest arena. */
void avi_hle_init(void);
void avi_hle_exit(void);
void avi_host_set_media_skip(int enabled);
uint32_t avi_hle_file_open(uint32_t ppfile, uint32_t path, uint32_t mode,
                          uint32_t handler);
uint32_t avi_hle_file_release(uint32_t file);
uint32_t avi_hle_file_info(uint32_t file, uint32_t info, uint32_t size);
uint32_t avi_hle_file_get_stream(uint32_t file, uint32_t ppstream,
                                 uint32_t fcc_type, uint32_t lparam);
uint32_t avi_hle_stream_release(uint32_t stream);
uint32_t avi_hle_stream_addref(uint32_t stream);
uint32_t avi_hle_stream_length(uint32_t stream);
uint32_t avi_hle_stream_start(uint32_t stream);
uint32_t avi_hle_stream_read_format(uint32_t stream, int32_t position,
                                    uint32_t format, uint32_t cb_format);
uint32_t avi_hle_stream_read(uint32_t stream, int32_t start, int32_t length,
                             uint32_t buffer, uint32_t cb_buffer,
                             uint32_t out_bytes, uint32_t out_samples);
uint32_t avi_hle_stream_info(uint32_t stream, uint32_t info, uint32_t size);
uint32_t avi_hle_stream_get_frame_open(uint32_t stream, uint32_t wanted);
uint32_t avi_hle_stream_get_frame(uint32_t getter, int32_t position);
uint32_t avi_hle_stream_get_frame_close(uint32_t getter);

#endif
