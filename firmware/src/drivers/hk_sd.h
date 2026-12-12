#ifndef HK_SD_H
#define HK_SD_H

#include <stdint.h>


uint8_t sd_init_card(void);
uint8_t sd_read_blocks(uint32_t lba, uint8_t *dst, unsigned count);
#ifdef HK_SD_TRACE
void sd_trace_split(void);
void sd_trace_run(void);
#endif
uint8_t sd_read_block(uint32_t lba, uint8_t *dst);
uint8_t sd_write_block(uint32_t lba, const uint8_t *src);
uint8_t sd_write_block_fast(uint32_t lba, const uint8_t *src);

#endif
