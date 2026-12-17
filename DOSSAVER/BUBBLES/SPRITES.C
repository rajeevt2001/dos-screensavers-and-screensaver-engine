/* Glass-bubble shape, generated once at any size. Colour zero is transparent;
   values 1..7 are shade levels 0..6 (0..4 tint brightness, 5..6 glints). */
#include <alloc.h>
#include <mem.h>
#include "SPRITES.H"

static BubbleSprite sprite;
static unsigned char far *spriteMemory;
static unsigned char initialized;
static unsigned widthNum = 1, widthDen = 1;
static unsigned diameter = 37;
static unsigned char spanL0[SPRITE_DIAMETER_MAX + 1], spanL1[SPRITE_DIAMETER_MAX + 1];
static unsigned char spanR0[SPRITE_DIAMETER_MAX + 1], spanR1[SPRITE_DIAMETER_MAX + 1];

/* Records, per row, where the opaque pixels are on each half. */
static void findSpans(int w, int h)
{
    int x, y, mid = w / 2;
    for (y = 0; y < h; ++y) {
        const unsigned char far *row = spriteMemory + (unsigned)y * w;
        int first = -1, last = -1;
        for (x = 0; x <= mid; ++x)
            if (row[x]) { if (first < 0) first = x; last = x; }
        spanL0[y] = (unsigned char)(first < 0 ? 0 : first);
        spanL1[y] = (unsigned char)(first < 0 ? 0 : last + 1);
        first = last = -1;
        for (x = mid + 1; x < w; ++x)
            if (row[x]) { if (first < 0) first = x; last = x; }
        spanR0[y] = (unsigned char)(first < 0 ? 0 : first);
        spanR1[y] = (unsigned char)(first < 0 ? 0 : last + 1);
    }
}

void Sprites_SetWidthScale(unsigned num, unsigned den)
{
    if (!num || !den) num = den = 1;
    if (num != widthNum || den != widthDen) initialized = 0;
    widthNum = num;
    widthDen = den;
}

void Sprites_SetDiameter(unsigned d)
{
    if (d < 9) d = 9;
    if (d > SPRITE_DIAMETER_MAX) d = SPRITE_DIAMETER_MAX;
    if (d != diameter) initialized = 0;
    diameter = d;
}

static unsigned isqrt(unsigned long v)
{
    unsigned long root = 0, bit = 1UL << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= root + bit) { v -= root + bit; root = (root >> 1) + bit; }
        else root >>= 1;
        bit >>= 2;
    }
    return (unsigned)root;
}

void Sprites_Free(void)
{
    if (spriteMemory) farfree(spriteMemory);
    spriteMemory = 0;
    initialized = 0;
}

int Sprites_Init(void)
{
    static const unsigned char bayer[4][4] = {
        { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
    };
    int r, rx, h, w, x, y, dx, dy, core8, glow8;
    long r2, glintA, glintB, glintLimit;
    if (initialized) return 1;
    Sprites_Free();
    r = (int)(diameter / 2);
    h = r * 2 + 1;
    /* Horizontal radius: wider than tall when pixels are narrow
       (e.g. 720x400 shown on a 16:10 or 4:3 screen). */
    rx = (int)(((long)r * widthNum + widthDen / 2) / widthDen);
    if (rx < 1) rx = 1;   /* narrower than tall is fine (wide pixels) */
    w = rx * 2 + 1;
    spriteMemory = (unsigned char far *)farmalloc((unsigned long)w * h);
    if (!spriteMemory) return 0;
    _fmemset(spriteMemory, 0, (unsigned)((unsigned long)w * h));
    sprite.width = w;
    sprite.height = h;
    sprite.stride = w;
    sprite.pixels = spriteMemory;

    /* Look taken from photos of the Windows 7 bubbles: a thin, bright
       outer rim; a soft glow just inside it that fades over about a quarter
       of the radius and lets the background show through (here an ordered
       dither, which a CRT blurs into a glow); a small tilted white glint at
       the upper left; nothing in the middle. */
    r2 = (long)r * r;
    core8 = r * 8 / 30 < 12 ? 12 : r * 8 / 30;   /* bright rim, 1/8 px */
    glow8 = r * 8 / 4 < core8 + 16 ? core8 + 16 : r * 8 / 4;
    glintA = r / 5 < 2 ? 2 : r / 5;              /* glint half-length */
    glintB = r / 10 < 1 ? 1 : r / 10;            /* glint half-width */
    glintLimit = 2L * glintA * glintA * glintB * glintB;

    for (y = 0; y < h; ++y) {
        dy = y - r;
        for (x = 0; x < w; ++x) {
            /* Map the column back onto the round shape's coordinates. */
            int sx = x - rx;
            long d2, hx, hy, u, v, e;
            int edge8, level = -1;
            dx = (int)(((long)sx * r * 2 + (sx < 0 ? -rx : rx)) / (rx * 2));
            d2 = (long)dx * dx + (long)dy * dy;
            if (d2 > r2) continue;
            /* Distance in from the outer edge, in 1/8 pixels. */
            edge8 = r * 8 - (int)isqrt((unsigned long)d2 * 64UL);

            /* Glint: tilted oval, long side along the rim (tangent). */
            hx = dx + r * 11L / 20; hy = dy + r * 11L / 20;
            u = hx + hy; v = hy - hx;          /* radial, tangential (x1.4) */
            e = u * u * glintA * glintA + v * v * glintB * glintB;

            if (edge8 < core8) {
                /* Bright rim; the lower-right edge catches the most light. */
                level = 4;
                if (edge8 < 8 && dx + dy > r / 2) level = 5;
            } else if (e < glintLimit) {
                level = e * 3 < glintLimit ? 6 : 5;
            } else if (edge8 < glow8) {
                /* Inner glow: dimmer and sparser toward the middle. */
                int t = (int)((long)(edge8 - core8) * 16 / (glow8 - core8));
                if (bayer[y & 3][x & 3] < 16 - t)
                    level = t < 4 ? 3 : t < 9 ? 2 : 1;
            }
            if (level >= 0)
                spriteMemory[(unsigned)y * w + x] = (unsigned char)(level + 1);
        }
    }    findSpans(w, h);
    sprite.left0 = spanL0; sprite.left1 = spanL1;
    sprite.right0 = spanR0; sprite.right1 = spanR1;
    initialized = 1;
    return 1;
}

const BubbleSprite *Sprites_Get(unsigned index)
{
    (void)index;
    if (!initialized) Sprites_Init();
    return &sprite;
}
