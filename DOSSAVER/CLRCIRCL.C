/* Build with Turbo C: TCC -ms -O -eCLRCIRCL.EXE CLRCIRCL.C */
#include <stdio.h>
#include "VGAMODE.H"
#include "SAVECFG.H"

#define BASE_SOURCE_WIDTH 320
#define MAX_SOURCE_WIDTH 400
#define MAX_OUTPUT_HEIGHT 600
#define DIAMETER 100
#define CIRCLE 1
#define LABEL 2
#define EDGE_SHADES 15
#define LABEL_X 8
#define LABEL_Y 8
#define LABEL_TICKS 55u
#define POSITION_UNIT 16
#define CIRCLE_UNITS (DIAMETER * POSITION_UNIT)
#define RADIUS (CIRCLE_UNITS / 2)
#define ROW_SAMPLES 4
#define NORMAL_COLOR_RATE 4
#define HUE_STEPS (6 * 64)

static const unsigned sourceHeights[] = {200, 180, 240};

static const char *const colorRates[] = {"25%", "50%", "75%", "100%", "125%", "150%", "175%", "200%"};
static const char *const movementRates[] = {
    "Stationary", "1 (slowest)", "2", "3", "4", "5", "6", "7", "8 (fastest)"
};
static const Setting fields[] = {
    {"Video mode", outputNames, CHOICE_COUNT(outputNames)},
    {"Aspect ratio", aspectNames, CHOICE_COUNT(aspectNames)},
    {"Color cycle speed", colorRates, CHOICE_COUNT(colorRates)},
    {"Circle movement", movementRates, CHOICE_COUNT(movementRates)}
};

static unsigned halfWidth[CIRCLE_UNITS];
static unsigned outputX[MAX_SOURCE_WIDTH * POSITION_UNIT + 1];
static unsigned sourceY[MAX_OUTPUT_HEIGHT][ROW_SAMPLES];
static int ballX, ballY, directionX, directionY;
static unsigned seed, motion, aspect, sourceWidth, sourceHeight;
static unsigned currentOutput = NO_MODE;
static unsigned labelRight, labelBottom;
/* Pixels each output row of the circle covers, [spanLeft, spanRight),
   for rows [spanTop, spanEnd); moving redraws first, then erases only what
   the old circle covered and the new one doesn't (no blank frame). */
static unsigned spanLeft[MAX_OUTPUT_HEIGHT], spanRight[MAX_OUTPUT_HEIGHT];
static unsigned oldLeft[MAX_OUTPUT_HEIGHT], oldRight[MAX_OUTPUT_HEIGHT];
static unsigned spanTop, spanEnd;
static unsigned char palette[(LABEL + EDGE_SHADES + 1) * 4] = {
    0, 0, 0, 0, 0, 0, 63, 0, 63, 63, 63, 0
};

static void fillSpan(unsigned x, unsigned y, unsigned count, unsigned color)
{
    unsigned long address = (unsigned long)y * displayPitch;
    unsigned offset, chunk, i, start;
    if (planar) {
        for (i = 0; i < 4 && i < count; ++i) {
            start = x + i;
            selectRegion(start & 3);
            _fmemset(vga + (unsigned)address + (start >> 2), color, (count - i + 3) >> 2);
        }
    } else if (banked) {
        address += x;
        while (count) {
            selectRegion((unsigned)(address / windowBytes));
            offset = (unsigned)(address % windowBytes);
            chunk = count;
            if (chunk > windowBytes - offset)
                chunk = (unsigned)(windowBytes - offset);
            _fmemset(vga + offset, color, chunk);
            address += chunk;
            count -= chunk;
        }
    } else {
        _fmemset(vga + (unsigned)address + x, color, count);
    }
}

static void makeCircle(void)
{
    int y, radius = 0;
    long dy, limit;
    /* Half-width of each horizontal slice, at 1/16 source-pixel spacing. */
    for (y = 0; y < RADIUS; ++y) {
        dy = CIRCLE_UNITS - 1 - 2 * y;
        limit = (long)CIRCLE_UNITS * CIRCLE_UNITS - dy * dy;
        while (4L * (radius + 1) * (radius + 1) <= limit)
            ++radius;
        halfWidth[y] = halfWidth[CIRCLE_UNITS - 1 - y] = radius;
    }
}

static void circleSpan(unsigned left, unsigned right, unsigned y, unsigned color)
{
    if (y < LABEL_Y || y >= labelBottom || left >= labelRight || right <= LABEL_X) {
        fillSpan(left, y, right - left, color);
    } else {
        if (left < LABEL_X)
            fillSpan(left, y, LABEL_X - left, color);
        if (right > labelRight)
            fillSpan(labelRight, y, right - labelRight, color);
    }
}

static unsigned outputY(int position)
{
    return (long)position * displayHeight / sourceHeight;
}

static void edgePixels(unsigned first, unsigned end, unsigned y,
                       const unsigned *left, const unsigned *right)
{
    unsigned x, s, from, to, lo, hi, coverage, shade;
    for (x = first; x < end; ++x) {
        from = x * POSITION_UNIT;
        to = from + POSITION_UNIT;
        coverage = 0;
        for (s = 0; s < ROW_SAMPLES; ++s) {
            lo = left[s] > from ? left[s] : from;
            hi = right[s] < to ? right[s] : to;
            if (hi > lo)
                coverage += hi - lo;
        }
        shade = (coverage + ROW_SAMPLES / 2) / ROW_SAMPLES;
        if (shade)
            circleSpan(x, x + 1, y, shade == POSITION_UNIT ? CIRCLE : LABEL + shade);
    }
}

static void drawCircle(void)
{
    unsigned y, s, radius, outerLeft, outerRight, solidLeft, solidRight;
    unsigned left[ROW_SAMPLES], right[ROW_SAMPLES];
    unsigned end = (outputY(ballY + CIRCLE_UNITS) + POSITION_UNIT - 1) / POSITION_UNIT;
    int relativeY, center = ballX + RADIUS;
    spanTop = outputY(ballY) / POSITION_UNIT;
    spanEnd = end;
    for (y = spanTop; y < end; ++y) {
        outerLeft = solidRight = displayWidth * POSITION_UNIT;
        outerRight = solidLeft = 0;
        for (s = 0; s < ROW_SAMPLES; ++s) {
            relativeY = (int)sourceY[y][s] - ballY;
            radius = (unsigned)relativeY < CIRCLE_UNITS ? halfWidth[relativeY] : 0;
            left[s] = outputX[center - radius];
            right[s] = outputX[center + radius];
            if (left[s] < outerLeft) outerLeft = left[s];
            if (right[s] > outerRight) outerRight = right[s];
            if (left[s] > solidLeft) solidLeft = left[s];
            if (right[s] < solidRight) solidRight = right[s];
        }
        outerLeft /= POSITION_UNIT;
        outerRight = (outerRight + POSITION_UNIT - 1) / POSITION_UNIT;
        if (outerLeft >= outerRight) outerLeft = outerRight = 0;
        spanLeft[y] = outerLeft;
        spanRight[y] = outerRight;
        solidLeft = (solidLeft + POSITION_UNIT - 1) / POSITION_UNIT;
        solidRight /= POSITION_UNIT;
        if (solidLeft < solidRight) {
            edgePixels(outerLeft, solidLeft, y, left, right);
            circleSpan(solidLeft, solidRight, y, CIRCLE);
            edgePixels(solidRight, outerRight, y, left, right);
        } else {
            edgePixels(outerLeft, outerRight, y, left, right);
        }
    }
}

static void setSource(unsigned selected)
{
    unsigned x, y, s;
    aspect = selected;
    sourceWidth = planar ? 400 : BASE_SOURCE_WIDTH;
    sourceHeight = sourceHeights[aspect];
    if (planar)
        sourceHeight += sourceHeight / 4;
    for (x = 0; x <= sourceWidth * POSITION_UNIT; ++x)
        outputX[x] = (unsigned long)x * displayWidth / sourceWidth;
    for (y = 0; y < displayHeight; ++y)
        for (s = 0; s < ROW_SAMPLES; ++s)
            sourceY[y][s] = (unsigned long)(y * POSITION_UNIT + 2 + 4 * s)
                         * sourceHeight / displayHeight;
    ballX = ((sourceWidth - DIAMETER) / 2) * POSITION_UNIT;
    ballY = ((sourceHeight - DIAMETER) / 2) * POSITION_UNIT;
    drawCircle();
}

static int switchDisplay(unsigned output, unsigned selected)
{
    int result = openSaverDisplay(output, &currentOutput);
    if (!result)
        return 0;
    writePalette(0, sizeof(palette) / 4, palette);
    setSource(selected);
    if (planar)
        unblankModeX400();
    return 1;
}

static void setCircleColor(unsigned red, unsigned green, unsigned blue)
{
    unsigned shade, index;
    palette[4] = blue;
    palette[5] = green;
    palette[6] = red;
    for (shade = 1; shade <= EDGE_SHADES; ++shade) {
        index = 4 * (LABEL + shade);
        palette[index] = (blue * shade + 8) / POSITION_UNIT;
        palette[index + 1] = (green * shade + 8) / POSITION_UNIT;
        palette[index + 2] = (red * shade + 8) / POSITION_UNIT;
    }
    writePalette(CIRCLE, LABEL + EDGE_SHADES, palette + 4);
}

static void spectrum(unsigned hue)
{
    unsigned ramp = hue & 63;
    switch (hue >> 6) {
    case 0: setCircleColor(63, ramp, 0); break;
    case 1: setCircleColor(63 - ramp, 63, 0); break;
    case 2: setCircleColor(0, 63, ramp); break;
    case 3: setCircleColor(0, 63 - ramp, 63); break;
    case 4: setCircleColor(ramp, 0, 63); break;
    case 5: setCircleColor(63, 0, 63 - ramp); break;
    }
}

static void chooseDirection(void)
{
    static const signed char headings[][2] = {
        {15, 6}, {13, 9}, {11, 11}, {9, 13}, {6, 15}
    };
    unsigned angle;
    seed ^= peek(0x40, 0x6C);
    seed = seed * 25173u + 13849u;
    angle = (seed >> 6) % (sizeof(headings) / sizeof(headings[0]));
    directionX = (seed & 0x1000) ? headings[angle][0] : -headings[angle][0];
    directionY = (seed & 0x2000) ? headings[angle][1] : -headings[angle][1];
}

static int bounce(int position, int *direction, int limit)
{
    position += *direction * (int)motion;
    if (position < POSITION_UNIT) {
        *direction = -*direction;
        return 2 * POSITION_UNIT - position;
    }
    if (position > limit) {
        *direction = -*direction;
        return 2 * limit - position;
    }
    return position;
}

static void moveCircle(void)
{
    unsigned y, top = spanTop, end = spanEnd, l, r, nl, nr;
    for (y = top; y < end; ++y) {
        oldLeft[y] = spanLeft[y];
        oldRight[y] = spanRight[y];
    }
    ballX = bounce(ballX, &directionX, (sourceWidth - DIAMETER - 1) * POSITION_UNIT);
    ballY = bounce(ballY, &directionY, (sourceHeight - DIAMETER - 1) * POSITION_UNIT);
    drawCircle();
    for (y = top; y < end; ++y) {
        l = oldLeft[y];
        r = oldRight[y];
        if (l >= r)
            continue;
        if (y < spanTop || y >= spanEnd || spanLeft[y] >= spanRight[y]) {
            circleSpan(l, r, y, 0);
            continue;
        }
        nl = spanLeft[y];
        nr = spanRight[y];
        if (l < nl)
            circleSpan(l, r < nl ? r : nl, y, 0);
        if (r > nr)
            circleSpan(l > nr ? l : nr, r, y, 0);
    }
}
int main(int argc, char *argv[])
{
    union REGS regs;
    SettingsPaths paths;
    unsigned values[SETTING_COUNT] = {0, 0, NORMAL_COLOR_RATE - 1, 0, UI_DEFAULTS};
    unsigned mode, page, hue = 0, colorRate;
    settingsPaths(&paths, argv[0], "CLRCIRCL");
    loadSettings(&paths, fields, values);
    if (argc == 2 && stricmp(argv[1], "-settings") == 0)
        return editSettings("CLRCIRCL", &paths, fields, values);
    if (argc != 1) {
        puts("Usage: CLRCIRCL [-settings]");
        return 1;
    }
    colorRate = values[2] + 1;
    motion = values[3];
    regs.x.ax = 0x0F00;
    int86(0x10, &regs, &regs);
    mode = regs.h.al;
    page = regs.h.bh;

    seed = peek(0x40, 0x6C) ^ peek(0x40, 0x6E);
    if (motion)
        chooseDirection();
    makeCircle();
    findVbeModes();
    if (!switchDisplay(outputs[values[0]], values[1])) {
        puts("The requested video mode is unavailable.");
        return 1;
    }
    while (!bioskey(1)) {
        waitRetrace();
        spectrum(hue / NORMAL_COLOR_RATE);
        hue += colorRate;
        if (hue >= HUE_STEPS * NORMAL_COLOR_RATE)
            hue -= HUE_STEPS * NORMAL_COLOR_RATE;
        if (motion)
            moveCircle();
    }

    bioskey(0);
    setMode(mode);
    regs.h.ah = 5;
    regs.h.al = page;
    int86(0x10, &regs, &regs);
    return 0;
}
