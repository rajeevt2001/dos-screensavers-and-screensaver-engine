/* Bubbles settings page: the same page as FIREWORK, MATRIX and the other
   savers (SETUI.H, mouse and keyboard, Display / Graphics / Other tabs).
   The saver's own values stay in BUBBLES.CFG (CONFIG.C); the page's look
   (hover, colors, line characters) is kept in BUBSET.CFG next to the EXE. */
#include <conio.h>
#include <dos.h>
#include <stdio.h>
#include <string.h>
#include "SETTINGS.H"
#include "SETUI.H"

static const char *const modeNames[] = {
    "320x200", "320x240 Mode X", "360x200 Mode X", "640x400, 256 colors",
    "640x400, 16 colors", "720x400 256 experim.", "720x400 16 experim."
};
static const int modeOf[] = {
    GFX_MODE13, GFX_MODEX320, GFX_MODEX360, GFX_MODE640_256,
    GFX_MODE640_16, GFX_MODE720_256, GFX_MODE720_16
};
static const char *const aspectNames[] = { "18:10 (square pixels)", "16:10", "4:3" };
static const char *const sizeNames[] = {
    "Auto (0.5x / 0.25x)", "1x (176 px)", "0.5x (88 px)", "0.25x (44 px)"
};
static const char *const speedNames[] = {
    "25%", "50%", "75%", "100%", "125%", "150%", "175%", "200%"
};
#define FPS_CHOICES 23                  /* Off, 15, 20 ... 120 FPS */
static char countText[BUBBLES_MAX][4], fpsText[FPS_CHOICES][8];
static const char *countNames[BUBBLES_MAX + 1], *fpsNames[FPS_CHOICES];
static const char *const unusedNames[] = { "" };

/* Display tab: fields 0..2. Other tab: fields 4..6. */
static Setting fields[8] = {
    {"Video mode", modeNames, CHOICE_COUNT(modeNames)},
    {"Screen aspect", aspectNames, CHOICE_COUNT(aspectNames)},
    {"Bubble size", sizeNames, CHOICE_COUNT(sizeNames)},
    {"", unusedNames, 1},
    {"Bubble count", 0, BUBBLES_MAX + 1},
    {"Bubble speed", speedNames, CHOICE_COUNT(speedNames)},
    {"Frame cap", 0, FPS_CHOICES},
    {"", unusedNames, 1}
};

static void makeChoices(void)
{
    unsigned i;
    countNames[0] = "Auto (24 FPS)";
    for (i = 1; i <= BUBBLES_MAX; ++i) {
        sprintf(countText[i - 1], "%u", i);
        countNames[i] = countText[i - 1];
    }
    fpsNames[0] = "Off";
    for (i = 1; i < FPS_CHOICES; ++i) {
        sprintf(fpsText[i], "%u FPS", 10 + 5 * i);
        fpsNames[i] = fpsText[i];
    }
    fields[4].choices = countNames;
    fields[6].choices = fpsNames;
}

static void toValues(const SaverConfig *c, unsigned *v)
{
    unsigned i;
    v[0] = 0;
    for (i = 0; i < CHOICE_COUNT(modeOf); ++i)
        if (modeOf[i] == c->mode) v[0] = i;
    v[1] = c->aspect < ASPECT_COUNT ? c->aspect : 0;
    v[2] = c->bubbleSize < SIZE_COUNT ? c->bubbleSize : 0;
    v[3] = v[7] = 0;
    v[4] = c->bubbleCount <= BUBBLES_MAX ? c->bubbleCount : 0;
    v[5] = c->speedPercent >= 25 && c->speedPercent <= 200 ? c->speedPercent / 25 - 1 : 3;
    v[6] = c->fpsLimit < 15 ? 0 : c->fpsLimit > 120 ? FPS_CHOICES - 1 : (c->fpsLimit - 10) / 5;
}

static void fromValues(const unsigned *v, SaverConfig *c)
{
    c->mode = modeOf[v[0]];
    c->aspect = v[1];
    c->bubbleSize = v[2];
    c->bubbleCount = v[4];
    c->speedPercent = (v[5] + 1) * 25;
    c->fpsLimit = v[6] ? 10 + 5 * v[6] : 0;
}

int Settings_Run(SaverConfig *config, const char *path)
{
    SettingsPaths paths;
    unsigned values[SETTING_COUNT] = { 0, 0, 0, 0, 0, 3, 0, 0, UI_DEFAULTS };
    SaverConfig edited = *config;
    makeChoices();
    settingsPaths(&paths, _argv[0], "BUBSET");
    loadSettings(&paths, fields, values);         /* the page's look */
    toValues(config, values);                     /* the saver's values */
    if (!editSettings("BUBBLES", &paths, fields, values))
        return 0;
    fromValues(values, &edited);
    if (!Config_Save(&edited, path)) {
        puts("Could not save BUBBLES.CFG. Check the disk.");
        return 1;
    }
    *config = edited;
    puts("Settings saved.");
    return 0;
}
