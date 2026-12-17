/* Build with Turbo C: TCC -ms -O -IMATRIX -eFIREWORK.EXE FIREWORK.C MATRIX\GFX.C */
#include <alloc.h>
#include <stdio.h>
#include "VGAMODE.H"
#include "SAVECFG.H"
#include "GFX.H"        /* MATRIX\GFX.C: the 9 resolutions of the Matrix saver */

#define FP 32
#define SHELLS 6
#define SPARKS 64
#define TRAIL 8
#define SHADES 24
#define GOLD 1
#define BASE_SOURCE_WIDTH 320
#define MAX_WIDTH 1024
#define MAX_ROWS 768
#define TILE_WIDTH 16
#define MAX_TILES (MAX_WIDTH / TILE_WIDTH)
#define SUBPIXEL 16
#define FULL_COVERAGE 0x0FFFu
/* A one-pixel spark can overlap six output rows at 180 -> 768. */
#define MAX_RUNS (6 * SHELLS * (3 * SPARKS + TRAIL + 5))
#define FRAME_PHASE 8
#define NORMAL_SPEED 4
#define MIN_SPEED 2

typedef struct {
    unsigned char dirty[MAX_TILES], used;
} Row;

typedef struct {
    unsigned x, next, coverage;
    unsigned char color, length;
} Run;

static const unsigned sourceHeights[] = {200, 180, 240};

static const char *const speeds[] = {"50%", "75%", "100%", "125%", "150%", "175%", "200%"};
static const char *const burstColors[] = {
    "Mixed", "Orange", "Red", "Green", "Blue", "Purple", "Pink", "Cyan", "Yellow"
};
/* The Matrix saver's graphics resolutions, in the same order. */
static const char *const resolutionNames[] = {
    "320x200", "320x240 Mode X", "360x200 Mode X", "400x300 Mode X",
    "640x400", "640x480", "720x400 experimental", "800x600", "1024x768"
};
static const int gfxModeOf[] = {
    GFX_MODE13, GFX_MODEX320, GFX_MODEX360, GFX_MODEX400, GFX_MODE640_256,
    GFX_VBE480, GFX_MODE720_256, GFX_VBE600, GFX_VBE768
};
static const Setting fields[] = {
    {"Resolution", resolutionNames, CHOICE_COUNT(resolutionNames)},
    {"Aspect ratio", aspectNames, CHOICE_COUNT(aspectNames)},
    {"Firework speed", speeds, CHOICE_COUNT(speeds)},
    {"Burst color", burstColors, CHOICE_COUNT(burstColors)}
};

typedef struct {
    int x, y, vx, vy;
    int life, duration;
    unsigned char color;
} Spark;

typedef struct {
    int x, y, vx, vy;
    int fuse, age, count;
    unsigned char color;
    Spark sparks[SPARKS];
} Shell;

static const signed char direction[32][2] = {
    {64, 0}, {63, 12}, {59, 24}, {53, 36},
    {45, 45}, {36, 53}, {24, 59}, {12, 63},
    {0, 64}, {-12, 63}, {-24, 59}, {-36, 53},
    {-45, 45}, {-53, 36}, {-59, 24}, {-63, 12},
    {-64, 0}, {-63, -12}, {-59, -24}, {-53, -36},
    {-45, -45}, {-36, -53}, {-24, -59}, {-12, -63},
    {0, -64}, {12, -63}, {24, -59}, {36, -53},
    {45, -45}, {53, -36}, {59, -24}, {63, -12}
};

static const unsigned char colors[][3] = {
    {63, 33,  4}, {63,  8, 18}, { 8, 57, 24}, { 7, 37, 63},
    {49, 12, 63}, {63, 20, 43}, {14, 61, 60}, {63, 54, 14}
};
#define HUES (sizeof(colors) / sizeof(colors[0]))
#define LABEL_COLOR (1 + SHADES * HUES)

static Shell shells[SHELLS];
static Row far *rows;              /* MAX_ROWS of them, farmalloc */
static Run far runs[MAX_RUNS + 1];
static unsigned first[MAX_ROWS], last[MAX_ROWS];
static unsigned char scanline[MAX_WIDTH];
static unsigned runCount, seed, colorChoice, width, height;
static int rocketGravity;
static unsigned char palette[(LABEL_COLOR + 1) * 4];
static unsigned char shadeBase[LABEL_COLOR], shadeLevel[LABEL_COLOR];

static unsigned randomBelow(unsigned limit)
{
    seed = seed * 25173u + 13849u;
    return (seed >> 4) % limit;
}

static void makePalette(void)
{
    unsigned hue, shade, channel, value, white, intensity, index = 4;
    palette[0] = 2;
    for (hue = 0; hue < HUES; ++hue) {
        for (shade = 1; shade <= SHADES; ++shade) {
            shadeBase[index / 4] = hue * SHADES;
            shadeLevel[index / 4] = shade;
            white = shade > 17 ? shade - 17 : 0;
            intensity = shade * (shade + SHADES) / 2;
            for (channel = 0; channel < 3; ++channel) {
                value = colors[hue][channel] * intensity / (SHADES * SHADES);
                value += (63 - value) * white / 8;
                if (channel == 2 && value < 2)
                    value = 2;
                palette[index + 2 - channel] = value;
            }
            index += 4;
        }
    }
    palette[index] = palette[index + 1] = palette[index + 2] = 63;
    writePalette(0, sizeof(palette) / 4, palette);
}

/* Sparks move in a 320- (or 400-) wide source picture whose height
   follows the screen's shape; it is scaled to the resolution. */
static void setSource(unsigned aspect)
{
    width = displayWidth >= 400 ? 400 : BASE_SOURCE_WIDTH;
    height = (unsigned)((unsigned long)sourceHeights[aspect] * width / BASE_SOURCE_WIDTH);
    memset(shells, 0, sizeof(shells));
    rocketGravity = (3 * height + 100) / 200;
}

static int switchDisplay(unsigned resolution, unsigned aspect)
{
    if (!Gfx_Enter(gfxModeOf[resolution]))
        return 0;
    displayWidth = Gfx_Width();
    displayHeight = Gfx_Height();
    if (displayWidth > MAX_WIDTH || displayHeight > MAX_ROWS)
        return 0;
    vgaCompatible = 1;                 /* palette through the VGA DAC */
    Gfx_Clear(0);
    _fmemset(rows, 0, sizeof(Row) * MAX_ROWS);
    runCount = 0;
    memset(first, 0, sizeof(first));
    setSource(aspect);
    makePalette();
    return 1;
}

static void blitSpan(unsigned y, unsigned left, unsigned right)
{
    Gfx_CopyRow(left, y, right - left, (const unsigned char far *)(scanline + left));
}

static void paintSpark(unsigned offset, unsigned length, unsigned color, unsigned coverage)
{
    unsigned x, horizontal, shade;
    unsigned vertical = 1 + (coverage >> 8);
    if (coverage == FULL_COVERAGE) {
        memset(scanline + offset, color, length);
        return;
    }
    for (x = 0; x < length; ++x) {
        horizontal = SUBPIXEL;
        if (x == 0)
            horizontal = 1 + (coverage & 15);
        else if (x == length - 1)
            horizontal = 1 + ((coverage >> 4) & 15);
        shade = (shadeLevel[color] * horizontal * vertical + 128) >> 8;
        if (shade)
            scanline[offset + x] = shadeBase[color] + shade;
    }
}

static void presentFrame(void)
{
    unsigned y, i, x, length, tile, start, end;
    unsigned tileCount = (displayWidth + TILE_WIDTH - 1) / TILE_WIDTH;
    Row far *row;
    for (y = 0; y < displayHeight; ++y) {
        row = &rows[y];
        if (!first[y] && !row->used)
            continue;
        memset(scanline, 0, displayWidth);
        for (i = first[y]; i; i = runs[i].next) {
            x = runs[i].x;
            length = runs[i].length;
            paintSpark(x, length, runs[i].color, runs[i].coverage);
            row->dirty[x / TILE_WIDTH] |= 2;
            row->dirty[(x + length - 1) / TILE_WIDTH] |= 2;
        }
        /* Bit 0 tracks last frame and bit 1 tracks this frame.
           Write their union once, using the finished scanline in RAM. */
        tile = 0;
        while (tile < tileCount) {
            if (!row->dirty[tile]) {
                ++tile;
                continue;
            }
            start = tile * TILE_WIDTH;
            do {
                row->dirty[tile++] >>= 1;
            } while (tile < tileCount && row->dirty[tile]);
            end = tile * TILE_WIDTH;
            blitSpan(y, start, end > displayWidth ? displayWidth : end);
        }
        row->used = first[y] != 0;
        first[y] = 0;
    }
    runCount = 0;
}

static void queueRun(unsigned x, unsigned y, unsigned length, unsigned color, unsigned coverage)
{
    unsigned i = ++runCount;
    runs[i].x = x;
    runs[i].next = 0;
    runs[i].color = color;
    runs[i].length = length;
    runs[i].coverage = coverage;
    if (first[y])
        runs[last[y]].next = i;
    else
        first[y] = i;
    last[y] = i;
}

static unsigned project(int position, unsigned source, unsigned output)
{
    if (position <= 0)
        return 0;
    if ((unsigned)position >= source * FP)
        return output * SUBPIXEL;
    return (unsigned long)position * output / (source * (FP / SUBPIXEL));
}

static unsigned pixelCoverage(unsigned start, unsigned end, unsigned pixel)
{
    unsigned lo = pixel * SUBPIXEL, hi = lo + SUBPIXEL;
    if (start > lo) lo = start;
    if (end < hi) hi = end;
    return hi - lo;
}

static void plot(int x, int y, unsigned color)
{
    unsigned left, right, top, bottom, firstX, endX, endY, row, coverage, horizontal;
    if (x <= -FP || x >= (int)width * FP || y <= -FP || y >= (int)height * FP)
        return;
    /* Project a one-pixel spark, with an integer position aligned to its source cell. */
    left = project(x, width, displayWidth);
    right = project(x + FP, width, displayWidth);
    top = project(y, height, displayHeight);
    bottom = project(y + FP, height, displayHeight);
    if (left == right || top == bottom)
        return;
    firstX = left / SUBPIXEL;
    endX = (right + SUBPIXEL - 1) / SUBPIXEL;
    endY = (bottom + SUBPIXEL - 1) / SUBPIXEL;
    /* Pack left, right and vertical coverage as three values from 0 to 15. */
    horizontal = (pixelCoverage(left, right, firstX) - 1) |
                 ((pixelCoverage(left, right, endX - 1) - 1) << 4);
    for (row = top / SUBPIXEL; row < endY; ++row) {
        coverage = horizontal | ((pixelCoverage(top, bottom, row) - 1) << 8);
        queueRun(firstX, row, endX - firstX, color, coverage);
    }
}

static int scaleY(int velocity)
{
    return (long)velocity * height / 200;
}

static void launch(void)
{
    Shell *shell;
    int i, margin = 38 * width / BASE_SOURCE_WIDTH;
    for (i = 0; i < SHELLS; ++i) {
        shell = &shells[i];
        if (shell->fuse || shell->count)
            continue;
        shell->x = (margin + randomBelow(width - 2 * margin)) * FP;
        shell->y = (height + 2) * FP;
        shell->vx = (int)randomBelow(45) - 22;
        shell->vy = scaleY(-174 - (int)randomBelow(23));
        shell->fuse = 24 + randomBelow(13);
        shell->color = 1 + SHADES * randomBelow(HUES);
        return;
    }
}

static void burst(Shell *shell)
{
    int i, angle, rotation, speed, ring;
    Spark *spark;
    rotation = randomBelow(32);
    ring = randomBelow(3) == 0;
    for (i = 0; i < SPARKS; ++i) {
        spark = &shell->sparks[i];
        angle = (rotation + i) & 31;
        if (ring)
            speed = (i < 32 ? 74 : 45) + randomBelow(8);
        else
            speed = 24 + randomBelow(66);
        spark->x = shell->x;
        spark->y = shell->y;
        spark->vx = direction[angle][0] * speed / 64 + shell->vx / 4
                  + (int)randomBelow(9) - 4;
        spark->vy = direction[angle][1] * speed / 64 + (int)randomBelow(9) - 4;
        spark->life = spark->duration = 41 + randomBelow(35);
        spark->color = randomBelow(6) ? shell->color : GOLD;
    }
    shell->count = SPARKS;
    shell->age = 0;
}

static void drawRocket(const Shell *shell)
{
    int i, x, y;
    for (i = TRAIL - 1; i > 0; --i) {
        x = shell->x - shell->vx * i + (int)randomBelow(37) - 18;
        y = shell->y - shell->vy * i + (int)randomBelow(FP);
        plot(x, y, GOLD + SHADES - 2 - 3 * i);
    }
    plot(shell->x, shell->y, GOLD + SHADES - 1);
}

static void drawBurst(Shell *shell)
{
    int i, shade;
    unsigned color, selected = colorChoice ? GOLD + SHADES * (colorChoice - 1) : 0;
    Spark *spark;
    for (i = 0; i < SPARKS; ++i) {
        spark = &shell->sparks[i];
        if (!spark->life)
            continue;
        color = selected ? selected : spark->color;
        shade = (SHADES - 1) * spark->life / spark->duration;
        if (shade < 11 && randomBelow(8) == 0)
            shade += 4;
        if (shell->age > 1 && shade >= 8)
            plot(spark->x - 3 * spark->vx, spark->y - 3 * spark->vy,
                 color + shade / 3);
        if (shell->age > 0 && shade >= 4)
            plot(spark->x - spark->vx, spark->y - spark->vy,
                 color + shade / 2);
        plot(spark->x, spark->y, color + shade);
        spark->x += spark->vx;
        spark->y += spark->vy;
        spark->vx -= spark->vx / 24;
        spark->vy += 2 - spark->vy / 24;
        if (--spark->life == 0)
            --shell->count;
    }

    if (shell->age < 3) {
        shade = SHADES - 1 - shell->age * 5;
        color = selected ? selected : shell->color;
        plot(shell->x - FP, shell->y, color + shade);
        plot(shell->x + FP, shell->y, color + shade);
        plot(shell->x, shell->y - FP, color + shade);
        plot(shell->x, shell->y + FP, color + shade);
        plot(shell->x, shell->y, (selected ? selected : GOLD) + SHADES - 1);
    }
    ++shell->age;
}

int main(int argc, char *argv[])
{
    union REGS regs;
    SettingsPaths paths;
    unsigned values[SETTING_COUNT] = {0, 0, NORMAL_SPEED - MIN_SPEED, 0, UI_DEFAULTS};
    unsigned mode, page, speed, phase = 0;
    int i, nextLaunch = 0;
    Shell *shell;

    settingsPaths(&paths, argv[0], "FIREWORK");
    loadSettings(&paths, fields, values);
    if (argc == 2 && stricmp(argv[1], "-settings") == 0)
        return editSettings("FIREWORK", &paths, fields, values);
    if (argc != 1) {
        puts("Usage: FIREWORK [-settings]");
        return 1;
    }
    speed = MIN_SPEED + values[2];
    colorChoice = values[3];
    regs.x.ax = 0x0F00;
    int86(0x10, &regs, &regs);
    mode = regs.h.al;
    page = regs.h.bh;

    regs.h.ah = 0;
    int86(0x1A, &regs, &regs);
    seed = regs.x.dx ^ regs.x.cx;
    rows = (Row far *)farmalloc(sizeof(Row) * (unsigned long)MAX_ROWS);
    if (!rows) {
        puts("Not enough memory.");
        return 1;
    }
    if (!switchDisplay(values[0], values[1])) {
        setMode(mode);
        printf("%s is not available on this card.\n", resolutionNames[values[0]]);
        return 1;
    }
    while (!bioskey(1)) {
        /* At normal speed, advance once for every two display refreshes. */
        if (phase < FRAME_PHASE)
            phase += (waitRetrace() ? 1 : 2) * speed;
        if (phase < FRAME_PHASE)
            continue;
        phase -= FRAME_PHASE;
        if (nextLaunch-- == 0) {
            launch();
            nextLaunch = 18 + randomBelow(24);
        }
        for (i = 0; i < SHELLS; ++i) {
            shell = &shells[i];
            if (shell->fuse) {
                shell->x += shell->vx;
                shell->y += shell->vy;
                shell->vy += rocketGravity;
                if (--shell->fuse)
                    drawRocket(shell);
                else
                    burst(shell);
            }
            if (shell->count)
                drawBurst(shell);
        }
        presentFrame();
    }

    bioskey(0);
    setMode(mode);
    regs.h.ah = 5;
    regs.h.al = page;
    int86(0x10, &regs, &regs);
    return 0;
}
