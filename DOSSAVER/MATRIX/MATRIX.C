/* MATRIX.EXE - "digital rain" screensaver in VGA text mode.
   The 16 text colours are reprogrammed to a ramp of the chosen colour
   (0 black, 1..13 dark to bright, 14 light, 15 the near-white stream
   head); the colours, screen contents and cursor are put back on exit.
   Frames are not tied to the screen refresh: the rain moves in fixed
   steps timed with the PIT (70 a second at 100% speed), so it falls at
   the same speed however fast the PC draws.
   Turbo C++ 3.0, small model, C.
   Usage: MATRIX [-settings | /SETTINGS] [/TEST]
          /TEST runs about 4 seconds, then exits. */
#include <alloc.h>
#include <conio.h>
#include <dos.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_COLS 132
#define MAX_ROWS 60

static unsigned cols, rows;
static unsigned far *vram;

/* Turbo C may drop a bare (void) port read; store it instead. */
unsigned char portSink;

/* ---- Settings: MATRIX's copy of the FIREWORK settings page ---------- */
#include "SETUI.H"

static const char *const modeNames[] = { "Text", "Graphics" };
static const char *const textResNames[] =
    { "Auto (current)", "80x25", "80x50", "132x25", "132x43" };
static const char *const gfxResNames[] = {
    "320x200", "320x240 Mode X", "360x200 Mode X", "400x300 Mode X",
    "640x400", "640x480", "720x400 experimental", "800x600", "1024x768"
};
static const char *const aspectNames[] =
    { "4:3", "16:10", "16:9", "1:1 pixels (exact 9x16)" };
static const char *const speedNames[] =
    { "50%", "75%", "100%", "125%", "150%", "175%", "200%" };
static const unsigned speedPercent[] = { 50, 75, 100, 125, 150, 175, 200 };
static const char *const colorNames[] =
    { "Green", "Cyan", "Blue", "Purple", "Red", "Amber", "White" };
#define COLOR_COUNT 7
static const char *const trailNames[] = { "Short", "Normal", "Long" };
static const char *const densityNames[] = { "Light", "Normal", "Heavy" };
/* Display tab: 0, 1 or 2 (resolution of the chosen mode), 3.
   Other tab: 4..7. See fieldFor() in SETUI.H. */
static const Setting fields[] = {
    {"Display mode", modeNames, CHOICE_COUNT(modeNames)},
    {"Resolution", textResNames, CHOICE_COUNT(textResNames)},
    {"Resolution", gfxResNames, CHOICE_COUNT(gfxResNames)},
    {"Aspect ratio", aspectNames, CHOICE_COUNT(aspectNames)},
    {"Rain speed", speedNames, CHOICE_COUNT(speedNames)},
    {"Rain color", colorNames, CHOICE_COUNT(colorNames)},
    {"Trail length", trailNames, CHOICE_COUNT(trailNames)},
    {"Rain density", densityNames, CHOICE_COUNT(densityNames)}
};
static unsigned values[SETTING_COUNT] =
    { 0, 0, 0, 0, 2, 0, 1, 1, UI_DEFAULTS };
#define SET_MODE     0
#define SET_TEXTRES  1
#define SET_GFXRES   2
#define SET_ASPECT   3
#define SET_SPEED    4
#define SET_COLOR    5
#define SET_TRAIL    6
#define SET_DENSITY  7
/* Brightest trail colour of each (VGA 0..63 per channel). */
static const unsigned char colorBase[COLOR_COUNT][3] = {
    { 11, 58, 17 }, {  8, 52, 58 }, { 14, 30, 63 }, { 44, 20, 63 },
    { 63, 14, 10 }, { 63, 42,  6 }, { 50, 54, 56 }
};
/* ---- Saved state --------------------------------------------------- */
static unsigned char dacIndex[16];      /* DAC entry each text colour uses */
static unsigned char savedRgb[16][3];
static unsigned savedScreen[MAX_COLS * MAX_ROWS];
static unsigned savedCursorPos, savedCursorShape;

/* ---- Rain state ---------------------------------------------------- */
static unsigned char cellChar[MAX_ROWS][MAX_COLS];
static unsigned char cellLevel[MAX_ROWS][MAX_COLS]; /* 0 = gone .. 255 */
static unsigned frame[MAX_COLS * MAX_ROWS];

typedef struct {
    int head;              /* row of the head, -1 = waiting */
    unsigned pos, speed;   /* 8.8 fixed point rows; rows per step */
    unsigned char fade;    /* level lost per step: sets trail length */
    unsigned wait;         /* steps until the next stream starts */
    unsigned char cls;     /* graphics: fade class 0..3 */
} Stream;
static Stream streams[MAX_COLS];

static unsigned long seed = 0x4D545258UL;
static unsigned rnd(void)
{
    seed = seed * 1103515245UL + 12345UL;
    return (unsigned)(seed >> 16) & 0x7FFF;
}

/* Characters that look like code: digits, letters, symbols and Greek /
   maths glyphs of code page 437. */
static const char glyphs[] =
    "0123456789ABCDEFZ:.=*+-<>|\"^~@#$%&!?"
    "\x9B\x9C\x9D\x9E\x9F\xA8\xAB\xAC\xAD\xE0\xE1\xE2\xE3\xE4\xE5\xE6"
    "\xE7\xE8\xE9\xEA\xEB\xEC\xED\xEE\xEF\xF0\xF1\xF2\xF3\xF7\xFB\xFC";
static unsigned char randomGlyph(void)
{
    return (unsigned char)glyphs[rnd() % (sizeof(glyphs) - 1)];
}

/* ---- VGA helpers --------------------------------------------------- */
static void rainRetrace(void)
{
    while (inportb(0x3DA) & 8) ;
    while (!(inportb(0x3DA) & 8)) ;
}

/* Text colour i shows DAC entry ATC[i] (normally 0-5, 20, 7, 56-63). */
static void readAtcMap(void)
{
    unsigned i;
    for (i = 0; i < 16; ++i) {
        portSink = inportb(0x3DA);       /* reset the index/data flip-flop */
        outportb(0x3C0, (unsigned char)i);
        dacIndex[i] = (unsigned char)(inportb(0x3C1) & 0x3F);
    }
    portSink = inportb(0x3DA);
    outportb(0x3C0, 0x20);               /* display back on */
}

static void readDac(unsigned index, unsigned char *rgb)
{
    outportb(0x3C7, (unsigned char)index);
    rgb[0] = inportb(0x3C9);
    rgb[1] = inportb(0x3C9);
    rgb[2] = inportb(0x3C9);
}

static void writeDac(unsigned index, unsigned char r, unsigned char g,
                     unsigned char b)
{
    outportb(0x3C8, (unsigned char)index);
    outportb(0x3C9, r);
    outportb(0x3C9, g);
    outportb(0x3C9, b);
}

/* 1..13: 10% .. 100% of the base colour; 14: halfway to white;
   15: 80% of the way to white (the head). */
static void setRainPalette(unsigned color)
{
    const unsigned char *base = colorBase[color];
    unsigned i, c;
    unsigned char rgb[3];
    rainRetrace();
    writeDac(dacIndex[0], 0, 0, 0);
    for (i = 1; i <= 13; ++i) {
        for (c = 0; c < 3; ++c)
            rgb[c] = (unsigned char)((unsigned)base[c] *
                                     (6 + (i - 1) * 56 / 12) / 62);
        writeDac(dacIndex[i], rgb[0], rgb[1], rgb[2]);
    }
    for (c = 0; c < 3; ++c) rgb[c] = (unsigned char)((base[c] + 63) / 2);
    writeDac(dacIndex[14], rgb[0], rgb[1], rgb[2]);
    for (c = 0; c < 3; ++c) rgb[c] = (unsigned char)((base[c] + 63 * 4) / 5);
    writeDac(dacIndex[15], rgb[0], rgb[1], rgb[2]);
}

/* ---- What this card can show (same method as ..\RESCHANG.CPP) -------- */
static int hasVga;
static unsigned text132x25, text132x43;   /* mode numbers, 0 = none */
static unsigned char gfxOk[9];
static unsigned char vbeBuf[512], vbeMode[256];

static int vbeModeOk(unsigned mode)
{
    struct REGPACK r;
    unsigned far *list;
    if (vbeBuf[0] != 'V' || vbeBuf[1] != 'E') return 0;
    list = *(unsigned far * far *)(vbeBuf + 0x0E);
    for (; *list != 0xFFFFu; ++list)
        if (*list == mode) break;
    if (*list != mode) return 0;
    memset(&r, 0, sizeof(r));
    r.r_ax = 0x4F01; r.r_cx = mode;
    r.r_es = FP_SEG((void far *)vbeMode); r.r_di = FP_OFF((void far *)vbeMode);
    intr(0x10, &r);
    return r.r_ax == 0x004F && (vbeMode[0] & 1);   /* bit 0: supported */
}

static void detectModes(void)
{
    union REGS u;
    struct REGPACK r;
    char oem[48];
    const char far *s;
    unsigned i;
    static const unsigned vesaGfx[4] = { 0x100, 0x101, 0x103, 0x105 };
    u.x.ax = 0x1A00; int86(0x10, &u, &u);
    hasVga = u.h.al == 0x1A;
    memset(vbeBuf, 0, sizeof(vbeBuf));
    memset(&r, 0, sizeof(r));
    r.r_ax = 0x4F00;
    r.r_es = FP_SEG((void far *)vbeBuf); r.r_di = FP_OFF((void far *)vbeBuf);
    intr(0x10, &r);
    if (r.r_ax != 0x004F) vbeBuf[0] = 0;
    oem[0] = 0;
    if (vbeBuf[0] == 'V') {
        s = *(const char far * far *)(vbeBuf + 6);
        for (i = 0; i < sizeof(oem) - 1 && s && s[i]; ++i) oem[i] = s[i];
        oem[i] = 0;
        strupr(oem);
    }
    text132x25 = vbeModeOk(0x109) ? 0x109 : strstr(oem, "TRIDENT") ? 0x53 : 0;
    text132x43 = vbeModeOk(0x10A) ? 0x10A : strstr(oem, "TRIDENT") ? 0x55 : 0;
    /* 320x200 is any VGA; Mode X and 720x400 are VGA register tweaks. */
    for (i = 0; i < 3; ++i) gfxOk[i] = (unsigned char)hasVga;
    gfxOk[3] = (unsigned char)(hasVga && vbeModeOk(0x102)); /* FIREWORK 400x300 */
    gfxOk[6] = (unsigned char)hasVga;
    gfxOk[4] = (unsigned char)vbeModeOk(vesaGfx[0]);
    gfxOk[5] = (unsigned char)vbeModeOk(vesaGfx[1]);
    gfxOk[7] = (unsigned char)vbeModeOk(vesaGfx[2]);
    gfxOk[8] = (unsigned char)vbeModeOk(vesaGfx[3]);
}

static int choiceAvailable(unsigned field, unsigned value)
{
    if (field == SET_TEXTRES)
        return value < 2 || (value == 2 && hasVga) ||
               (value == 3 && text132x25) || (value == 4 && text132x43);
    if (field == SET_GFXRES) return gfxOk[value];
    return 1;
}
/* The DOS screen as it was, at its own size; put back on exit. */
static unsigned origCols, origRows, origMode;
static int modeChanged;

static void readGeometry(void)
{
    unsigned char far *bios = (unsigned char far *)MK_FP(0x40, 0);
    cols = *(unsigned far *)(bios + 0x4A);
    rows = bios[0x84] + 1;
    if (rows < 25 || rows > MAX_ROWS) rows = 25;
    if (cols > MAX_COLS) cols = MAX_COLS;
    vram = (unsigned far *)MK_FP(0xB800, *(unsigned far *)(bios + 0x4E));
}

static void saveState(void)
{
    union REGS r;
    unsigned char far *bios = (unsigned char far *)MK_FP(0x40, 0);
    readGeometry();
    origCols = cols; origRows = rows; origMode = bios[0x49];
    _fmemcpy((void far *)savedScreen, vram, cols * rows * 2);
    r.h.ah = 3; r.h.bh = bios[0x62];
    int86(0x10, &r, &r);
    savedCursorPos = r.x.dx;
    savedCursorShape = r.x.cx;
}

/* Sets the chosen text mode (Auto keeps the current one). Returns 0 if
   the card does not have it. */
static int setTextMode(unsigned choice)
{
    union REGS r;
    if (choice == 0) return 1;
    if (choice == 1 || choice == 2) {
        r.x.ax = 0x0003; int86(0x10, &r, &r);
        if (choice == 2) {                 /* 8x8 font: 50 rows */
            r.x.ax = 0x1112; r.h.bl = 0; int86(0x10, &r, &r);
        }
    } else {                               /* 132 columns: VESA or Trident */
        unsigned mode = choice == 3 ? text132x25 : text132x43;
        if (!mode) return 0;
        if (mode >= 0x100) {
            r.x.ax = 0x4F02; r.x.bx = mode; int86(0x10, &r, &r);
            if (r.x.ax != 0x004F) return 0;
        } else {
            r.x.ax = mode; int86(0x10, &r, &r);
        }
        if (*(unsigned far *)MK_FP(0x40, 0x4A) != 132) {
            modeChanged = 1;               /* put the old mode back */
            return 0;
        }
    }
    modeChanged = 1;
    return 1;
}

/* Reads which DAC entries the text colours use and saves them. */
static void savePalette(void)
{
    unsigned i;
    readAtcMap();
    for (i = 0; i < 16; ++i) readDac(dacIndex[i], savedRgb[i]);
}

static void restoreState(void)
{
    union REGS r;
    unsigned i;
    unsigned char far *bios = (unsigned char far *)MK_FP(0x40, 0);
    if (modeChanged) {
        /* Back to the original mode (this reloads its colours too). */
        r.x.ax = origMode & 0x7F; int86(0x10, &r, &r);
        if (origRows > 25) {               /* 43/50-line: 8x8 font */
            r.x.ax = 0x1112; r.h.bl = 0; int86(0x10, &r, &r);
        }
        readGeometry();
    } else {
        rainRetrace();
        for (i = 0; i < 16; ++i)
            writeDac(dacIndex[i], savedRgb[i][0], savedRgb[i][1], savedRgb[i][2]);
    }
    if (cols == origCols && rows == origRows)
        _fmemcpy(vram, (void far *)savedScreen, cols * rows * 2);
    r.h.ah = 1; r.x.cx = savedCursorShape;
    int86(0x10, &r, &r);
    r.h.ah = 2; r.h.bh = bios[0x62]; r.x.dx = savedCursorPos;
    int86(0x10, &r, &r);
}
static void hideCursor(void)
{
    union REGS r;
    r.h.ah = 1; r.x.cx = 0x2000;
    int86(0x10, &r, &r);
}

/* ---- PIT timing -----------------------------------------------------
   BIOS runs PIT channel 0 in mode 3: the count runs down by 2 from 65536
   twice per 55 ms tick, so 65536 counts = 27.5 ms (2383 per ms). Frames
   are far shorter than that, so one wrap per sample at most. */
#define PIT_PER_SECOND 2383000UL
static unsigned pitLast;

static unsigned readPit(void)
{
    unsigned lo, hi;
    disable();
    outportb(0x43, 0x00);                /* latch channel 0 */
    lo = inportb(0x40);
    hi = inportb(0x40);
    enable();
    return lo | (hi << 8);
}

static unsigned pitElapsed(void)
{
    unsigned now = readPit(), d;
    d = now <= pitLast ? pitLast - now : (unsigned)(pitLast + (65536UL - now));
    pitLast = now;
    return d;
}

/* ---- Rain ------------------------------------------------------------ */
/* ---- Palette fading (256-colour graphics) -----------------------------
   A trail character is drawn once, in a palette entry kept for "left by
   a head of fade class k during time slot j"; each frame those 240
   entries are set to the brightness their age gives, so the trails fade
   without redrawing. 4 classes x 60 slots = DAC 16..255. A slot is used
   again only after every character in it has faded out (and been erased
   once, at level 0). */
#define FADE_SLOTS 60
static int graphics;
static unsigned char classFade[4], classGroup[4];  /* level/step; steps/slot */
static unsigned char far *cellSlot;                 /* rows*cols, DAC index */
static unsigned long stepNo;

static int setupFade(void)
{
    static const unsigned char baseFade[4] = { 4, 6, 9, 12 };
    static const unsigned char trailScale[3] = { 16, 10, 6 };
    unsigned k, f, life;
    for (k = 0; k < 4; ++k) {
        f = baseFade[k] * trailScale[values[SET_TRAIL]] / 10;
        if (!f) f = 1;
        life = (255 + f - 1) / f;
        classFade[k] = (unsigned char)f;
        /* FADE_SLOTS slots must cover the life plus one slot. */
        classGroup[k] = (unsigned char)((life + FADE_SLOTS - 2) / (FADE_SLOTS - 1));
    }
    cellSlot = (unsigned char far *)farcalloc((unsigned long)rows * cols, 1);
    return cellSlot != 0;
}

/* Brightness level 0..255 as a colour: the text ramp, made smooth. */
static void levelRgb(unsigned v, unsigned char *rgb)
{
    const unsigned char *base = colorBase[values[SET_COLOR]];
    unsigned c;
    for (c = 0; c < 3; ++c)
        rgb[c] = !v ? 0 : v > 240 ? (unsigned char)((base[c] + 63) / 2) :
                 (unsigned char)((unsigned)base[c] * (6 + v * 56 / 241) / 62);
}

static void updateFadePalette(void)
{
    unsigned k, j, cur, g, age;
    unsigned char rgb[3];
    int v;
    outportb(0x3C8, 16);
    for (k = 0; k < 4; ++k) {
        g = classGroup[k];
        cur = (unsigned)((stepNo / g) % FADE_SLOTS);
        for (j = 0; j < FADE_SLOTS; ++j) {
            age = ((cur + FADE_SLOTS - j) % FADE_SLOTS) * g + (unsigned)(stepNo % g);
            v = 255 - (int)(age * classFade[k]);
            levelRgb(v > 0 ? v : 0, rgb);
            outportb(0x3C9, rgb[0]); outportb(0x3C9, rgb[1]); outportb(0x3C9, rgb[2]);
        }
    }
}

static void startStream(Stream *s)
{
    static const unsigned char trailScale[3] = { 16, 10, 6 };
    unsigned f;
    s->head = 0;
    s->pos = 0;
    s->speed = 40 + rnd() % 150;          /* 0.16 .. 0.74 rows a step */
    /* Trail length: Short fades 1.6x faster, Long 0.6x. */
    f = (3 + rnd() % 10) * trailScale[values[SET_TRAIL]] / 10;
    s->fade = (unsigned char)(f ? f : 1);
    if (graphics) {
        s->cls = (unsigned char)(rnd() % 4);
        s->fade = classFade[s->cls];
    }
}

static void initRain(void)
{
    unsigned x, y;
    for (y = 0; y < rows; ++y)
        for (x = 0; x < cols; ++x) {
            cellChar[y][x] = randomGlyph();
            cellLevel[y][x] = 0;
        }
    for (x = 0; x < cols; ++x) {
        streams[x].head = -1;
        streams[x].wait = rnd() % 140;    /* staggered start, ~2 s */
        if (values[SET_DENSITY] == 2) streams[x].wait /= 3;
    }
}

/* One step of the rain (1/70 s at 100% speed). */
static void stepRain(void)
{
    unsigned x, y, n;
    for (x = 0; x < cols; ++x) {
        Stream *s = &streams[x];
        unsigned char fade = s->head >= 0 ? s->fade : 6;
        /* Trail fades (graphics: each cell at its own class's rate, so it
           reaches 0 with its palette entry). */
        if (graphics) {
            unsigned char far *slot = cellSlot + x;
            for (y = 0; y < rows; ++y, slot += cols) {
                unsigned char v = cellLevel[y][x];
                if (!v) continue;
                fade = *slot >= 16 ? classFade[(*slot - 16) / FADE_SLOTS] : 6;
                cellLevel[y][x] = v > fade ? (unsigned char)(v - fade) : 0;
            }
        } else
        for (y = 0; y < rows; ++y) {
            unsigned char v = cellLevel[y][x];
            cellLevel[y][x] = v > fade ? (unsigned char)(v - fade) : 0;
        }
        if (s->head < 0) {
            if (s->wait) --s->wait;
            else startStream(s);
            continue;
        }
        /* Head moves down; each new row gets a fresh character. */
        s->pos += s->speed;
        while ((int)(s->pos >> 8) > s->head) {
            /* The head leaves this cell: it becomes trail, in the palette
               entry of this class and time slot. */
            if (graphics && s->head < (int)rows)
                cellSlot[(unsigned)s->head * cols + x] = (unsigned char)(16 +
                    s->cls * FADE_SLOTS + (stepNo / classGroup[s->cls]) % FADE_SLOTS);
            ++s->head;
            if (s->head >= (int)rows) break;
            cellChar[s->head][x] = randomGlyph();
            cellLevel[s->head][x] = 255;
        }
        if (s->head < (int)rows) cellLevel[s->head][x] = 255;
        else {
            s->head = -1;
            /* Density: pause before the column's next stream. */
            s->wait = rnd() % (values[SET_DENSITY] == 0 ? 220 :
                               values[SET_DENSITY] == 1 ? 90 : 25);
        }
    }
    /* Characters already drawn stay as they are until they fade to black
       (no changes in the trails: fewer cells to redraw, more FPS). */
    ++stepNo;
}

static void renderFrame(void)
{
    unsigned x, y;
    unsigned *out = frame;
    for (y = 0; y < rows; ++y)
        for (x = 0; x < cols; ++x) {
            unsigned char v = cellLevel[y][x];
            unsigned attr;
            if (!v) { *out++ = 0x0020; continue; }
            if ((int)y == streams[x].head) attr = 15;
            else if (v > 240) attr = 14;
            else attr = 1 + (unsigned)v * 13 / 241;   /* 1 .. 13 */
            *out++ = (attr << 8) | cellChar[y][x];
        }
}

/* ---- Graphics rain (modes from GFX.C, Bubbles' tested code) ---------- */
#include "GFX.H"
static const int gfxModeOf[9] = {
    GFX_MODE13, GFX_MODEX320, GFX_MODEX360, GFX_MODEX400, GFX_MODE640_256,
    GFX_VBE480, GFX_MODE720_256, GFX_VBE600, GFX_VBE768
};
static unsigned cellW, cellH, originX, originY;
/* The 9x16 font shown in text mode (as Bubbles' TEXTCAP.C reads it). */
static unsigned char far *textFont;      /* 256 * 16 bytes, farmalloc */
static int lineGraphics;                /* 9th column copies the 8th, C0..DF */
/* Each glyph scaled to the cell: one bit mask per row (bit 15 = left). */
static unsigned far *glyphMask;
static unsigned char cellBuf[16 * 16];

/* Reads the font the card shows from VGA plane 2 (text mode, 16-line
   font); else the BIOS ROM 8x16 font. Registers are left changed: the
   graphics mode set that follows resets them all. */
static void captureTextFont(void)
{
    static const unsigned mapOffset[8] = {
        0x0000, 0x4000, 0x8000, 0xC000, 0x2000, 0x6000, 0xA000, 0xE000
    };
    unsigned char far *bios = (unsigned char far *)MK_FP(0x40, 0);
    unsigned char far *plane = (unsigned char far *)MK_FP(0xA000, 0);
    unsigned char sel, mem;
    unsigned ch, row, base;
    struct REGPACK r;
    textFont = (unsigned char far *)farmalloc(256UL * 16);
    if (!textFont) return;
    inportb(0x3DA);
    outportb(0x3C0, 0x30);                   /* mode control, display on */
    lineGraphics = (inportb(0x3C1) & 4) != 0;
    inportb(0x3DA);
    if (bios[0x85] == 16 && bios[0x49] <= 3) {
        outportb(0x3C4, 3); sel = inportb(0x3C5);
        outportb(0x3C4, 4); mem = inportb(0x3C5);
        base = mapOffset[((sel >> 2) & 3) | ((sel >> 3) & 4)];  /* map A */
        outport(0x3C4, 0x0100);
        outport(0x3C4, 0x0402);
        outport(0x3C4, (((mem & 0xF0) | 0x06) << 8) | 4);
        outport(0x3C4, 0x0300);
        outport(0x3CE, 0x0204);                  /* read plane 2 */
        outport(0x3CE, 0x0005);
        outport(0x3CE, 0x0406);                  /* A000 64K window */
        for (ch = 0; ch < 256; ++ch)
            for (row = 0; row < 16; ++row)
                textFont[ch * 16 + row] = plane[base + ch * 32 + row];
        return;
    }
    memset(&r, 0, sizeof(r));
    r.r_ax = 0x1130; r.r_bx = 0x0600;
    intr(0x10, &r);
    _fmemcpy(textFont, MK_FP(r.r_es, r.r_bp), 256 * 16);
    lineGraphics = 1;
}

/* Is pixel (x 0..8, y 0..15) of the 9x16 glyph lit? */
static int fontPixel(unsigned ch, unsigned x, unsigned y)
{
    unsigned char bits = textFont[ch * 16 + y];
    if (x == 8) return lineGraphics && ch >= 0xC0 && ch <= 0xDF && (bits & 1);
    return (bits >> (7 - x)) & 1;
}

/* Grid for the screen. The cell keeps the 9x16 glyph's shape as it looks
   in 720x400 text on a 4:3 CRT; the aspect setting says what screen this
   graphics mode is shown on. Height scales with the screen (16 at 400). */
static void setupGrid(void)
{
    static const unsigned aw[4] = { 4, 16, 16, 1 }, ah[4] = { 3, 10, 9, 1 };
    unsigned w = Gfx_Width(), h = Gfx_Height(), a = values[SET_ASPECT];
    unsigned ch, y, x, sy, sx, m;
    unsigned long t;
    cellH = h >= 400 ? 16 : 12;
    /* width = 9/16 * height * (text pixel shape 4*400/(3*720)) / (this
       mode's pixel shape aw*h/(ah*w)) */
    t = 9UL * cellH * ah[a] * w * 100 / (16UL * aw[a] * h);  /* x100 */
    cellW = (unsigned)((t * 7407UL + 500000UL) / 1000000UL);
    if (a == 3) { cellW = 9; cellH = 16; }   /* 1:1: the font unchanged */
    if (cellW < 3) cellW = 3;
    if (cellW > 16) cellW = 16;
    cols = w / cellW; rows = h / cellH;
    if (cols > MAX_COLS) cols = MAX_COLS;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    originX = (w - cols * cellW) / 2;
    originY = (h - rows * cellH) / 2;
    /* Scale every glyph once, sampling the font pixel at each cell
       pixel's centre. */
    if (!textFont) return;
    glyphMask = (unsigned far *)farmalloc(256UL * 16 * sizeof(unsigned));
    for (ch = 0; glyphMask && ch < 256; ++ch)
        for (y = 0; y < cellH; ++y) {
            sy = (y * 2 + 1) * 16 / (cellH * 2);
            m = 0;
            for (x = 0; x < cellW; ++x) {
                sx = (x * 2 + 1) * 9 / (cellW * 2);
                if (fontPixel(ch, sx, sy)) m |= 0x8000u >> x;
            }
            glyphMask[ch * 16 + y] = m;
        }
    for (a = 0; a < 16; ++a) dacIndex[a] = (unsigned char)a;
    for (a = 0; a < cols * rows; ++a) frame[a] = 0x0020;  /* = shown */
}

static void drawCell(unsigned x, unsigned y, unsigned cell)
{
    unsigned char attr = (unsigned char)(cell >> 8), *p = cellBuf;
    const unsigned far *g = glyphMask + (cell & 0xFF) * 16;
    unsigned r, c;
    for (r = 0; r < cellH; ++r) {
        unsigned bits = attr ? g[r] : 0;
        for (c = 0; c < cellW; ++c, bits <<= 1) *p++ = bits & 0x8000u ? attr : 0;
    }
    Gfx_CopyRect(originX + x * cellW, originY + y * cellH, cellW, cellH,
                 (const unsigned char far *)cellBuf, cellW);
}
/* Like renderFrame, but draws only the cells that changed (frame[] holds
   what is on screen). */
static void drawGraphics(void)
{
    unsigned x, y, i = 0;
    for (y = 0; y < rows; ++y)
        for (x = 0; x < cols; ++x, ++i) {
            unsigned char v = cellLevel[y][x];
            unsigned cell, attr;
            if (!v) cell = 0x0020;
            else {
                attr = (int)y == streams[x].head ? 15 : cellSlot[i];
                cell = (attr << 8) | cellChar[y][x];
            }
            if (cell != frame[i]) { frame[i] = cell; drawCell(x, y, cell); }
        }
}

/* /TEST: frames drawn and BIOS ticks (18.2 a second) taken. */
static unsigned long testFrames, testTicks;

static void runRain(int test)
{
    unsigned long acc = 0, testSteps = 0;
    /* PIT counts per rain step: 70 steps a second at 100%. */
    unsigned long stepCounts = PIT_PER_SECOND * 100UL /
                               (70UL * speedPercent[values[SET_SPEED]]);
    if (!graphics) hideCursor();
    initRain();
    setRainPalette(values[SET_COLOR]);
    while (kbhit()) getch();
    pitLast = readPit();
    testTicks = *(volatile unsigned long far *)MK_FP(0x40, 0x6C);
    for (;;) {
        unsigned steps = 0;
        if (test ? testSteps >= 280 : kbhit()) break;
        acc += pitElapsed();
        while (acc >= stepCounts && steps < 8) {
            acc -= stepCounts;
            stepRain();
            ++steps;
            ++testSteps;
        }
        if (acc > stepCounts * 8) acc = 0;     /* far behind: catch up */
        if (steps) ++testFrames;
        if (steps && graphics) { updateFadePalette(); drawGraphics(); }
        else if (steps) {
            renderFrame();
            _fmemcpy(vram, (void far *)frame, cols * rows * 2);
        }
    }
    testTicks = *(volatile unsigned long far *)MK_FP(0x40, 0x6C) - testTicks;
    while (kbhit()) getch();
}

int main(int argc, char **argv)
{
    int test = 0, settings = 0, i;
    SettingsPaths paths;
    unsigned char far *bios = (unsigned char far *)MK_FP(0x40, 0);
    for (i = 1; i < argc; ++i) {
        if (!stricmp(argv[i], "/TEST")) test = 1;
        else if (!stricmp(argv[i], "/SETTINGS") || !stricmp(argv[i], "-settings"))
            settings = 1;
        else {
            cputs("Usage: MATRIX [-settings | /SETTINGS] [/TEST]\r\n");
            return 1;
        }
    }
    /* Mode 2/3, or an SVGA text mode such as 132 columns. */
    if (bios[0x49] != 3 && bios[0x49] != 2 && bios[0x49] < 0x14) {
        cputs("MATRIX needs a colour text mode (mode 3).\r\n");
        return 1;
    }
    detectModes();
    settingAvailable = choiceAvailable;
    settingsPaths(&paths, argv[0], "MATRIX");
    loadSettings(&paths, fields, values);
    if (settings) return editSettings("MATRIX", &paths, fields, values);
    seed ^= *(unsigned long far *)(bios + 0x6C);
    saveState();
    if (values[SET_MODE]) {
        modeChanged = 1;                   /* the text mode is set back */
        captureTextFont();
        if (!gfxOk[values[SET_GFXRES]] || !Gfx_Enter(gfxModeOf[values[SET_GFXRES]])) {
            restoreState();
            cputs("This VGA card has no ");
            cputs(gfxResNames[values[SET_GFXRES]]);
            cputs(" mode. Choose another in MATRIX -settings.\r\n");
            return 1;
        }
        graphics = 1;
        setupGrid();
        if (glyphMask && !setupFade()) glyphMask = 0;
        if (!glyphMask) { restoreState(); cputs("Not enough memory.\r\n"); return 1; }
    } else {
        if (!setTextMode(values[SET_TEXTRES])) {
            restoreState();
            cputs("This VGA card has no ");
            cputs(textResNames[values[SET_TEXTRES]]);
            cputs(" text mode. Choose another in MATRIX -settings.\r\n");
            return 1;
        }
        readGeometry();
        savePalette();
    }
    runRain(test);
    restoreState();
    if (test && testTicks)
        printf("%lu frames in %lu ticks: %lu.%lu FPS\n", testFrames, testTicks,
               testFrames * 182 / testTicks / 10, testFrames * 182 / testTicks % 10);
    return 0;
}
