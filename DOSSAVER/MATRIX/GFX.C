/* MATRIX copy of ..\bubbles\GFXMODE.C (the modes that work on the 486),
   extended with VESA 640x480/800x600/1024x768 and FIREWORK's 400x300.
   Independent VGA backends for Milestone 3.
   The 360x200 register values and setup sequence follow VPLAY.CPP's tested
   Trident 8900 mode (2026-12-10). */
#include <conio.h>
#include <dos.h>
#include <mem.h>
#include "GFX.H"

static unsigned x360Crtc[] = {
    0x6B00, 0x5901, 0x5A02, 0x8E03, 0x5E04, 0x8A05,
    0x2D13, 0x0014, 0xE317
};
static unsigned screenWidth = 320, pitch = 80, planeBytes = 16000;
static int modeX;   /* unchained 256 colours, two pages (360x200, 320x240) */
static unsigned writePageOffset;
static unsigned screenHeight = 200;
static unsigned colorsPerPixel = 256;
static unsigned long vbeGranularity, vbeWindowBytes;
static unsigned vbeWindow, vbeWindowSegment;
/* The card's own bank-switch routine (VBE mode info offset 0Ch); calling it
   directly is much faster than going through INT 10h for every switch. */
static void (far *vbeWinFunc)(void);

/* Splits a linear VRAM address into bank and window offset. With the usual
   64 KB granularity that is just the high and low words (no long division,
   which is slow on a 486). */
static unsigned vbeSplit(unsigned long address, unsigned *offset)
{
    if (vbeGranularity == 65536UL) {
        *offset = (unsigned)address;
        return (unsigned)(address >> 16);
    }
    *offset = (unsigned)(address % vbeGranularity);
    return (unsigned)(address / vbeGranularity);
}

/* Maps bank into window A, if it is not there already. */
static int vbeSetBank(unsigned bank)
{
    union REGS regs;
    if (bank == vbeWindow) return 1;
    if (vbeWinFunc) {
        /* VBE window function: BH=0 (set), BL=0 (window A), DX=bank. */
        _BX = 0;
        _DX = bank;
        vbeWinFunc();
    } else {
        regs.x.ax = 0x4F05;
        regs.x.bx = 0;
        regs.x.dx = bank;
        int86(0x10, &regs, &regs);
        if (regs.x.ax != 0x004F) return 0;
    }
    vbeWindow = bank;
    return 1;
}
static int bankedVbe, planar16;
/* Planar 16-colour writes must read VRAM first to load the VGA latches; Turbo C
   drops a bare (void) read, so store it in a global. */
unsigned char latchSink;
static int planarRowMode;   /* VGA set up for copyRowPlanar (write mode 0) */
/* Added to opaque sprite pixels by Gfx_BlitSpriteTinted (256 colours only). */
static unsigned char spriteColorAdd;
static unsigned char vbeModeInfo[256];

static unsigned readCrtc(unsigned index)
{
    outportb(0x3D4, (unsigned char)index);
    return inportb(0x3D5);
}

static void writeCrtc(unsigned index, unsigned value)
{
    outportb(0x3D4, (unsigned char)index);
    outportb(0x3D5, (unsigned char)value);
}

static void setVertical400(void)
{
    unsigned char misc = (unsigned char)inportb(0x3CC);
    unsigned protection = readCrtc(0x11);
    /* Use the VGA's standard 400-line, 70 Hz vertical counters. */
    outport(0x3C4, 0x0100); /* Sequencer reset while changing clocking. */
    outportb(0x3C2, (misc & 0x3F) | 0x40);
    outport(0x3C4, 0x0300);
    writeCrtc(0x11, protection & 0x7F);
    writeCrtc(0x06, 0xBF);
    writeCrtc(0x07, 0x1F);
    writeCrtc(0x09, 0x40);
    writeCrtc(0x10, 0x9C);
    writeCrtc(0x12, 0x8F);
    writeCrtc(0x15, 0x96);
    writeCrtc(0x16, 0xB9);
    writeCrtc(0x11, 0x8E);
}

static int stretchHorizontal720(void)
{
    unsigned total, blankStart, blankEnd, syncStart, syncEnd;
    unsigned blankWidth, syncWidth, reg3, reg5, misc, protection;
    unsigned displayEnd, extra;
    /* Widen the card's own 640-pixel line by 1/8. Do not assume 8 pixels per
       character clock: the Trident 8900 counts 4 in 256-colour modes, so a
       fixed value of 89 showed only 360 pixels (the left half). */
    displayEnd = readCrtc(1);
    extra = (displayEnd + 1) / 8;
    total = readCrtc(0);
    blankStart = readCrtc(2);
    reg3 = readCrtc(3);
    reg5 = readCrtc(5);
    blankEnd = (reg3 & 0x1F) | ((reg5 & 0x80) ? 0x20 : 0);
    blankWidth = (blankEnd - blankStart) & 0x3F;
    syncStart = readCrtc(4);
    syncEnd = reg5 & 0x1F;
    syncWidth = (syncEnd - syncStart) & 0x1F;
    if (!extra || total + extra > 255 || blankStart + extra > 255 ||
        syncStart + extra > 255 || displayEnd + extra > 255) return 0;

    /* 640x400 SVGA timing scaled to a 720-dot active line. */
    misc = inportb(0x3CC);
    outportb(0x3C2, (misc & 0xF3) | 0x04); /* 28.322 MHz pixel clock. */
    protection = readCrtc(0x11);
    writeCrtc(0x11, protection & 0x7F);
    writeCrtc(0, total + extra);
    writeCrtc(1, displayEnd + extra);
    writeCrtc(2, blankStart + extra);
    writeCrtc(4, syncStart + extra);
    reg3 = (reg3 & 0xE0) | ((blankStart + extra + blankWidth) & 0x1F);
    reg5 = (reg5 & 0x60) |
           ((blankStart + extra + blankWidth) & 0x20 ? 0x80 : 0) |
           ((syncStart + extra + syncWidth) & 0x1F);
    writeCrtc(3, reg3);
    writeCrtc(5, reg5);
    writeCrtc(0x11, protection);
    return readCrtc(1) == displayEnd + extra;
}

static int setVbeMode(unsigned mode, unsigned width, unsigned height,
                      int stretch720)
{
    unsigned char far *info = (unsigned char far *)vbeModeInfo;
    union REGS regs;
    struct SREGS segs;
    unsigned attributes, granularity, windowSize, segment, pitchBytes;
    unsigned i;
    for (i = 0; i < 256; ++i) vbeModeInfo[i] = 0;
    segread(&segs);
    regs.x.ax = 0x4F01;
    regs.x.cx = mode;
    regs.x.di = FP_OFF(info);
    segs.es = FP_SEG(info);
    int86x(0x10, &regs, &regs, &segs);
    if (regs.x.ax != 0x004F) return 0;
    attributes = info[0] | ((unsigned)info[1] << 8);
    if ((attributes & 0x19) != 0x19 || info[24] != 1 ||
        info[25] != 8 || info[27] != 4 || !(info[2] & 4))
        return 0;
    granularity = info[4] | ((unsigned)info[5] << 8);
    windowSize = info[6] | ((unsigned)info[7] << 8);
    segment = info[8] | ((unsigned)info[9] << 8);
    if (!segment || !granularity || !windowSize || windowSize < granularity ||
        windowSize > 64)
        return 0;

    regs.x.ax = 0x4F02;
    regs.x.bx = mode;
    int86(0x10, &regs, &regs);
    if (regs.x.ax != 0x004F) return 0;
    if (height == 400) {
        regs.x.ax = 0x4F06;
        regs.x.bx = 0;
        regs.x.cx = width;
        int86(0x10, &regs, &regs);
        if (regs.x.ax != 0x004F || regs.x.cx < width || regs.x.bx < width) return 0;
        pitchBytes = regs.x.bx;
    } else {
        pitchBytes = info[16] | ((unsigned)info[17] << 8);   /* bytes per line */
        if (pitchBytes < width) return 0;
    }
    if (stretch720 && !stretchHorizontal720()) return 0;

    vbeGranularity = (unsigned long)granularity * 1024UL;
    vbeWindowBytes = (unsigned long)windowSize * 1024UL;
    vbeWindowSegment = segment;
    vbeWindow = 0xFFFF; /* Force the first bank selection through VBE. */
    vbeWinFunc = (void (far *)(void))MK_FP(info[14] | ((unsigned)info[15] << 8),
                                           info[12] | ((unsigned)info[13] << 8));
    if (!info[12] && !info[13] && !info[14] && !info[15]) vbeWinFunc = 0;
    bankedVbe = 1;
    planar16 = 0;
    screenWidth = width;
    screenHeight = height;
    colorsPerPixel = 256;
    pitch = pitchBytes;
    planeBytes = 0;
    writePageOffset = 0;
    Gfx_Clear(0);
    return 1;
}

static int setVga400_16(unsigned width)
{
    union REGS regs;
    unsigned protection;
    regs.x.ax = 0x0012;
    int86(0x10, &regs, &regs);
    /* Mode 12h maps colours 6 and 8..15 to DAC 20h and 38h..3Fh; make the
       attribute palette 1:1 so Gfx_SetTextPalette's DAC 0..15 are used. */
    {
        unsigned char i;
        for (i = 0; i < 16; ++i) {
            (void)inportb(0x3DA);
            outportb(0x3C0, i);
            outportb(0x3C0, i);
        }
        (void)inportb(0x3DA);
        outportb(0x3C0, 0x20); /* Re-enable video output. */
    }
    setVertical400();
    if (width == 720 && !stretchHorizontal720()) return 0;
    protection = readCrtc(0x11);
    writeCrtc(0x11, protection & 0x7F);
    writeCrtc(0x13, width == 720 ? 45 : 40);
    writeCrtc(0x11, protection);
    if (readCrtc(0x13) != (width == 720 ? 45 : 40)) return 0;
    bankedVbe = 0;
    planar16 = 1;
    screenWidth = width;
    screenHeight = 400;
    colorsPerPixel = 16;
    pitch = width / 8;
    planeBytes = pitch * screenHeight;
    writePageOffset = 0;
    outport(0x3C4, 0x0F02);
    outport(0x3CE, 0xFF08);
    _fmemset(MK_FP(0xA000, 0), 0, planeBytes);
    outport(0x3CE, 0x0005);
    return 1;
}

static void transferRect(int x, int y, int width, int height,
                         const unsigned char far *pixels, unsigned stride,
                         int transparent)
{
    int sx, sy, right, bottom, plane, col, row;
    unsigned offset;
    unsigned char color;
    unsigned char far *vram = (unsigned char far *)MK_FP(0xA000, 0);

    if (!pixels || width <= 0 || height <= 0) return;
    sx = x < 0 ? -x : 0;
    sy = y < 0 ? -y : 0;
    right = x + width;
    bottom = y + height;
    if (right > (int)screenWidth) right = screenWidth;
    if (bottom > (int)screenHeight) bottom = screenHeight;
    if (right <= x + sx || bottom <= y + sy) return;
    width = right - (x + sx);
    height = bottom - (y + sy);

    if (planar16) {
        int r, c;
        volatile unsigned char far *dst =
            (volatile unsigned char far *)MK_FP(0xA000, 0);
        planarRowMode = 0;
        outport(0x3C4, 0x0F02);
        outport(0x3CE, 0x0205); /* VGA write mode 2: four-bit color indices. */
        for (r = 0; r < height; ++r) {
            unsigned srcBase = (unsigned)(sy + r) * stride;
            unsigned dstBase = (unsigned)(y + sy + r) * pitch;
            for (c = 0; c < width; ++c) {
                unsigned char value = pixels[srcBase + sx + c];
                unsigned px = (unsigned)(x + sx + c);
                unsigned char color;
                if (transparent && !value) continue;
                if (transparent) color = 15;
                else if (value >= 48 && value <= 63) color = value - 48;
                else if (value >= GFX_BUBBLE_BASE) color = 15; /* composited bubble */
                else color = 0;
                outport(0x3CE, ((0x80u >> (px & 7)) << 8) | 8);
                latchSink = dst[dstBase + (px >> 3)]; /* Load VGA latches for the other pixels. */
                dst[dstBase + (px >> 3)] = color;
            }
        }
        outport(0x3CE, 0xFF08);
        outport(0x3CE, 0x0005);
        return;
    }

    if (bankedVbe) {
        for (row = 0; row < height; ++row) {
            unsigned long address = (unsigned long)(y + sy + row) * pitch + x + sx;
            const unsigned char far *src = pixels + (unsigned)(sy + row) * stride + sx;
            int remain = width;
            while (remain > 0) {
                unsigned offset;
                unsigned bank = vbeSplit(address, &offset);
                unsigned chunk = remain;
                if (!vbeSetBank(bank)) return;
                if (chunk > vbeWindowBytes - offset)
                    chunk = (unsigned)(vbeWindowBytes - offset);
                if (transparent) {
                    /* Colour 0 is transparent: leave the background there. */
                    unsigned char far *dst =
                        (unsigned char far *)MK_FP(vbeWindowSegment, offset);
                    unsigned k;
                    for (k = 0; k < chunk; ++k)
                        if (src[k]) dst[k] = (unsigned char)(src[k] + spriteColorAdd);
                } else
                    _fmemcpy((unsigned char far *)MK_FP(vbeWindowSegment, offset), src, chunk);
                src += chunk;
                address += chunk;
                remain -= chunk;
            }
        }
        return;
    }

    if (!modeX && screenWidth == 320 && pitch == 80 && planeBytes == 16000 &&
        Gfx_Width() == 320 && !transparent) {
        int r;
        for (r = 0; r < height; ++r) {
            _fmemcpy(vram + (unsigned)(y + sy + r) * 320 + x + sx,
                     pixels + (unsigned)(sy + r) * stride + sx, width);
        }
        return;
    }

    if (!modeX && screenWidth == 320 && Gfx_Width() == 320) {
        int r, c;
        if (!transparent) {
            for (r = 0; r < height; ++r) {
                const unsigned char far *src = pixels + (unsigned)(sy + r) * stride + sx;
                unsigned char far *dst = vram + (unsigned)(y + sy + r) * 320 + x + sx;
                _fmemcpy(dst, src, width);
            }
        } else {
            for (r = 0; r < height; ++r)
                for (c = 0; c < width; ++c) {
                    color = pixels[(unsigned)(sy + r) * stride + sx + c];
                    if (color) vram[(unsigned)(y + sy + r) * 320 + x + sx + c] = (unsigned char)(color + spriteColorAdd);
                }
        }
        return;
    }

    for (plane = 0; plane < 4; ++plane) {
        col = sx;
        while (col < sx + width && ((x + col) & 3) != plane) ++col;
        if (col >= sx + width) continue;
        outport(0x3C4, ((1U << plane) << 8) | 2);
        for (row = 0; row < height; ++row) {
            unsigned srcBase = (unsigned)(sy + row) * stride;
            unsigned dstBase = writePageOffset +
                (unsigned)(y + sy + row) * pitch + (x + col) / 4;
            int c;
            for (c = col; c < sx + width; c += 4) {
                color = pixels[srcBase + c];
                if (!transparent) vram[dstBase + (c - col) / 4] = color;
                else if (color)
                    vram[dstBase + (c - col) / 4] = (unsigned char)(color + spriteColorAdd);
            }
        }
    }
    outport(0x3C4, 0x0F02);
}

static void setMode13(void)
{
    union REGS r;
    r.h.ah = 0; r.h.al = 0x13;
    int86(0x10, &r, &r);
}

static void setModeX360(void)
{
    unsigned char v;
    int i;

    setMode13();
    /* Unchain planes; enter sequencer reset while changing the dot clock. */
    outportb(0x3C4, 4); outportb(0x3C5, 6);
    outportb(0x3C4, 0); outportb(0x3C5, 1);
    outportb(0x3C2, 0x67);              /* 28.322 MHz, color CRTC, VGA RAM */
    outportb(0x3C4, 0); outportb(0x3C5, 3);

    outportb(0x3D4, 0x11);
    v = inportb(0x3D5);
    outportb(0x3D5, v & 0x7F);          /* unlock CRTC 0..7 */
    for (i = 0; i < 9; ++i) {
        outportb(0x3D4, x360Crtc[i] & 0xFF);
        outportb(0x3D5, x360Crtc[i] >> 8);
    }

    outport(0x3C4, 0x0F02);             /* enable writes to all four planes */
    screenWidth = 360; pitch = 90; planeBytes = 18000;
    writePageOffset = 0;
    _fmemset(MK_FP(0xA000, 0), 0, planeBytes);
}

/* 320x240 Mode X: the well-known register set (25 MHz clock, 60 Hz,
   480 scan lines shown as 240 doubled rows), two pages of 19200 bytes. */
static void setModeX320(void)
{
    static const unsigned crtc[] = {
        0x0D06, 0x3E07, 0x4109, 0xEA10, 0xAC11, 0xDF12,
        0x0014, 0xE715, 0x0616, 0xE317
    };
    unsigned char v;
    int i;
    setMode13();
    outportb(0x3C4, 4); outportb(0x3C5, 6);     /* unchain planes */
    outportb(0x3C4, 0); outportb(0x3C5, 1);     /* sequencer reset */
    outportb(0x3C2, 0xE3);                      /* 25 MHz, 480-line sync */
    outportb(0x3C4, 0); outportb(0x3C5, 3);
    outportb(0x3D4, 0x11);
    v = inportb(0x3D5);
    outportb(0x3D5, v & 0x7F);                  /* unlock CRTC 0..7 */
    for (i = 0; i < 10; ++i) {
        outportb(0x3D4, crtc[i] & 0xFF);
        outportb(0x3D5, crtc[i] >> 8);
    }
    outport(0x3C4, 0x0F02);
    screenWidth = 320; pitch = 80; planeBytes = 19200;
    writePageOffset = 0;
    _fmemset(MK_FP(0xA000, 0), 0, 0xFFFF);
}
/* 400x300 256 colours, as FIREWORK (..\VGAMODE.H openModeX400): the
   card's VESA 800x600 16-colour mode (102h) switched to 256-colour
   unchained scanout with each row shown twice. Same layout as Mode X. */
static int setModeX400(void)
{
    unsigned char far *info = (unsigned char far *)vbeModeInfo;
    union REGS regs;
    struct SREGS segs;
    unsigned i, overflow, lines, maxScan, clocking;
    for (i = 0; i < 256; ++i) vbeModeInfo[i] = 0;
    segread(&segs);
    regs.x.ax = 0x4F01; regs.x.cx = 0x102;
    regs.x.di = FP_OFF(info); segs.es = FP_SEG(info);
    int86x(0x10, &regs, &regs, &segs);
    if (regs.x.ax != 0x004F) return 0;
    if (((info[0] | (info[1] << 8)) & 0x79) != 0x19 ||
        (info[2] & 7) != 7 || (info[6] | (info[7] << 8)) != 64 ||
        (info[8] | ((unsigned)info[9] << 8)) != 0xA000u ||
        (info[16] | (info[17] << 8)) != 100 ||
        (info[18] | (info[19] << 8)) != 800 ||
        (info[20] | (info[21] << 8)) != 600 ||
        info[24] != 4 || info[25] != 4 || info[27] != 3)
        return 0;
    regs.x.ax = 0x4F02; regs.x.bx = 0x102;
    int86(0x10, &regs, &regs);
    if (regs.x.ax != 0x004F) return 0;
    if (!(inportb(0x3CC) & 1)) return 0;
    overflow = readCrtc(7);
    lines = 1 + readCrtc(0x12) + ((overflow & 2) << 7) + ((overflow & 0x40) << 3);
    maxScan = readCrtc(9);
    outportb(0x3C4, 1);
    clocking = inportb(0x3C5);
    outportb(0x3C4, 4);
    if (lines != 600 || readCrtc(1) != 99 || (clocking & 0x29) != 1 ||
        (maxScan & 0x9F) || readCrtc(0x13) != 100 / 2 ||
        (readCrtc(0x14) & 0x40) || !(readCrtc(0x17) & 0x40) ||
        (inportb(0x3C5) & 0x0E) != 0x06)
        return 0;
    outport(0x3C4, (clocking | 0x20) * 256 + 1);
    outport(0x3D4, (maxScan | 1) * 256 + 9);   /* repeat each stored row */
    outport(0x3CE, 0x4005);                    /* 256-colour shift */
    latchSink = inportb(0x3DA);
    for (i = 0; i < 16; ++i) { outportb(0x3C0, i); outportb(0x3C0, i); }
    outportb(0x3C0, 0x10); outportb(0x3C0, 0x41);
    outportb(0x3C0, 0x12); outportb(0x3C0, 0x0F);
    outportb(0x3C0, 0x13); outportb(0x3C0, 0);
    outportb(0x3C0, 0x14); outportb(0x3C0, 0);
    outportb(0x3C0, 0x20);
    outport(0x3C4, 0x0F02);
    screenWidth = 400; pitch = 100; planeBytes = 30000;
    writePageOffset = 0;
    _fmemset(MK_FP(0xA000, 0), 0, planeBytes);
    /* Screen on again (FIREWORK's unblankModeX400). */
    outportb(0x3C4, 1);
    outport(0x3C4, ((inportb(0x3C5) & 0xDFu) << 8) | 1);
    return 1;
}

int Gfx_Enter(int mode)
{
    writePageOffset = 0;
    bankedVbe = planar16 = modeX = 0;
    if (mode == GFX_MODE13) {
        setMode13(); screenWidth = 320; screenHeight = 200;
        colorsPerPixel = 256; pitch = 80; planeBytes = 16000;
    }
    else if (mode == GFX_MODEX360) {
        setModeX360(); screenHeight = 200; colorsPerPixel = 256; modeX = 1;
    }
    else if (mode == GFX_MODEX320) {
        setModeX320(); screenHeight = 240; colorsPerPixel = 256; modeX = 1;
    }
    else if (mode == GFX_MODE720_256) {
        if (!setVbeMode(0x100, 720, 400, 1)) return 0;
    }
    else if (mode == GFX_MODE720_16) {
        if (!setVga400_16(720)) return 0;
    }
    else if (mode == GFX_MODE640_256) {
        if (!setVbeMode(0x100, 640, 400, 0)) return 0;
    }
    else if (mode == GFX_MODE640_16) {
        if (!setVga400_16(640)) return 0;
    }
    else if (mode == GFX_VBE480) {
        if (!setVbeMode(0x101, 640, 480, 0)) return 0;
    }
    else if (mode == GFX_VBE600) {
        if (!setVbeMode(0x103, 800, 600, 0)) return 0;
    }
    else if (mode == GFX_VBE768) {
        if (!setVbeMode(0x105, 1024, 768, 0)) return 0;
    }
    else if (mode == GFX_MODEX400) {
        if (!setModeX400()) return 0;
        screenHeight = 300; colorsPerPixel = 256; modeX = 1;
    }
    else return 0;
    return 1;
}

void Gfx_Clear(unsigned char color)
{
    unsigned char far *vram = (unsigned char far *)MK_FP(0xA000, 0);
    unsigned n;
    if (bankedVbe) {
        unsigned long total = (unsigned long)pitch * screenHeight;
        unsigned long address = 0;
        while (address < total) {
            unsigned offset;
            unsigned bank = vbeSplit(address, &offset);
            unsigned long remain = total - address;
            unsigned long avail = vbeWindowBytes - offset;
            unsigned chunk;
            /* 64 KB does not fit in a 16-bit unsigned (it wraps to 0). */
            if (avail > 0x8000UL) avail = 0x8000UL;
            chunk = remain > avail ? (unsigned)avail : (unsigned)remain;
            if (!vbeSetBank(bank)) break;
            _fmemset((unsigned char far *)MK_FP(vbeWindowSegment, offset), color, chunk);
            address += chunk;
        }
        vbeWindow = 0xFFFF;
        return;
    }
    if (planar16) {
        outport(0x3C4, 0x0F02);
        outport(0x3CE, 0x0005);
        planarRowMode = 0;
        outport(0x3CE, 0xFF08);
        _fmemset(vram, color, planeBytes);
        outport(0x3CE, 0x0205);
        return;
    }
    outport(0x3C4, 0x0F02);
    for (n = 0; n < planeBytes; ++n) vram[writePageOffset + n] = color;
}

void Gfx_Pixel(int x, int y, unsigned char color)
{
    unsigned char far *vram;
    if (x < 0 || x >= screenWidth || y < 0 || y >= (int)screenHeight) return;
    if (bankedVbe) {
        unsigned long address = (unsigned long)y * pitch + x;
        unsigned offset;
        unsigned bank = vbeSplit(address, &offset);
        if (!vbeSetBank(bank)) return;
        *(unsigned char far *)MK_FP(vbeWindowSegment, offset) = color;
        return;
    }
    if (planar16) {
        volatile unsigned char far *pixel =
            (volatile unsigned char far *)MK_FP(0xA000, 0);
        outport(0x3C4, 0x0F02);
        outport(0x3CE, 0x0205);
        outport(0x3CE, ((0x80u >> (x & 7)) << 8) | 8);
        latchSink = pixel[(unsigned)y * pitch + x / 8];
        pixel[(unsigned)y * pitch + x / 8] = color & 0x0F;
        outport(0x3CE, 0xFF08);
        return;
    }
    outport(0x3C4, ((1U << (x & 3)) << 8) | 2);
    vram = (unsigned char far *)MK_FP(0xA000,
                                      writePageOffset + (unsigned)(y * pitch + x / 4));
    *vram = color;
}

void Gfx_TestPattern(int mode)
{
    int x, y, width = screenWidth;
    unsigned char far *vram;
    Gfx_Clear(0);
    if (mode == GFX_MODE13) {
        vram = (unsigned char far *)MK_FP(0xA000, 0);
        for (y = 0; y < 200; ++y)
            for (x = 0; x < 320; ++x)
                vram[(unsigned)y * 320 + x] = (unsigned char)((x / 2 + y) & 255);
        for (x = 0; x < 320; ++x) { vram[x] = 15; vram[199UL * 320 + x] = 15; }
        for (y = 0; y < 200; ++y) { vram[(unsigned)y * 320] = 15; vram[(unsigned)y * 320 + 319] = 15; }
        return;
    }
    for (y = 0; y < screenHeight; ++y)
        for (x = 0; x < width; ++x)
            Gfx_Pixel(x, y, (unsigned char)((x / 2 + y) % (planar16 ? 16 : 256)));
    for (x = 0; x < width; ++x) { Gfx_Pixel(x, 0, 15); Gfx_Pixel(x, screenHeight - 1, 15); }
    for (y = 0; y < screenHeight; ++y) { Gfx_Pixel(0, y, 15); Gfx_Pixel(width - 1, y, 15); }
    for (y = screenHeight / 2 - 15; y < screenHeight / 2 + 15; ++y) Gfx_Pixel(width / 2, y, 14);
}

int Gfx_Width(void) { return screenWidth; }
int Gfx_Height(void) { return screenHeight; }
int Gfx_ColorDepth(void) { return colorsPerPixel; }

int Gfx_PageCount(void) { return modeX ? 2 : 1; }

void Gfx_SetWritePage(unsigned page)
{
    if (modeX && page == 1) writePageOffset = planeBytes;
    else writePageOffset = 0;
}

void Gfx_FlipPage(unsigned page)
{
    unsigned offset;
    if (!modeX) return;
    offset = page ? planeBytes : 0;
    outportb(0x3D4, 0x0C); outportb(0x3D5, offset >> 8);
    outportb(0x3D4, 0x0D); outportb(0x3D5, offset & 0xFF);
}

/* Far copy with 32-bit moves, as in VPLAY: rep movsd through the 66h
   prefix (Turbo C's assembler only knows 16-bit). The destination is made
   word-aligned first, so a 16-bit ISA card takes each dword as two word
   writes (the Trident 8900 does words twice as fast as bytes). */
void Gfx_FarCopy(void far *dst, const void far *src, unsigned n)
{
    asm push ds
    asm les di, dst
    asm lds si, src
    asm mov cx, n
    asm cld
    asm jcxz fcDone
    asm test di, 1
    asm jz fcEven
    asm movsb
    asm dec cx
fcEven:
    asm mov dx, cx
    asm shr cx, 1
    asm shr cx, 1
    asm db 0x66
    asm rep movsw
    asm mov cx, dx
    asm and cx, 3
    asm rep movsb
fcDone:
    asm pop ds
}

/* 16-colour planar row: x and width must be multiples of 8 (see
   Gfx_RowAlign). Each group of 8 pixels becomes one byte per colour plane,
   written with VGA write mode 0: 4 byte writes per 8 pixels and no latch
   reads, instead of a read and a write for every pixel. */
/* spreadLo[v]: bit 0 of v's 16-colour index in the low byte, bit 1 in the
   high byte; spreadHi: bits 2 and 3. Shifting two words left once per
   pixel then packs 8 pixels into the 4 plane bytes at once. */
static unsigned spreadLo[256], spreadHi[256];
static unsigned char planeLutReady;
static unsigned char planeBuf[4][92];

static void copyRowPlanar(int x, int y, int width, const unsigned char far *pixels)
{
    unsigned groups = (unsigned)width >> 3, g, k, plane;
    unsigned char far *dst = (unsigned char far *)MK_FP(0xA000,
                                 (unsigned)y * pitch + ((unsigned)x >> 3));
    if (!planeLutReady) {
        for (k = 0; k < 256; ++k) {
            unsigned v = k >= 48 && k <= 63 ? k - 48 :
                         k >= GFX_BUBBLE_BASE ? 15 : 0;
            spreadLo[k] = (v & 1) | ((v & 2) << 7);
            spreadHi[k] = ((v >> 2) & 1) | ((v & 8) << 5);
        }
        planeLutReady = 1;
    }
    if (groups > sizeof(planeBuf[0])) groups = sizeof(planeBuf[0]);
    for (g = 0; g < groups; ++g) {
        register unsigned lo, hi;
        unsigned char v;
#define PACK1 v = *pixels++; lo = (lo << 1) | spreadLo[v]; hi = (hi << 1) | spreadHi[v];
        v = *pixels++; lo = spreadLo[v]; hi = spreadHi[v];
        PACK1 PACK1 PACK1 PACK1 PACK1 PACK1 PACK1
#undef PACK1
        planeBuf[0][g] = (unsigned char)lo; planeBuf[1][g] = (unsigned char)(lo >> 8);
        planeBuf[2][g] = (unsigned char)hi; planeBuf[3][g] = (unsigned char)(hi >> 8);
    }
    /* Port writes are slow on ISA: set the mode once and keep it until
       another drawing path changes it (they all set their own state). */
    if (!planarRowMode) {
        outport(0x3CE, 0x0005);   /* write mode 0 */
        outport(0x3CE, 0x0001);   /* no set/reset */
        outport(0x3CE, 0x0003);   /* replace, no rotate */
        outport(0x3CE, 0xFF08);   /* all bits */
        planarRowMode = 1;
    }
    for (plane = 0; plane < 4; ++plane) {
        outport(0x3C4, ((0x100u << plane)) | 0x02);
        Gfx_FarCopy(dst, (const unsigned char far *)planeBuf[plane], groups);
    }
}

int Gfx_RowAlign(void) { return planar16 ? 8 : 1; }

/* One row, already clipped by the caller: the hot path of composited
   drawing, so banked and mode 13h skip transferRect's general setup. */
void Gfx_CopyRow(int x, int y, int width, const unsigned char far *pixels)
{
    if (bankedVbe) {
        unsigned long address = (unsigned long)y * pitch + x;
        while (width > 0) {
            unsigned offset, chunk;
            unsigned bank = vbeSplit(address, &offset);
            if (!vbeSetBank(bank)) return;
            chunk = (unsigned)width;
            if ((unsigned long)chunk > vbeWindowBytes - offset)
                chunk = (unsigned)(vbeWindowBytes - offset);
            Gfx_FarCopy(MK_FP(vbeWindowSegment, offset), pixels, chunk);
            pixels += chunk; address += chunk; width -= chunk;
        }
        return;
    }
    if (planar16) {
        copyRowPlanar(x, y, width, pixels);
        return;
    }
    if (!modeX && screenWidth == 320) {
        Gfx_FarCopy(MK_FP(0xA000, (unsigned)y * 320 + x), pixels, width);
        return;
    }
    transferRect(x, y, width, 1, pixels, width, 0);
}

void Gfx_CopyRect(int x, int y, int width, int height,
                  const unsigned char far *pixels, unsigned stride)
{
    transferRect(x, y, width, height, pixels, stride, 0);
}

void Gfx_BlitSprite(int x, int y, int width, int height,
                    const unsigned char *pixels, unsigned stride)
{
    transferRect(x, y, width, height,
                 (const unsigned char far *)pixels, stride, 1);
}

void Gfx_BlitSpriteTinted(int x, int y, int width, int height,
                          const unsigned char far *pixels, unsigned stride,
                          unsigned char colorAdd)
{
    spriteColorAdd = planar16 ? 0 : colorAdd;
    transferRect(x, y, width, height, pixels, stride, 1);
    spriteColorAdd = 0;
}

/* Loads one bubble's 7 shade levels: levels 0..4 darken toward the tint
   (rim and shadow), 5..6 blend toward white (glints). Call it during
   vertical retrace to change a bubble's colour without redrawing it. */
void Gfx_SetBubbleRamp(unsigned slot, unsigned char r, unsigned char g,
                       unsigned char b)
{
    unsigned level, channel;
    unsigned char tint[3];
    if (planar16 || slot >= GFX_BUBBLE_SLOTS) return;
    tint[0] = r; tint[1] = g; tint[2] = b;
    outportb(0x3C8, GFX_BUBBLE_BASE + slot * GFX_BUBBLE_SLOT + 1);
    for (level = 0; level < 7; ++level) {
        for (channel = 0; channel < 3; ++channel) {
            unsigned value = tint[channel];
            if (level < 5) value = value * (level + 1) / 5;
            else value = (value * (6 - level) + 63 * (level - 4)) / 2;
            outportb(0x3C9, (unsigned char)value);
        }
    }
}

void Gfx_SetBubblePalette(void)
{
    static const unsigned char tint[6][3] = {
        { 12, 42, 63 }, /* cyan */
        { 24, 20, 63 }, /* blue */
        { 58, 18, 48 }, /* magenta */
        { 18, 54, 28 }, /* green */
        { 63, 38, 10 }, /* amber */
        { 44, 18, 63 }  /* violet */
    };
    unsigned s;
    for (s = 0; s < GFX_BUBBLE_SLOTS; ++s)
        Gfx_SetBubbleRamp(s, tint[s % 6][0], tint[s % 6][1], tint[s % 6][2]);
}
void Gfx_SetTextPalette(const unsigned char rgb[16][3])
{
    unsigned i;
    outportb(0x3C8, planar16 ? 0 : 48);
    for (i = 0; i < 16; ++i) {
        outportb(0x3C9, rgb[i][0]);
        outportb(0x3C9, rgb[i][1]);
        outportb(0x3C9, rgb[i][2]);
    }
    if (planar16) {
        /* 16-colour bubbles are drawn in colour 15: force it to pure white. */
        outportb(0x3C8, 15);
        outportb(0x3C9, 63); outportb(0x3C9, 63); outportb(0x3C9, 63);
    }
}

void Gfx_SetSmoothPalette(const unsigned char rgb[][3], unsigned count)
{
    unsigned i;
    if (planar16) return;
    if (count > GFX_SMOOTH_MAX) count = GFX_SMOOTH_MAX;
    outportb(0x3C8, 64);
    for (i = 0; i < count; ++i) {
        outportb(0x3C9, rgb[i][0]);
        outportb(0x3C9, rgb[i][1]);
        outportb(0x3C9, rgb[i][2]);
    }
}

void Gfx_WaitVsync(void)
{
    unsigned spin = 0;
    while ((inportb(0x3DA) & 8) && ++spin) { }
    spin = 0;
    while (!(inportb(0x3DA) & 8) && ++spin) { }
}
