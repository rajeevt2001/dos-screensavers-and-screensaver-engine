#ifndef CONFIG_H
#define CONFIG_H

#include "BUBBLES.H"
#include "GFXMODE.H"

typedef struct {
    int mode;
    unsigned bubbleCount;
    unsigned speedPercent;
    unsigned fpsLimit;
    unsigned aspect; /* ASPECT_*: display shape assumed for 720x400 modes. */
    unsigned bubbleSize; /* SIZE_*: bubble diameter */
} SaverConfig;

#define ASPECT_18_10 0 /* square pixels: round bubbles as drawn */
#define ASPECT_16_10 1 /* 720x400 squeezed into 16:10: bubbles 9/8 wider */
#define ASPECT_4_3   2 /* 720x400 on a 4:3 CRT: bubbles 27/20 wider */
#define ASPECT_COUNT 3

/* Bubble size: 1x is a Windows 7 bubble on a 1920x1080 screen (176 px). */
#define SIZE_AUTO    0 /* 0.5x on 400-line modes, 0.25x on 200-line modes */
#define SIZE_1X      1 /* 176 px */
#define SIZE_HALF    2 /* 88 px */
#define SIZE_QUARTER 3 /* 44 px */
#define SIZE_COUNT   4

unsigned Config_BubbleDiameter(const SaverConfig *config, int screenHeight);

void Config_Defaults(SaverConfig *config);
void Config_Load(SaverConfig *config, const char *path);
int Config_Save(const SaverConfig *config, const char *path);

#endif
