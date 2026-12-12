/*
 * SPDX-FileCopyrightText: 2026 aztechell
 * SPDX-License-Identifier: MIT
 */

#include "internal/fat32_state_private.h"

#include <stddef.h>

#include <stdio.h>
#include <string.h>

#include "../config/sd_config.h"
#include "fat32_volume.h"

#include "../drivers/sd_spi.h"
#include "../hal/hal_time.h"

static void sd_deselect(void)
{
    sd_spi_cs_high();
    sd_spi_xfer(0xFF);
}

static uint8_t sd_wait_ready(uint32_t timeout)
{
    while(timeout--)
    {
        if(sd_spi_xfer(0xFF) == 0xFF)
            return 1;
    }
    return 0;
}

static uint8_t sd_command(uint8_t cmd, uint32_t arg, uint8_t crc, uint8_t *extra, uint8_t extra_len, uint8_t release)
{
    uint8_t r1 = 0xFF;

    sd_spi_cs_low();
    sd_spi_xfer(0xFF);
    if(cmd != 0 && !sd_wait_ready(SD_READY_TIMEOUT))
    {
        if(release)
            sd_deselect();
        return 0xFF;
    }
    sd_spi_xfer((uint8_t)(0x40U | cmd));
    sd_spi_xfer((uint8_t)(arg >> 24));
    sd_spi_xfer((uint8_t)(arg >> 16));
    sd_spi_xfer((uint8_t)(arg >> 8));
    sd_spi_xfer((uint8_t)arg);
    sd_spi_xfer(crc);

    for(uint16_t i = 0; i < SD_CMD_TIMEOUT; i++)
    {
        r1 = sd_spi_xfer(0xFF);
        if((r1 & 0x80U) == 0)
            break;
    }

    if(extra && extra_len)
    {
        for(uint8_t i = 0; i < extra_len; i++)
            extra[i] = sd_spi_xfer(0xFF);
    }

    if(release)
        sd_deselect();
    return r1;
}

// One direct-mapped cache per mounted card. Reconfigure only while idle.
#ifdef HK_SD_TRACE
#define CACHE_SLOTS 64U
#define TRACE_MAX 24576U
static uint32_t trace_lba[TRACE_MAX];
static uint8_t trace_len[TRACE_MAX];
static unsigned requests, split, hits, multi_reads, failures;
static uint8_t recording = 1;
static unsigned slots = 1, mhz = 4, fifo, multi;
#define COUNT(x) (++(x))
#else
#define CACHE_SLOTS 64U
static unsigned slots = CACHE_SLOTS, mhz = 12, fifo = 1, multi = 1;
#define COUNT(x) ((void)0)
#endif

static uint8_t blocks[CACHE_SLOTS][SD_BLOCK_SIZE];
static uint32_t tags[CACHE_SLOTS];
static uint8_t valid[CACHE_SLOTS];

static void invalidate(void)
{
    memset(valid, 0, sizeof(valid));
}

// SD data CRC16 (CCITT, initial value zero), including in SPI mode.
static uint16_t data_crc(const uint8_t *p)
{
    uint16_t crc = 0;
    for(unsigned i = 0; i < SD_BLOCK_SIZE; ++i)
    {
        uint32_t t = (crc >> 8) ^ *p++;
        t ^= t >> 4;
        crc = (uint16_t)((crc << 8) ^ (t << 12) ^ (t << 5) ^ t);
    }
    return crc;
}

static unsigned slow_blocks;
static const char *read_error;

static uint8_t receive_block(uint8_t *dst)
{
    // Token latency is a property of the card, independent of SPI speed.
    uint64_t start = hal_time_us();
    read_error = "timeout";
    for(unsigned i = 0; ; ++i)
    {
        uint8_t token = sd_spi_xfer(0xff);
        if(token == 0xff)
        {
            if((i & 31U) == 31U && hal_time_us() - start >= SD_READ_TIMEOUT_US)
                return 0;
            continue;
        }
        if(token != 0xfe)
        {
            read_error = "token";
            return 0;
        }
        if(i >= 1200U)
            ++slow_blocks;
        read_error = "FIFO";
        if(fifo)
        {
            if(!sd_spi_read512(dst))
            {
                sd_spi_config(SD_RUN_CLK_HZ);
                return 0;
            }
        }
        else
        {
            for(unsigned j = 0; j < SD_BLOCK_SIZE; ++j)
                dst[j] = sd_spi_xfer(0xff);
        }
        uint16_t expected = (uint16_t)sd_spi_xfer(0xff) << 8;
        expected |= sd_spi_xfer(0xff);
        read_error = "CRC";
        return expected == data_crc(dst);
    }
    return 0;
}

// CMD12 interrupts a live CMD18 stream. Keep CS low, skip the stuff
// byte and wait for both R1 and the end of the card's busy period.
static uint8_t stop_read(void)
{
    sd_spi_xfer(0x4c);
    for(unsigned i = 0; i < 4; ++i)
        sd_spi_xfer(0);
    sd_spi_xfer(0x01);
    sd_spi_xfer(0xff);
    for(unsigned i = 0; i < SD_CMD_TIMEOUT; ++i)
    {
        uint8_t r = sd_spi_xfer(0xff);
        if(!(r & 0x80U))
            return r == 0 && sd_wait_ready(SD_READY_TIMEOUT);
    }
    return 0;
}

static uint8_t transfer(uint32_t lba, uint8_t *dst, unsigned n)
{
    uint32_t arg = fat32_card_is_sdhc() ? lba : lba * SD_BLOCK_SIZE;
    read_error = "command";
    uint8_t ok = sd_command(n > 1 ? 18 : 17, arg, 1, NULL, 0, 0) == 0;
    if(ok)
    {
        for(unsigned i = 0; i < n && ok; ++i)
            ok = receive_block(dst + i * SD_BLOCK_SIZE);
        if(n > 1)
        {
            COUNT(multi_reads);
            if(!stop_read())
            {
                if(ok)
                    read_error = "CMD12";
                ok = 0;
            }
        }
    }
    sd_deselect();
    if(slow_blocks)
    {
        static uint8_t reported;
        if(!reported)
            printf("[SD] delayed data token at %u MHz, LBA=%u\r\n", mhz, lba);
        reported = 1;
    }
    return ok;
}

static void conservative_mode(void)
{
    sd_spi_config(SD_RUN_CLK_HZ);
    mhz = 4;
    fifo = multi = 0;
    invalidate();
}

static uint8_t read_run(uint32_t lba, uint8_t *dst, unsigned count)
{
    while(count)
    {
        unsigned slot = lba % slots;
        // Some byte-addressed cards fail CMD12 after a multi-block read.
        // Keep FIFO and caching, but use individual CMD17s on SDSC.
        unsigned n = (multi && fat32_card_is_sdhc()) ? count : 1U;
        if(valid[slot] && tags[slot] == lba)
        {
            COUNT(hits);
            memcpy(dst, blocks[slot], SD_BLOCK_SIZE);
            n = 1;
        }
        else
        {
            if(!transfer(lba, dst, n))
            {
                COUNT(failures);
                if(fifo || multi || mhz != 4)
                    printf("[SD] %s LBA=%u, switching to 4 MHz CMD17\r\n", read_error, lba);
                conservative_mode();
                n = 1;
                if(!transfer(lba, dst, 1))
                {
                    printf("[SD] read failed %s LBA=%u\r\n", read_error, lba);
                    return 0;
                }
            }
            for(unsigned i = 0; i < n; ++i)
            {
                unsigned index = (lba+i) % slots;
                memcpy(blocks[index], dst + i * SD_BLOCK_SIZE, SD_BLOCK_SIZE);
                tags[index] = lba+i;
                valid[index] = 1;
            }
        }
        dst += n * SD_BLOCK_SIZE;
        lba += n;
        count -= n;
    }
    return 1;
}

uint8_t sd_read_blocks(uint32_t lba, uint8_t *dst, unsigned count)
{
    if(!dst || !count || count > 8 || lba > UINT32_MAX - (count - 1))
        return 0;
#ifdef HK_SD_TRACE
    if(recording && requests < TRACE_MAX)
    {
        trace_lba[requests] = lba;
        trace_len[requests++] = count;
    }
#endif
    return read_run(lba, dst, count);
}

uint8_t sd_read_block(uint32_t lba, uint8_t *dst)
{
    return sd_read_blocks(lba, dst, 1);
}

#ifdef HK_SD_TRACE
void sd_trace_split(void) { split = requests; }

void sd_trace_run(void)
{
    static uint8_t scratch[8 * SD_BLOCK_SIZE];
    static const unsigned modes[][4] = {
        {4,0,0,1}, {4,1,0,1}, {8,1,0,1}, {12,1,0,1},
        {12,1,1,1}, {12,1,1,32}, {12,1,1,64}, {12,1,0,32}
    };
    uint32_t reference = 0;
    recording = 0;
    printf("[TRACE] scan=%u total=%u limit=%u\r\n", split, requests, TRACE_MAX);
    if(requests >= TRACE_MAX || !split || split >= requests)
        return;
    unsigned nmodes = sizeof(modes)/sizeof(modes[0]);
    for(unsigned pass = 0; pass < 2; ++pass)
    for(unsigned k = 0; k < nmodes; ++k)
    {
        unsigned m = pass ? nmodes-1-k : k;
        mhz = modes[m][0];
        fifo = modes[m][1];
        multi = modes[m][2];
        slots = modes[m][3];
        invalidate();
        sd_spi_config(mhz * 1000000U);
        hits = multi_reads = failures = 0;
        uint32_t hash = 2166136261U;
        uint64_t start = hal_time_us(), mid = start;
        unsigned i;
        for(i = 0; i < requests; ++i)
        {
            if(i == split)
                mid = hal_time_us();
            if(!read_run(trace_lba[i], scratch, trace_len[i]))
                break;
            for(unsigned j = 0; j < trace_len[i] * SD_BLOCK_SIZE; ++j)
                hash = (hash ^ scratch[j]) * 16777619U;
        }
        uint64_t end = hal_time_us();
        if(!pass && !k)
            reference = hash;
        printf("[MODE] p=%u id=%u scan_us=%u load_us=%u hits=%u cmd18=%u retry=%u hash=%08x ok=%u\r\n",
               pass, m, (unsigned)(mid-start), (unsigned)(end-mid), hits, multi_reads,
               failures, hash, (unsigned)(i == requests && hash == reference && !failures));
        if(i != requests || hash != reference)
            break;
    }
    conservative_mode();
    printf("[TRACE] done\r\n");
}
#endif

static uint8_t sd_write_block_checked(uint32_t lba, const uint8_t *src, uint8_t verify)
{
    uint32_t arg = fat32_card_is_sdhc() ? lba : lba * SD_BLOCK_SIZE;
    conservative_mode();
    uint8_t r1 = sd_command(24, arg, 0x01, NULL, 0, 0);
    uint8_t response;

    if(r1 != 0x00)
    {
        sd_deselect();
        printf("[SD] CMD24 command failed lba=%u r1=0x%02X\r\n", lba, r1);
        return 0;
    }

    sd_spi_xfer(0xFF);
    sd_spi_xfer(0xFE);
    for(uint16_t i = 0; i < SD_BLOCK_SIZE; i++)
        sd_spi_xfer(src[i]);
    sd_spi_xfer(0xFF);
    sd_spi_xfer(0xFF);

    response = 0xFF;
    for(uint8_t i = 0; i < 64; i++)
    {
        response = sd_spi_xfer(0xFF);
        if(response != 0xFF)
            break;
    }
    if((response & 0x1FU) != 0x05)
    {
        sd_deselect();
        printf("[SD] CMD24 data reject lba=%u resp=0x%02X\r\n", lba, response);
        return 0;
    }

    for(uint32_t i = 0; i < SD_WRITE_TIMEOUT; i++)
    {
        if(sd_spi_xfer(0xFF) == 0xFF)
        {
            sd_deselect();
            if(!verify)
                return 1;
            uint8_t *verify_sector = fat32_verify_scratch();
            if(!sd_read_block(lba, verify_sector))
            {
                printf("[SD] CMD24 verify read failed lba=%u\r\n", lba);
                return 0;
            }
            if(memcmp(src, verify_sector, SD_BLOCK_SIZE) != 0)
            {
                printf("[SD] CMD24 verify mismatch lba=%u\r\n", lba);
                return 0;
            }
            return 1;
        }
    }

    sd_deselect();
    printf("[SD] CMD24 busy timeout lba=%u\r\n", lba);
    return 0;
}

uint8_t sd_write_block(uint32_t lba, const uint8_t *src)
{
    return sd_write_block_checked(lba, src, 1);
}

uint8_t sd_write_block_fast(uint32_t lba, const uint8_t *src)
{
    return sd_write_block_checked(lba, src, 0);
}

uint8_t sd_init_card(void)
{
    uint8_t r1;
    uint8_t r7[4] = {0};
    uint8_t ocr[4] = {0};
    uint8_t v2_card = 0;

    invalidate();
    fat32_card_reset_state();
    sd_spi_board_init(SD_INIT_CLK_HZ);

    for(uint8_t i = 0; i < 12; i++)
        sd_spi_xfer(0xFF);

    r1 = sd_command(0, 0, 0x95, NULL, 0, 1);
    if(r1 != 0x01)
    {
        if(!fat32_probe_silent())
            printf("[SD] CMD0 failed r1=0x%02X\r\n", r1);
        return 0;
    }

    r1 = sd_command(8, 0x000001AAUL, 0x87, r7, sizeof(r7), 1);
    if(r1 == 0x01 && r7[2] == 0x01 && r7[3] == 0xAA)
        v2_card = 1;

    for(uint16_t i = 0; i < 1000; i++)
    {
        (void)sd_command(55, 0, 0x01, NULL, 0, 1);
        r1 = sd_command(41, v2_card ? 0x40000000UL : 0, 0x01, NULL, 0, 1);
        if(r1 == 0x00)
            break;
        hal_sleep_ms(1);
    }
    if(r1 != 0x00)
    {
        if(!fat32_probe_silent())
            printf("[SD] ACMD41 failed r1=0x%02X\r\n", r1);
        return 0;
    }

    r1 = sd_command(58, 0, 0x01, ocr, sizeof(ocr), 1);
    if(r1 == 0x00 && (ocr[0] & 0x40U))
        fat32_card_set_sdhc(1);
    if(!fat32_card_is_sdhc())
        (void)sd_command(16, SD_BLOCK_SIZE, 0x01, NULL, 0, 1);

    sd_spi_config(mhz * 1000000U);
    fat32_card_set_present(1);
    printf("[SD] card init ok type=%s\r\n", fat32_card_is_sdhc() ? "SDHC" : "SDSC");
    return 1;
}
