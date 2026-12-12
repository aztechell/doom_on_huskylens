# SPDX-License-Identifier: GPL-3.0-or-later
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def section(file, start, stop):
    text = (ROOT / file).read_text()
    pos = text.index(start)
    return text[pos:text.index(stop, pos)]


@unittest.skipUnless(shutil.which("cc"), "requires a native C compiler")
class DisplayTest(unittest.TestCase):
    def test_frame(self):
        lcd = "firmware/src/drivers/lcd_st7789.c"
        code = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HUSKYLENS 1
#define CMAP256 1
#define SCREENWIDTH 320
#define SCREENHEIGHT 200
#define COLOR_BLACK 0
#define LCD_W 320
#define DOOMGENERIC_RESX 320
#define DOOMGENERIC_RESY 200
#define DOOM_Y_OFFSET 20
#define LCD_SPI 0
#define LCD_CS 1
#define GPIOHS_LCD_DC_OR_AUX 2
#define CHARGE(x)
#define poll_buttons() ((void)0)
#define DG_GetTicksMs() 0U
typedef uint8_t pixel_t;
uint8_t I_VideoBuffer[64000], DG_ScreenBuffer[64000];
uint16_t g_palette[256];
unsigned g_frames, g_fps_started_ms, active, bits, dc, calls;
int fb_scaling = 1;
struct {int xres,yres,bits_per_pixel;} s_Fb={320,200,8};
void hal_gpiohs_write(int pin,int v){dc=v;}
void hal_spi_fifo_set_frame_bits(int dev,int b){assert(!active);bits=b;}
void hal_spi_fifo_set_tmod_tx(int dev){}
void hal_spi_fifo_begin(int dev,int cs){
    assert(!active && bits==16 && dc); active=1; calls++;
}
void hal_spi_fifo_write16(int dev,const uint16_t *p,size_t n){
    assert(active && n==320);
    while(n--){putchar(*p>>8);putchar(*p++ & 255);}
}
void hal_spi_fifo_end(int dev){assert(active);active=0;}
void hal_spi_fifo_send_bytes(int dev,int cs,const uint8_t *p,size_t n){
    assert(!active && bits==8 && dc==(n!=1));
    if(n==640) calls++;
    fwrite(p,1,n,stdout);
}
void DG_DrawIndexed(const pixel_t *);
"""
        code += section(lcd, "static uint16_t g_line", "static uint8_t g_glyph")
        code += section(lcd, "uint8_t *lcd_line_buffer", "void lcd_data_u8")
        code += section(lcd, "void lcd_set_window", "void lcd_init_original")
        code += section("firmware/src/doom/doom_platform.c", "void DG_DrawFrame", "void DG_SleepMs")
        code += section("engine/doomgeneric/doomgeneric/i_video.c", "void I_FinishUpdate (void)", "void I_ReadScreen")
        code += """
int main(void){
    for(int i=0;i<256;i++) g_palette[i]=(i*7919)&65535;
    for(int i=0;i<64000;i++) I_VideoBuffer[i]=(i+i/320)&255;
    I_FinishUpdate();
    assert(!active && bits==8);
#ifdef ROW_OUTPUT
    assert(calls==200 && !memcmp(DG_ScreenBuffer,I_VideoBuffer,64000));
#else
    assert(calls==1 && DG_ScreenBuffer[1]==0);
#endif
}
"""
        expected = bytes.fromhex("2a0000013f2b001400db2c") + b"".join(
            (((i + i // 320) % 256 * 7919) % 65536).to_bytes(2, "big")
            for i in range(64000))
        with tempfile.TemporaryDirectory() as folder:
            exe = str(Path(folder) / "frame")
            for flags in ([], ["-DROW_OUTPUT", "-DHK_ROW_REFERENCE"]):
                subprocess.run(["cc", *flags, "-x", "c", "-", "-o", exe],
                               input=code, text=True, check=True)
                self.assertEqual(subprocess.check_output([exe]), expected)
