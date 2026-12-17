/* Windows 7-style bubbles: they pop out of the bottom-left corner one after
   another, bounce off the walls and each other, and slowly change colour.

   Motion is time-based, so bubbles keep the same real speed at any frame
   rate (a slow 486 looks choppier, not slower). Time comes from the BIOS
   tick counter (18.2 Hz), averaged over several ticks into a per-frame
   estimate. Units:
     dtEst       time per frame, 1/65536 of a BIOS tick
     vx, vy      speed, pixels per tick in 8.8 fixed point
     xFixed      position, 16.16 fixed point */
#include <alloc.h>
#include <bios.h>
#include <mem.h>
#include "BUBBLES.H"
#include "SPRITES.H"
#include "GFXMODE.H"

#define HUE_RANGE 1536              /* 6 sectors of 256 */
#define SPAWN_GAP (7L * 65536L)     /* ~0.4 s between new bubbles */
#define DT_MAX (4L * 65536L)        /* longest step: 4 ticks (~0.22 s) */
#define SPEED_MAX 30000L            /* 8.8 px/tick cap after collisions */

typedef struct {
    long xFixed, yFixed, vx, vy;
    int x, y, pageX[2], pageY[2];
    unsigned long hueFixed;         /* hue in 8.8 */
    unsigned hueRate;               /* 8.8 hue units per tick */
} Bubble;

static Bubble bubbles[BUBBLES_MAX];
static unsigned char needsDraw[2][BUBBLES_MAX];
static unsigned bubbleCount, liveCount;
static int popPending, popX, popY; /* removed bubble to erase */
static unsigned speedPercent = 100;
static long spawnTimer;
static int boundWidth, boundHeight;
static unsigned long randomState;
static long lastBios, dtEst;
static unsigned framesSince;
static unsigned char clockStarted;


static unsigned nextRandom(void)
{
    randomState = randomState * 25173UL + 13849UL;
    return (unsigned)(randomState >> 8);
}

static int fixedPart(long value) { return (int)(value >> 16); }

static int overlaps(int ax, int ay, int aw, int ah,
                    int bx, int by, int bw, int bh)
{
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

static long clampSpeed(long v)
{
    if (v > SPEED_MAX) return SPEED_MAX;
    if (v < -SPEED_MAX) return -SPEED_MAX;
    return v;
}

int Bubbles_Init(int width, int height, unsigned count)
{
    unsigned i;
    const BubbleSprite *s;
    if (!Sprites_Init()) return 0;
    s = Sprites_Get(0);
    boundWidth = width; boundHeight = height;
    if (count > BUBBLES_MAX) count = BUBBLES_MAX;
    if (!count) count = 1;
    bubbleCount = count;
    liveCount = 0;
    popPending = 0;
    spawnTimer = 0;
    speedPercent = 100;
    clockStarted = 0;
    randomState = 0x486066UL + width;
    for (i = 0; i < BUBBLES_MAX; ++i) {
        needsDraw[0][i] = needsDraw[1][i] = 0;
        /* Spread the starting colours round the wheel; vary the drift:
           a full colour cycle takes roughly 15..30 seconds. */
        bubbles[i].hueFixed =
            ((unsigned long)i * HUE_RANGE * 7 / 16 % HUE_RANGE) << 8;
        bubbles[i].hueRate = 720 + nextRandom() % 720;
    }
    (void)s;
    return 1;
}

void Bubbles_Shutdown(void)
{
    Sprites_Free();
}

void Bubbles_SetSpeed(unsigned percent)
{
    if (percent < 25) percent = 25;
    if (percent > 200) percent = 200;
    speedPercent = percent;
}

/* Starts the next bubble in the bottom-left corner once that corner is clear. */
static void spawnNext(long dt)
{
    const BubbleSprite *s = Sprites_Get(0);
    Bubble *b;
    int x = 0, y = boundHeight - (int)s->height;
    unsigned j, angle;
    long speed;
    if (liveCount >= bubbleCount) return;
    if (spawnTimer > 0) { spawnTimer -= dt; return; }
    /* Wait only until nothing is within half a bubble of the corner. */
    for (j = 0; j < liveCount; ++j)
        if (bubbles[j].x < (int)s->width / 2 &&
            bubbles[j].y > y - (int)s->height / 2)
            return;
    b = &bubbles[liveCount];
    b->x = x; b->y = y;
    b->xFixed = (long)x << 16;
    b->yFixed = (long)y << 16;
    /* About one bubble height per second (as on Windows 7), +-30%, up and
       to the right; height * 14 = height * 256 / 18.2 ticks per second. */
    speed = (long)s->height * 14L * (70 + nextRandom() % 61) / 100;
    angle = 25 + nextRandom() % 41;           /* % of the speed sideways */
    b->vx = speed * angle / 100 * s->width / s->height;
    b->vy = -(speed * (100 - angle) / 100);
    b->pageX[0] = b->pageX[1] = x;
    b->pageY[0] = b->pageY[1] = y;
    needsDraw[0][liveCount] = needsDraw[1][liveCount] = 1;
    ++liveCount;
    spawnTimer = SPAWN_GAP;
}

/* Equal-mass elastic bounce between touching bubbles that are closing in.
   Horizontal values are scaled by height/width first, so the maths sees
   round bubbles even when the sprite is drawn wider for the screen aspect. */
static void collide(Bubble *a, Bubble *b, int w, int h)
{
    long dx, dy, d2, dvx, dvy, dot, q;
    dx = (long)(b->x - a->x) * h / w;
    dy = b->y - a->y;
    d2 = dx * dx + dy * dy;
    if (!d2 || d2 >= (long)h * h) return;
    dvx = (b->vx - a->vx) * h / w;
    dvy = b->vy - a->vy;
    dot = dvx * dx + dvy * dy;
    if (dot >= 0) return;             /* already separating */
    q = dot * 16 / d2;                /* impulse / distance, x16 */
    dvx = q * dx / 16 * w / h;        /* back to screen pixels */
    dvy = q * dy / 16;
    a->vx = clampSpeed(a->vx + dvx); a->vy = clampSpeed(a->vy + dvy);
    b->vx = clampSpeed(b->vx - dvx); b->vy = clampSpeed(b->vy - dvy);
}

void Bubbles_RestorePrevious(unsigned page,
                             void (*restore)(int, int, int, int),
                             int redrawAll)
{
    unsigned i, j;
    const BubbleSprite *s = Sprites_Get(0);
    int w = s->width, h = s->height;
    if (page > 1) return;
    for (i = 0; i < liveCount; ++i) needsDraw[page][i] = 0;
    if (redrawAll) {
        for (i = 0; i < liveCount; ++i) {
            restore(bubbles[i].pageX[page], bubbles[i].pageY[page], w, h);
            needsDraw[page][i] = 1;
        }
        return;
    }
    for (i = 0; i < liveCount; ++i) {
        int moved = bubbles[i].x != bubbles[i].pageX[page] ||
                    bubbles[i].y != bubbles[i].pageY[page];
        if (!moved) continue;
        needsDraw[page][i] = 1;
        for (j = 0; j < liveCount; ++j) {
            if (overlaps(bubbles[i].pageX[page], bubbles[i].pageY[page], w, h,
                         bubbles[j].pageX[page], bubbles[j].pageY[page], w, h) ||
                overlaps(bubbles[i].x, bubbles[i].y, w, h,
                         bubbles[j].x, bubbles[j].y, w, h))
                needsDraw[page][j] = 1;
        }
        restore(bubbles[i].pageX[page], bubbles[i].pageY[page], w, h);
    }
}

/* Per-frame time from the 18.2 Hz BIOS clock, averaged over 4+ ticks. */
static long frameTime(void)
{
    long now = biostime(0, 0L);
    if (!clockStarted) {
        clockStarted = 1;
        lastBios = now;
        framesSince = 0;
        dtEst = 65536L * 18L / 30L;       /* assume ~30 FPS to begin */
        return dtEst;
    }
    ++framesSince;
    if (now < lastBios) lastBios = now;   /* midnight rollover */
    if (now - lastBios >= 4) {
        long sample = (now - lastBios) * 65536L / framesSince;
        dtEst = (dtEst + sample) / 2;
        lastBios = now;
        framesSince = 0;
    }
    return dtEst > DT_MAX ? DT_MAX : dtEst;
}

void Bubbles_Update(void)
{
    unsigned i, j, before = liveCount;
    const BubbleSprite *s = Sprites_Get(0);
    long maxX = (long)(boundWidth - (int)s->width) << 16;
    long maxY = (long)(boundHeight - (int)s->height) << 16;
    long dt = frameTime(), dt16 = dt >> 4;
    for (i = 0; i < liveCount; ++i) {
        Bubble *b = &bubbles[i];
        long vx = b->vx * (long)speedPercent / 100L;
        long vy = b->vy * (long)speedPercent / 100L;
        needsDraw[0][i] = needsDraw[1][i] = 0;
        /* (8.8 px/tick) x (tick/65536) -> 16.16 px */
        b->xFixed += (vx * dt16) >> 4;
        b->yFixed += (vy * dt16) >> 4;
        if (b->xFixed < 0) { b->xFixed = 0; if (b->vx < 0) b->vx = -b->vx; }
        else if (b->xFixed > maxX) { b->xFixed = maxX; if (b->vx > 0) b->vx = -b->vx; }
        if (b->yFixed < 0) { b->yFixed = 0; if (b->vy < 0) b->vy = -b->vy; }
        else if (b->yFixed > maxY) { b->yFixed = maxY; if (b->vy > 0) b->vy = -b->vy; }
        b->x = fixedPart(b->xFixed);
        b->y = fixedPart(b->yFixed);
        b->hueFixed = (b->hueFixed + ((long)b->hueRate * dt16 >> 12)) %
                      ((unsigned long)HUE_RANGE << 8);
    }
    for (i = 0; i < liveCount; ++i)
        for (j = i + 1; j < liveCount; ++j)
            collide(&bubbles[i], &bubbles[j], s->width, s->height);
    spawnNext(dt);
    if (liveCount != before) Bubbles_UpdatePalette();
}

void Bubbles_Draw(unsigned page)
{
    unsigned i;
    const BubbleSprite *s = Sprites_Get(0);
    if (page > 1) return;
    for (i = 0; i < liveCount; ++i) {
        if (needsDraw[page][i]) {
            Gfx_BlitSpriteTinted(bubbles[i].x, bubbles[i].y, s->width, s->height,
                                 s->pixels, s->stride,
                                 (unsigned char)(GFX_BUBBLE_BASE +
                                                 i * GFX_BUBBLE_SLOT));
            bubbles[i].pageX[page] = bubbles[i].x;
            bubbles[i].pageY[page] = bubbles[i].y;
            needsDraw[page][i] = 0;
        }
    }
}

/* Hue (0..1535) to a vivid 6-bit RGB tint that never goes fully dark. */
static void hueToRgb(unsigned hue, unsigned char *rgb)
{
    unsigned sector = hue >> 8, f = hue & 255;
    unsigned hi = 63, lo = 14, up, down;
    up = lo + (hi - lo) * f / 256;
    down = hi - (hi - lo) * f / 256;
    switch (sector) {
    case 0: rgb[0] = hi; rgb[1] = up; rgb[2] = lo; break;
    case 1: rgb[0] = down; rgb[1] = hi; rgb[2] = lo; break;
    case 2: rgb[0] = lo; rgb[1] = hi; rgb[2] = up; break;
    case 3: rgb[0] = lo; rgb[1] = down; rgb[2] = hi; break;
    case 4: rgb[0] = up; rgb[1] = lo; rgb[2] = hi; break;
    default: rgb[0] = hi; rgb[1] = lo; rgb[2] = down; break;
    }
}

void Bubbles_UpdatePalette(void)
{
    unsigned i;
    unsigned char rgb[3];
    if (Gfx_ColorDepth() != 256) return;
    for (i = 0; i < liveCount; ++i) {
        hueToRgb((unsigned)(bubbles[i].hueFixed >> 8), rgb);
        Gfx_SetBubbleRamp(i, rgb[0], rgb[1], rgb[2]);
    }
}

/* ---- Flicker-free drawing for single-page modes ----------------------
   A moved bubble only changes the pixels under its opaque parts (rim, glow,
   glint) at the old and new positions; its middle is see-through. So, row
   by row, only those spans are rebuilt in RAM (background, then every
   bubble that covers them, in order) and copied to the screen in one piece:
   no bubble is ever visible half-erased, and far fewer bytes cross the
   slow video bus than when copying whole squares. */
static unsigned char rowBuf[736];

typedef struct { int a, b; } Span;

static void addSpan(Span *spans, int *n, int a, int b)
{
    if (a < 0) a = 0;
    if (b > boundWidth) b = boundWidth;
    if (a < b) { spans[*n].a = a; spans[*n].b = b; ++*n; }
}

/* Lays n sprite pixels over dst: 0 is see-through, others get add.
   Assembly, as the hottest loop of the saver. */
static void overlayRow(unsigned char *dst, const unsigned char far *src,
                       unsigned n, unsigned char tint)
{
    asm push ds
    asm mov ax, ds
    asm mov es, ax
    asm mov di, dst
    asm mov cx, n
    asm mov ah, tint
    asm lds si, src
    asm cld
orLoop:
    asm lodsb
    asm test al, al
    asm jz orSkip
    asm add al, ah
    asm mov es:[di], al
orSkip:
    asm inc di
    asm loop orLoop
    asm pop ds
}

/* Rebuilds screen row y between columns a and b, then copies it. */
static void composeSpan(int y, int a, int b,
                        unsigned mask,
                        void (*fetch)(int, int, int, int,
                                      unsigned char far *, unsigned))
{
    unsigned j;
    const BubbleSprite *s = Sprites_Get(0);
    int w = s->width;
    {
        /* 16-colour modes write whole bytes of 8 pixels. */
        int al = Gfx_RowAlign();
        if (al > 1) {
            a &= ~(al - 1);
            b = (b + al - 1) & ~(al - 1);
            if (b > boundWidth) b = boundWidth;
        }
    }
    fetch(a, y, b - a, 1, (unsigned char far *)rowBuf, sizeof(rowBuf));
    /* mask: the bubbles whose rows include y (bit j = bubble j). */
    for (j = 0; mask; ++j, mask >>= 1) {
        int bx, sr, k;
        unsigned char add;
        const unsigned char far *src;
        if (!(mask & 1)) continue;
        bx = bubbles[j].x;
        if (bx >= b || bx + w <= a) continue;
        sr = y - bubbles[j].y;
        add = (unsigned char)(GFX_BUBBLE_BASE + j * GFX_BUBBLE_SLOT);
        src = s->pixels + (unsigned)sr * s->stride;
        for (k = 0; k < 2; ++k) {
            int x0 = bx + (k ? s->right0[sr] : s->left0[sr]);
            int x1 = bx + (k ? s->right1[sr] : s->left1[sr]);
            if (x0 < a) x0 = a;
            if (x1 > b) x1 = b;
            if (x0 < x1)
            {
                register unsigned n = x1 - x0;
                const unsigned char far *sp = src + (x0 - bx);
                unsigned char *dp = rowBuf + (x0 - a);
                do {
                    unsigned char p = *sp++;
                    if (p) *dp = (unsigned char)(p + add);
                    ++dp;
                } while (--n);
            }
        }
    }
    Gfx_CopyRow(a, y, b - a, (const unsigned char far *)rowBuf);
}

typedef void (*FetchFn)(int, int, int, int, unsigned char far *, unsigned);

/* Bubbles sorted by top row, so each row's overlapping bubbles are found in
   a few steps instead of testing every bubble for every span. */
static unsigned sortOrder[BUBBLES_MAX], sortCount;
static int sortTops[BUBBLES_MAX];

/* Redraws the rows where a bubble was (ox, oy) and is now (nx, ny). */
static void redrawMove(int ox, int oy, int nx, int ny, FetchFn fetch)
{
    const BubbleSprite *s = Sprites_Get(0);
    int h = s->height, y, top, bottom;
    unsigned p;
    top = oy < ny ? oy : ny;
    bottom = (oy > ny ? oy : ny) + h;
    if (top < 0) top = 0;
    if (bottom > boundHeight) bottom = boundHeight;
    for (y = top; y < bottom; ++y) {
        Span spans[4];
        int n = 0, k, m;
        int ro = y - oy, rn = y - ny;
        unsigned mask = 0;
        for (p = 0; p < sortCount && sortTops[p] <= y - h; ++p) ;
        for (; p < sortCount && sortTops[p] <= y; ++p) mask |= 1u << sortOrder[p];
        if (ro >= 0 && ro < h) {
            addSpan(spans, &n, ox + s->left0[ro], ox + s->left1[ro]);
            addSpan(spans, &n, ox + s->right0[ro], ox + s->right1[ro]);
        }
        if (rn >= 0 && rn < h) {
            addSpan(spans, &n, nx + s->left0[rn], nx + s->left1[rn]);
            addSpan(spans, &n, nx + s->right0[rn], nx + s->right1[rn]);
        }
        /* Sort (at most 4) by start, then merge overlapping spans. */
        for (k = 1; k < n; ++k)
            for (m = k; m > 0 && spans[m].a < spans[m - 1].a; --m) {
                Span t = spans[m]; spans[m] = spans[m - 1]; spans[m - 1] = t;
            }
        for (k = 0; k < n; ) {
            int a = spans[k].a, e = spans[k].b;
            for (++k; k < n && spans[k].a <= e; ++k)
                if (spans[k].b > e) e = spans[k].b;
            composeSpan(y, a, e, mask, fetch);
        }
    }
}

/* A bubble removed by Bubbles_RemoveLast, still to be erased. */

void Bubbles_DrawComposited(FetchFn fetch)
{
    unsigned i, p, q;
    sortCount = liveCount;
    for (p = 0; p < sortCount; ++p) {
        int t = bubbles[p].y;
        for (q = p; q > 0 && sortTops[q - 1] > t; --q) {
            sortTops[q] = sortTops[q - 1]; sortOrder[q] = sortOrder[q - 1];
        }
        sortTops[q] = t; sortOrder[q] = p;
    }
    if (popPending) {
        redrawMove(popX, popY, popX, popY, fetch);
        popPending = 0;
    }
    for (i = 0; i < liveCount; ++i) {
        Bubble *b = &bubbles[i];
        int ox = b->pageX[0], oy = b->pageY[0], nx = b->x, ny = b->y;
        if (ox == nx && oy == ny && !needsDraw[0][i]) continue;
        redrawMove(ox, oy, nx, ny, fetch);
        b->pageX[0] = b->pageX[1] = nx;
        b->pageY[0] = b->pageY[1] = ny;
        needsDraw[0][i] = needsDraw[1][i] = 0;
    }
}


void Bubbles_CalibrateMove(int x, int y, FetchFn fetch)
{
    bubbles[0].x = x; bubbles[0].y = y;
    sortCount = 1; sortOrder[0] = 0; sortTops[0] = y;
    liveCount = 1;
    redrawMove(x - 2, y - 2, x, y, fetch);
    liveCount = 0;
    sortCount = 0;
}

/* Auto count: how many bubbles may be out. Lowering it below the number
   out does not remove any; see Bubbles_RemoveLast. */
void Bubbles_SetTarget(unsigned count)
{
    if (count < 1) count = 1;
    if (count > BUBBLES_MAX) count = BUBBLES_MAX;
    bubbleCount = count;
}

unsigned Bubbles_Target(void) { return bubbleCount; }

/* Takes the newest bubble away; it is erased by the next
   Bubbles_DrawComposited (single-page modes only). */
int Bubbles_RemoveLast(void)
{
    if (liveCount <= 1 || popPending) return 0;
    --liveCount;
    popX = bubbles[liveCount].pageX[0];
    popY = bubbles[liveCount].pageY[0];
    popPending = 1;
    if (bubbleCount > liveCount) bubbleCount = liveCount;
    return 1;
}
unsigned Bubbles_Count(void) { return liveCount; }
