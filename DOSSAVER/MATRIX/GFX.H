#ifndef GFXMODE_H
#define GFXMODE_H

#define GFX_MODE13 0
#define GFX_MODEX360 1
#define GFX_MODE720_256 2
#define GFX_MODE720_16 3
#define GFX_MODE640_256 4
#define GFX_MODE640_16 5
#define GFX_MODEX320 6   /* 320x240 Mode X: square pixels on a 4:3 screen */
#define GFX_VBE480 7     /* VESA 101h 640x480 */
#define GFX_VBE600 8     /* VESA 103h 800x600 */
#define GFX_VBE768 9     /* VESA 105h 1024x768 */
#define GFX_MODEX400 10  /* FIREWORK's 400x300 from VESA 102h */

/* 256-colour palette layout:
     0          black / transparent sprite pixels
     48..63     the captured text-mode colours (never changed)
     64..127    background edge blends (GFX_SMOOTH_MAX of them)
     128..255   16 bubble ramps of 8 entries; entry 0 of each is unused,
                entries 1..7 are the sprite's shade levels. */
#define GFX_SMOOTH_MAX 64
#define GFX_BUBBLE_BASE 128
#define GFX_BUBBLE_SLOT 8
#define GFX_BUBBLE_SLOTS 16

int Gfx_Enter(int mode);
void Gfx_Clear(unsigned char color);
void Gfx_Pixel(int x, int y, unsigned char color);
void Gfx_TestPattern(int mode);
int Gfx_Width(void);
int Gfx_Height(void);
int Gfx_ColorDepth(void);
int Gfx_PageCount(void);
void Gfx_SetWritePage(unsigned page);
void Gfx_FlipPage(unsigned page);
void Gfx_SetBubblePalette(void);
void Gfx_SetBubbleRamp(unsigned slot, unsigned char r, unsigned char g,
                       unsigned char b);
void Gfx_SetTextPalette(const unsigned char rgb[16][3]);
void Gfx_SetSmoothPalette(const unsigned char rgb[][3], unsigned count);
void Gfx_WaitVsync(void);
/* Fast far copy (32-bit moves, word-aligned destination). */
void Gfx_FarCopy(void far *dst, const void far *src, unsigned n);
/* Rows given to Gfx_CopyRow must start and end on multiples of this. */
int Gfx_RowAlign(void);
void Gfx_CopyRow(int x, int y, int width, const unsigned char far *pixels);
void Gfx_CopyRect(int x, int y, int width, int height,
                  const unsigned char far *pixels, unsigned stride);
void Gfx_BlitSprite(int x, int y, int width, int height,
                    const unsigned char *pixels, unsigned stride);
/* Like Gfx_BlitSprite, but adds colorAdd to each opaque pixel (256 colours). */
void Gfx_BlitSpriteTinted(int x, int y, int width, int height,
                          const unsigned char far *pixels, unsigned stride,
                          unsigned char colorAdd);

#endif
