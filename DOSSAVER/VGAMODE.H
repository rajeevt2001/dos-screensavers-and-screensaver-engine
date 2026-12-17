#ifndef VGAMODE_H
#define VGAMODE_H

/* Shared VGA and banked VBE mode setup for DIWALI and ASPECT. */
#include <conio.h>
#include <dos.h>
#include <mem.h>

#define MAX_REGIONS 512
#define NO_MODE 0xFFFFu
#define VBE_PLANAR_800 0x102
#define MODEX_400 10

typedef struct {
    unsigned width, height, videoHeight;
} Preset;

/* Indexed by the number key. videoHeight is the full-height base mode. */
static const Preset presets[10] = {
    {512, 384, 384}, {320, 200, 200}, {320, 240, 240},
    {320, 180, 200}, {400, 300, 300}, {400, 225, 300},
    {640, 400, 400}, {640, 480, 480}, {800, 600, 600},
    {512, 288, 384}
};

static unsigned displayWidth, displayHeight, displayPitch;
static unsigned bankStep, bankWindowNumber;
static unsigned long windowBytes;
static int activeRegion, planar, banked, vgaCompatible;
static unsigned char far *vga;
static unsigned vbeVersion, vbeModes[10];
static unsigned char vbeInfo[512], modeInfo[256];

static void setMode(unsigned mode)
{
    union REGS regs;
    regs.x.ax = mode;
    int86(0x10, &regs, &regs);
}

static unsigned vbeCall(unsigned ax, unsigned bx, unsigned cx, unsigned dx,
                        void far *buffer)
{
    union REGS regs;
    struct SREGS segs;
    segread(&segs);
    regs.x.ax = ax;
    regs.x.bx = bx;
    regs.x.cx = cx;
    regs.x.dx = dx;
    regs.x.di = FP_OFF(buffer);
    segs.es = FP_SEG(buffer);
    int86x(0x10, &regs, &regs, &segs);
    return regs.x.ax;
}

static unsigned readWord(const unsigned char *bytes)
{
    return bytes[0] | ((unsigned)bytes[1] << 8);
}

static int queryMode(unsigned mode)
{
    memset(modeInfo, 0, sizeof(modeInfo));
    return vbeCall(0x4F01, 0, mode, 0, modeInfo) == 0x004F;
}

static void findVbeModes(void)
{
    unsigned i, mode;
    const unsigned far *list;
    for (i = 0; i < 10; ++i)
        vbeModes[i] = NO_MODE;
    memcpy(vbeInfo, "VBE2", 4);
    if (vbeCall(0x4F00, 0, 0, 0, vbeInfo) != 0x004F ||
        memcmp(vbeInfo, "VESA", 4) != 0)
        return;
    vbeVersion = readWord(vbeInfo + 4);
    if (!readWord(vbeInfo + 14) && !readWord(vbeInfo + 16))
        return;
    list = MK_FP(readWord(vbeInfo + 16), readWord(vbeInfo + 14));
    while ((mode = *list++) != NO_MODE) {
        if (mode < 0x100 || !queryMode(mode) ||
            (readWord(modeInfo) & 0x59) != 0x19 || modeInfo[24] != 1 ||
            modeInfo[25] != 8 || modeInfo[27] != 4)
            continue;
        for (i = 0; i < 10; ++i) {
            if (vbeModes[i] == NO_MODE && presets[i].width == readWord(modeInfo + 18)
                && presets[i].videoHeight == readWord(modeInfo + 20))
                vbeModes[i] = mode;
        }
    }
}

static int setVbeMode(unsigned mode, unsigned *pitch)
{
    unsigned granularity, size, segment, stride, bankWindow, attributes;
    unsigned long step;
    union REGS regs;
    if (mode == NO_MODE || !queryMode(mode))
        return 0;
    attributes = readWord(modeInfo);
    stride = readWord(modeInfo + 16);
    granularity = readWord(modeInfo + 4);
    size = readWord(modeInfo + 6);
    bankWindow = (modeInfo[2] & 5) == 5 ? 0 : 1;
    segment = readWord(modeInfo + 8 + 2 * bankWindow);
    if ((modeInfo[2 + bankWindow] & 5) != 5 || !segment || !granularity ||
        size < granularity || size > 64 || stride < readWord(modeInfo + 18) ||
        ((attributes & 0x20) && vbeVersion < 0x0200))
        return 0;
    /* Each region starts at a bank boundary and fits in the writable window. */
    step = 1024UL * (size / granularity) * granularity;
    if ((unsigned long)stride * readWord(modeInfo + 20) > step * MAX_REGIONS)
        return 0;
    regs.x.ax = 0x4F02;
    regs.x.bx = mode;
    int86(0x10, &regs, &regs);
    if (regs.x.ax != 0x004F)
        return 0;
    *pitch = stride;
    bankStep = size / granularity;
    windowBytes = step;
    bankWindowNumber = bankWindow;
    banked = 1;
    planar = 0;
    vgaCompatible = !(attributes & 0x20);
    vga = MK_FP(segment, 0);
    return 1;
}

static unsigned readCrtc(unsigned index)
{
    outportb(0x3D4, index);
    return inportb(0x3D5);
}

static void setVgaMode(int modeX)
{
    /* Mode X timings from Abrash, based on John Bridges' public-domain setup. */
    static const unsigned crtc[] = {
        0xD006, 0x3E07, 0x4109, 0xEA10, 0xAC11,
        0xDF12, 0x0014, 0xE715, 0x0616, 0xE317
    };
    unsigned i;
    setMode(0x13);
    banked = 0;
    planar = modeX;
    vgaCompatible = 1;
    vga = MK_FP(0xA000, 0);
    if (!modeX)
        return;
    outport(0x3C4, 0x0604);
    outport(0x3C4, 0x0100);
    outportb(0x3C2, 0xE3);
    outport(0x3C4, 0x0300);
    outport(0x3D4, ((readCrtc(0x11) & 0x7F) << 8) | 0x11);
    for (i = 0; i < sizeof(crtc) / sizeof(crtc[0]); ++i)
        outport(0x3D4, crtc[i]);
    outport(0x3C4, 0x0F02);
    _fmemset(vga, 0, 80u * 240u);
}

static int cropVgaHeight(unsigned oldHeight, unsigned newHeight)
{
    unsigned protection, overflow, oldEnd, newEnd, newOverflow, scanlines;
    if (!vgaCompatible)
        return 0;
    overflow = readCrtc(7);
    oldEnd = readCrtc(0x12);
    scanlines = 1 + oldEnd + ((overflow & 2) << 7) + ((overflow & 0x40) << 3);
    if (scanlines != oldHeight && scanlines != 2 * oldHeight)
        return 0;

    /* Shorten the active picture while keeping the original sync timing. */
    newEnd = newHeight * (scanlines / oldHeight) - 1;
    newOverflow = (overflow & ~0x42) | ((newEnd >> 7) & 2) | ((newEnd >> 3) & 0x40);
    protection = readCrtc(0x11);
    outport(0x3D4, ((protection & 0x7F) << 8) | 0x11);
    outport(0x3D4, (newOverflow << 8) | 7);
    outport(0x3D4, ((newEnd & 0xFF) << 8) | 0x12);
    if (readCrtc(0x12) != (newEnd & 0xFF) || readCrtc(7) != newOverflow) {
        outport(0x3D4, (overflow << 8) | 7);
        outport(0x3D4, (oldEnd << 8) | 0x12);
        outport(0x3D4, (protection << 8) | 0x11);
        return 0;
    }
    outport(0x3D4, (protection << 8) | 0x11);
    return 1;
}

static void writePalette(unsigned start, unsigned count, unsigned char *entries)
{
    unsigned i;
    if (!vgaCompatible && vbeCall(0x4F09, 0, count, start, entries) == 0x004F)
        return;
    outportb(0x3C8, start);
    for (i = 0; i < count; ++i, entries += 4) {
        outportb(0x3C9, entries[2]);
        outportb(0x3C9, entries[1]);
        outportb(0x3C9, entries[0]);
    }
}

static int waitRetrace(void)
{
    unsigned tick = peek(0x40, 0x6C);
    /* Some VBE modes do not expose VGA retrace status. */
    while (inportb(0x3DA) & 8)
        if (peek(0x40, 0x6C) != tick)
            return 0;
    while (!(inportb(0x3DA) & 8))
        if (peek(0x40, 0x6C) != tick)
            return 0;
    return 1;
}

/* Returns -1 if the BIOS changed modes but the scanout cannot be reused. */
static int openModeX400(void)
{
    unsigned i, overflow, lines, maxScan, clocking;
    if (!queryMode(VBE_PLANAR_800) || (readWord(modeInfo) & 0x79) != 0x19 ||
        (modeInfo[2] & 7) != 7 || readWord(modeInfo + 6) != 64 ||
        readWord(modeInfo + 8) != 0xA000 || readWord(modeInfo + 16) != 100 ||
        readWord(modeInfo + 18) != 800 || readWord(modeInfo + 20) != 600 ||
        modeInfo[24] != 4 || modeInfo[25] != 4 || modeInfo[27] != 3)
        return 0;
    if (vbeCall(0x4F02, VBE_PLANAR_800, 0, 0, modeInfo) != 0x004F)
        return 0;

    /* Keep the BIOS clock, active area, blanking, sync and frame totals.
       This conversion requires a conventional VGA planar scanout. */
    if (!(inportb(0x3CC) & 1))
        return -1;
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
        return -1;

    outport(0x3C4, (clocking | 0x20) * 256 + 1);
    outport(0x3D4, (maxScan | 1) * 256 + 9);  /* Repeat each stored row. */
    outport(0x3CE, 0x4005);  /* 256-color shift, read/write mode zero. */
    inportb(0x3DA);
    for (i = 0; i < 16; ++i) {
        outportb(0x3C0, i);
        outportb(0x3C0, i);
    }
    outportb(0x3C0, 0x10);
    outportb(0x3C0, 0x41);  /* Enable the 8-bit DAC index. */
    outportb(0x3C0, 0x12);
    outportb(0x3C0, 0x0F);
    outportb(0x3C0, 0x13);
    outportb(0x3C0, 0);
    outportb(0x3C0, 0x14);
    outportb(0x3C0, 0);
    outportb(0x3C0, 0x20);
    planar = 1;
    banked = 0;
    vgaCompatible = 1;
    vga = MK_FP(0xA000, 0);
    displayWidth = 400;
    displayHeight = 300;
    displayPitch = 100;
    activeRegion = -1;
    outport(0x3C4, 0x0F02);
    _fmemset(vga, 0, displayPitch * displayHeight);
    return 1;
}

static int openDisplay(unsigned key)
{
    const Preset *preset = &presets[key];
    unsigned videoWidth = preset->width, videoHeight = preset->videoHeight;
    unsigned pitch = 320;
    if (key == 1 || key == 3) {
        setVgaMode(0);
    } else if (!setVbeMode(vbeModes[key], &pitch)) {
        if (key == 2) {
            setVgaMode(1);
            pitch = 80;
        } else if (key == 0 || key == 4 || key == 5 || key == 9) {
            if (setVbeMode(vbeModes[7], &pitch)) {
                videoWidth = 640;
                videoHeight = 480;
            } else if (setVbeMode(vbeModes[8], &pitch)) {
                videoWidth = 800;
                videoHeight = 600;
            } else {
                return 0;
            }
        } else {
            return 0;
        }
    }
    if (preset->height < videoHeight && videoWidth == preset->width &&
        cropVgaHeight(videoHeight, preset->height))
        videoHeight = preset->height;
    displayWidth = videoWidth;
    displayHeight = videoHeight;
    displayPitch = pitch;
    activeRegion = -1;
    return 1;
}

/* Positive means the requested mode is active, negative means restored. */
static int openSaverDisplay(unsigned key, unsigned *current)
{
    int result;
    if (key == MODEX_400 && *current == key)
        return 0;
    result = key == MODEX_400 ? openModeX400() : openDisplay(key);
    if (result > 0)
        *current = key;
    else if (result < 0) {
        if (*current == NO_MODE) {
            setMode(3);
            return 0;
        }
        if (!openDisplay(*current)) {
            openDisplay(1);
            *current = 1;
        }
    }
    return result;
}

static void unblankModeX400(void)
{
    outportb(0x3C4, 1);
    outport(0x3C4, ((inportb(0x3C5) & 0xDFu) << 8) | 1);
}

static void selectRegion(unsigned region)
{
    union REGS regs;
    if (region == activeRegion)
        return;
    if (planar)
        outport(0x3C4, (0x100 << region) | 2);
    if (banked) {
        regs.x.ax = 0x4F05;
        regs.x.bx = bankWindowNumber;
        regs.x.dx = region * bankStep;
        int86(0x10, &regs, &regs);
    }
    activeRegion = region;
}

/* Copy a horizontal span of packed source pixels into an unchained row. */
static void writePlanarSpan(unsigned rowOffset, unsigned left, unsigned right,
                            const unsigned char *pixels)
{
    unsigned plane, x;
    for (plane = 0; plane < 4; ++plane) {
        x = left + ((plane - left) & 3);
        if (x >= right)
            continue;
        selectRegion(plane);
        for (; x < right; x += 4)
            vga[rowOffset + (x >> 2)] = pixels[x];
    }
}

#endif
