# SPDX-License-Identifier: GPL-3.0-or-later
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def extract(path, start, end):
    source = (ROOT / path).read_text()
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


@unittest.skipUnless(shutil.which("cc"), "native compiler needed")
class WadPacing(unittest.TestCase):
    def test_metadata_cache_and_frame_clock(self):
        code = """
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
static uint64_t clock_us;
static unsigned polls, reads, pos, errors, bytes;
static uint64_t hal_time_us(void) {return clock_us++;}
static void hal_sleep_ms(unsigned n) {clock_us += n*1000;}
static void poll_buttons(void) {polls++;}
#define SD_BLOCK_SIZE 512
#define SD_READ_TIMEOUT_US 100U
static unsigned delay_bytes;
static unsigned high_capacity=1;
#define fat32_card_is_sdhc() high_capacity
#define sd_deselect() ((void)0)
static int sd_command(int cmd, unsigned lba, int crc, void *p, int n, int close) {
    if(!high_capacity) {
        assert(cmd==17 && (lba==20*512 || lba==21*512));
    }
    ++reads;
    pos = 0;
    return lba == 99;
}
#define SD_CMD_TIMEOUT 10
#define SD_READY_TIMEOUT 10
#define SD_RUN_CLK_HZ 4000000U
static unsigned bad_crc, resets;
static void sd_spi_config(unsigned hz) {assert(hz == SD_RUN_CLK_HZ); resets++;}
static int sd_wait_ready(int timeout) {return 1;}
static int sd_spi_read512(uint8_t *dst) {memset(dst,42,512);pos+=512;return 1;}
static unsigned char sd_spi_xfer(int out) {
    if(delay_bytes){--delay_bytes;return 255;}
    unsigned i = pos++;
    if(i >= 1030) return i == 1037 ? 0 : 255;
    switch(i % 515) {
        case 0: return 0xfe;
        case 513: return 0x1c;
        case 514: if(bad_crc){bad_crc--;return 0;}return 0x97;
        default: return 42;
    }
}
typedef struct {void *wad_file; int position;} lumpinfo_t;
static lumpinfo_t lumpinfo[1] = {{NULL, 100}};
static int W_LumpLength(int i) {return 4096;}
static int W_Read(void *w, unsigned off, void *dst, size_t len) {
    assert(off == 100 + bytes);
    bytes += len;
    return len;
}
#define I_Error(...) (++errors)
"""
        code += extract("firmware/src/doom/doom_platform.c",
                        "void doom_platform_wait_frame", "void DG_Init")
        code += extract("firmware/src/storage/sd_card.c",
                        "// One direct-mapped", "static uint8_t sd_write_block_checked")
        code += extract("engine/doomgeneric/doomgeneric/r_data.c",
                        "static void ReadPatchPart", "void R_GenerateLookup")
        code += """
int main(void) {
    uint8_t dst[1024];
    for(int i=0;i<128;i++) {
        assert(sd_read_block(5,dst) && dst[511]==42);
        dst[511]=0;
    }
    assert(reads==1);
    assert(sd_read_blocks(6,dst,2) && reads==2 && pos==1038 && dst[1023]==42);
    assert(!sd_read_blocks(9,dst,0) && !sd_read_blocks(9,dst,9));
    high_capacity=0;
    assert(sd_read_blocks(20,dst,2) && reads==4 && fifo && mhz==12);
    high_capacity=1;
    reads=2;
    bad_crc=1;
    assert(sd_read_block(10,dst) && reads==4 && resets==1 && !fifo && mhz==4);
    reads=0;
    assert(!sd_read_block(99,dst) && !sd_read_block(99,dst));
    assert(sd_read_block(5,dst) && reads==5);
    ReadPatchPart(0,0,dst,8);
    ReadPatchPart(0,8,dst,256);
    ReadPatchPart(0,4092,dst,8);
    assert(bytes==264 && errors==1);
    delay_bytes=1500;
    assert(sd_read_block(12,dst) && slow_blocks==1 && !delay_bytes);
    delay_bytes=10000;
    assert(!sd_read_block(13,dst) && delay_bytes>0);
    clock_us=0;
    doom_platform_wait_frame();
    clock_us=30000;
    doom_platform_wait_frame();
    assert(polls && clock_us==33335);
    clock_us=90000;
    doom_platform_wait_frame();
    assert(clock_us==90001);
    doom_platform_wait_frame();
    assert(clock_us==123335);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = str(Path(tmp) / "test")
            subprocess.run(["cc", "-x", "c", "-", "-o", exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)
