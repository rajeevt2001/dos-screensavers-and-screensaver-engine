/* Integrated DOS text-screen bubbles saver. */
#include <conio.h>
#include <dos.h>
#include <alloc.h>
#include <stdio.h>
#include <string.h>
#include "CONFIG.H"
#include "TEXTCAP.H"
#include "RENDER.H"
#include "BUBBLES.H"
#include "SPRITES.H"
#include "SETTINGS.H"

#define AUTO_TEST_FRAMES 120UL
#define BENCHMARK_FRAMES 600UL /* long enough for all bubbles to be out */
#define PIT_CHANNEL0_COUNTS_PER_SEC 2386364UL

typedef struct {
    unsigned lastCount;
    unsigned long elapsed;
    unsigned long interval;
} FrameLimiter;

static VgaTextImage captured;
static FrameLimiter frameLimiter;

static unsigned readPitCounter(void)
{
    unsigned low, high;
    outportb(0x43, 0x00); /* Latch channel 0 without changing its mode. */
    low = inportb(0x40);
    high = inportb(0x40);
    return low | (high << 8);
}

static void frameLimiterStart(unsigned fps)
{
    /* Every frame already waits for a 70 Hz retrace, so a limit above 23
       could only round down to 23.3 FPS (3 retraces): let the retrace pace
       those instead. */
    if (fps > 23) fps = 0;
    frameLimiter.lastCount = readPitCounter();
    frameLimiter.elapsed = 0;
    frameLimiter.interval = fps ? PIT_CHANNEL0_COUNTS_PER_SEC / fps : 0;
}

static void frameLimiterSample(void)
{
    unsigned count;
    unsigned long delta;
    count = readPitCounter();
    if (count <= frameLimiter.lastCount)
        delta = frameLimiter.lastCount - count;
    else
        delta = frameLimiter.lastCount + (65536UL - count);
    frameLimiter.elapsed += delta;
    frameLimiter.lastCount = count;
}

static void frameLimiterWait(void)
{
    if (!frameLimiter.interval) return;
    /* Include the drawing time already spent since the previous frame. */
    frameLimiterSample();
    while (frameLimiter.elapsed < frameLimiter.interval)
        frameLimiterSample();
    frameLimiter.elapsed -= frameLimiter.interval;
    if (frameLimiter.elapsed >= frameLimiter.interval)
        frameLimiter.elapsed = 0;
}

static int parseArguments(int argc, char **argv, SaverConfig *config,
                          int *autoTest, int *benchmark, int *settings)
{
    int i;
    *autoTest = 0;
    *benchmark = 0;
    *settings = 0;
    for (i = 1; i < argc; ++i) {
        if (stricmp(argv[i], "/13") == 0) config->mode = GFX_MODE13;
        else if (stricmp(argv[i], "/X360") == 0) config->mode = GFX_MODEX360;
        else if (stricmp(argv[i], "/X320") == 0) config->mode = GFX_MODEX320;
        else if (stricmp(argv[i], "/640") == 0 ||
                 stricmp(argv[i], "/640256") == 0) config->mode = GFX_MODE640_256;
        else if (stricmp(argv[i], "/64016") == 0) config->mode = GFX_MODE640_16;
        else if (stricmp(argv[i], "/720") == 0 ||
                 stricmp(argv[i], "/720256") == 0) config->mode = GFX_MODE720_256;
        else if (stricmp(argv[i], "/72016") == 0) config->mode = GFX_MODE720_16;
        else if (stricmp(argv[i], "/TEST") == 0) *autoTest = 1;
        else if (stricmp(argv[i], "/BENCH") == 0) {
            *autoTest = 1;
            *benchmark = 1;
        }
        else if (stricmp(argv[i], "/SETTING") == 0 ||
                 stricmp(argv[i], "/SETTINGS") == 0)
            *settings = 1;
        else return 0;
    }
    return 1;
}

/* ---- Auto bubble count ----------------------------------------------
   Measured once, before the animation starts, and then kept: one bubble
   is redrawn a few times, as a frame would, and timed with the PIT. The
   screen refreshes at 70 Hz and frames start on a retrace, so 24 FPS
   means all bubbles must be drawn within two refreshes (28.6 ms); a
   little is kept back for moving them and changing colours. */
#define PIT_PER_MS 2383UL    /* BIOS mode 3: 65536 counts in 27.5 ms */
#define AUTO_BUDGET_MS 28UL
/* 200-line modes: one bubble times slower than it runs, so allow more. */
#define AUTO_BUDGET_200_MS 40UL
#define AUTO_BUDGET_400_MS 30UL
#define AUTO_BUDGET_MODEX_MS 25UL
#define AUTO_SAMPLES 8

static unsigned readPitDelta(unsigned *last)
{
    unsigned now = readPitCounter(), d;
    d = now <= *last ? *last - now : (unsigned)(*last + (65536UL - now));
    *last = now;
    return d;
}

static unsigned autoBubbleCount(int width, int height, unsigned diameter)
{
    unsigned long total = 0, per, budget;
    unsigned last, i, count;
    int x = width / 2 - (int)diameter / 2, y = height / 2 - (int)diameter / 2;
    last = readPitCounter();
    for (i = 0; i < AUTO_SAMPLES; ++i) {
        Bubbles_CalibrateMove(x + (int)i * 2, y, Render_FetchRect);
        total += readPitDelta(&last);   /* one bubble is well under 27 ms */
    }
    per = total / AUTO_SAMPLES;
    if (!per) per = 1;
    /* ...plus one squeezed in: measured on the real 486, the last one
       still fits above 24 FPS. */
    /* Budgets tuned per mode on the DOSBox 486 profile: the one-bubble
       timing reads differently from a full frame in each. Mode X draws
       each bubble twice (two pages), 16-colour writes go through planes. */
    budget = Gfx_PageCount() > 1 ? AUTO_BUDGET_MODEX_MS :
             height < 400 ? AUTO_BUDGET_200_MS :
             Gfx_ColorDepth() == 256 ? AUTO_BUDGET_400_MS : AUTO_BUDGET_MS;
    count = (unsigned)(budget * PIT_PER_MS / per) + 1;
    if (height == 240) ++count;   /* 320x240 Mode X takes one more */
    if (count < 1) count = 1;
    if (count > BUBBLES_MAX) count = BUBBLES_MAX;
    return count;
}
static int runSaver(const SaverConfig *config, int autoTest, int benchmark)
{
    unsigned pageCount, backPage;
    unsigned long frames = 0;
    unsigned long startTicks, elapsedTicks, fpsTenths;
    unsigned long freeBefore, freeAfter;
    int width = (config->mode == GFX_MODE640_256 ||
                 config->mode == GFX_MODE640_16) ? 640 :
                (config->mode == GFX_MODE720_256 ||
                 config->mode == GFX_MODE720_16) ? 720 :
                config->mode == GFX_MODEX360 ? 360 : 320;
    int height = (width == 640 || width == 720) ? 400 :
                 config->mode == GFX_MODEX320 ? 240 : 200;

    if (TextCap_Capture(&captured) != TEXTCAP_OK) {
        printf("Text capture failed. Use VGA mode 3, 80x25, 8x16 text.\r\n");
        return 1;
    }
    freeBefore = farcoreleft();
    if (Render_CreateBackgroundSized(&captured, (unsigned)width,
                                     (unsigned)height) != RENDER_OK) {
        printf("Not enough memory for the captured-screen background.\r\n");
        TextCap_Restore(&captured);
        return 2;
    }
    /* Keep bubbles round on the screen's real shape: a bubble d pixels tall
       is d * (width * aspectH) / (height * aspectW) pixels wide. E.g. 720x400
       at 4:3 -> 27/20 wider, 320x200 at 4:3 -> 6/5 wider, at 18:10 -> 8/9. */
    {
        unsigned aw = config->aspect == ASPECT_16_10 ? 16 :
                      config->aspect == ASPECT_4_3 ? 4 : 18;
        unsigned ah = config->aspect == ASPECT_4_3 ? 3 : 10;
        unsigned num = (unsigned)width * ah, den = (unsigned)height * aw;
        while (!(num & 1) && !(den & 1)) { num >>= 1; den >>= 1; }
        Sprites_SetWidthScale(num, den);
    }
    Sprites_SetDiameter(Config_BubbleDiameter(config, height));
    /* Allocate the bubble shape and drawing buffer before leaving text mode. */
    if (!Bubbles_Init(width, height,
                      config->bubbleCount ? config->bubbleCount : BUBBLES_MAX)) {
        Bubbles_Shutdown();
        Render_DestroyBackground();
        TextCap_Restore(&captured);
        printf("Not enough memory for bubbles this size. Try a smaller size.\r\n");
        return 2;
    }
    freeAfter = farcoreleft();
    if (!Gfx_Enter(config->mode)) {
        Bubbles_Shutdown();
        Render_DestroyBackground();
        TextCap_Restore(&captured);
        printf("Could not enter the selected VGA mode.\r\n");
        return 3;
    }

    Gfx_SetBubblePalette();
    Gfx_SetTextPalette(captured.rgb);
    Render_ApplyPalette();
    Bubbles_SetSpeed(config->speedPercent);
    pageCount = Gfx_PageCount();
    if (!config->bubbleCount) {
        /* Time a bubble on the plain screen, then fix the count for good. */
        Render_DrawBackground();
        Bubbles_SetTarget(autoBubbleCount(width, height,
                                          Config_BubbleDiameter(config, height)));
    }

    if (pageCount > 1) {
        Gfx_SetWritePage(1);
        Render_DrawBackground();
        Bubbles_Draw(1);
        Gfx_WaitVsync();
        Gfx_FlipPage(1);
        Gfx_SetWritePage(0);
        Render_DrawBackground();
        Bubbles_Draw(0);
        backPage = 0;
    } else {
        Render_DrawBackground();
        Bubbles_Draw(0);
        backPage = 0;
    }

    startTicks = biostime(0, 0L);
    /* Keep Mode X at its native rate until its page-flip workload is tuned. */
    frameLimiterStart(pageCount > 1 ? 0 : config->fpsLimit);
    for (;;) {
        if (autoTest) {
            if (frames >= (benchmark ? BENCHMARK_FRAMES : AUTO_TEST_FRAMES)) break;
        } else if (kbhit()) break;

        Bubbles_Update();
        if (pageCount > 1) {
            Gfx_SetWritePage(backPage);
            Bubbles_RestorePrevious(backPage, Render_RestoreRect, 1);
            Bubbles_Draw(backPage);
            Gfx_WaitVsync();
            Bubbles_UpdatePalette(); /* colour change during retrace */
            Gfx_FlipPage(backPage);
            backPage ^= 1;
        } else {
            Gfx_WaitVsync();
            Bubbles_UpdatePalette(); /* colour change during retrace */
            /* Build each changed area off-screen, then copy it: no flicker. */
            Bubbles_DrawComposited(Render_FetchRect);
        }
        frameLimiterWait();
        ++frames;
    }

    if (!autoTest) getch();
    elapsedTicks = biostime(0, 0L) - startTicks;
    Bubbles_Shutdown();
    Render_DestroyBackground();
    if (TextCap_Restore(&captured) != TEXTCAP_OK) {
        printf("Warning: VGA text restoration reported an error.\r\n");
        return 4;
    }
    if (benchmark) {
        unsigned long backgroundBytes = (unsigned long)width * height;
        unsigned long heapUsed = freeBefore >= freeAfter ? freeBefore - freeAfter : 0;
        fpsTenths = elapsedTicks ?
            (frames * 182UL + elapsedTicks / 2) / elapsedTicks : 0;
        printf("Frames: %lu  DOS ticks: %lu  average FPS: %lu.%lu\r\n",
               frames, elapsedTicks, fpsTenths / 10, fpsTenths % 10);
        printf("Bubbles out: %u of %u\r\n", Bubbles_Count(), Bubbles_Target());
        printf("Text image: %u bytes  background cache: %lu bytes  far heap used: %lu bytes\r\n",
               (unsigned)sizeof(captured), backgroundBytes, heapUsed);
    }
    return 0;
}

int main(int argc, char **argv)
{
    SaverConfig config;
    int autoTest, benchmark, settings;
    Config_Load(&config, "BUBBLES.CFG");
    if (!parseArguments(argc, argv, &config, &autoTest, &benchmark, &settings)) {
        printf("Usage: BUBBLES [/13|/X320|/X360|/640|/64016|/720|/72016] [/TEST|/BENCH|/SETTINGS]\r\n");
        return 1;
    }
    if (settings) return Settings_Run(&config, "BUBBLES.CFG");
    return runSaver(&config, autoTest, benchmark);
}
