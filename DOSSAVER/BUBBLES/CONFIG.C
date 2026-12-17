/* Small DOS text configuration for the integrated screensaver. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "CONFIG.H"

static char *trim(char *text)
{
    char *end;
    while (*text && isspace((unsigned char)*text)) ++text;
    end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) --end;
    *end = '\0';
    return text;
}

void Config_Defaults(SaverConfig *config)
{
    config->mode = GFX_MODE13;
    config->bubbleCount = 0; /* AUTO: as many as hold 24 FPS */
    config->speedPercent = 100;
    config->fpsLimit = 30;
    config->aspect = ASPECT_4_3;   /* a usual CRT */
    config->bubbleSize = SIZE_AUTO;
}

unsigned Config_BubbleDiameter(const SaverConfig *config, int screenHeight)
{
    unsigned d;
    if (config->bubbleSize == SIZE_1X) d = 176;
    else if (config->bubbleSize == SIZE_HALF) d = 88;
    else if (config->bubbleSize == SIZE_QUARTER) d = 44;
    else d = screenHeight >= 400 ? 88 : 44;
    /* Leave room to move: at most 9/10 of the screen height. */
    if (d > (unsigned)screenHeight * 9 / 10) d = (unsigned)screenHeight * 9 / 10;
    return d;
}

void Config_Load(SaverConfig *config, const char *path)
{
    FILE *fp;
    char line[96];
    Config_Defaults(config);
    fp = fopen(path, "rt");
    if (!fp) return;
    while (fgets(line, sizeof(line), fp)) {
        char *key = trim(line);
        char *value;
        char *equals;
        int number;
        if (!*key || *key == '#' || *key == ';') continue;
        equals = strchr(key, '=');
        if (!equals) continue;
        *equals++ = '\0';
        key = trim(key);
        value = trim(equals);
        if (stricmp(key, "MODE") == 0) {
            if (stricmp(value, "X360") == 0 || stricmp(value, "360") == 0)
                config->mode = GFX_MODEX360;
            else if (stricmp(value, "X320") == 0 || stricmp(value, "320X240") == 0)
                config->mode = GFX_MODEX320;
            else if (stricmp(value, "640256") == 0 || stricmp(value, "640X400-256") == 0)
                config->mode = GFX_MODE640_256;
            else if (stricmp(value, "64016") == 0 || stricmp(value, "640X400-16") == 0)
                config->mode = GFX_MODE640_16;
            else if (stricmp(value, "720256") == 0 || stricmp(value, "720X400-256") == 0)
                config->mode = GFX_MODE720_256;
            else if (stricmp(value, "72016") == 0 || stricmp(value, "720X400-16") == 0)
                config->mode = GFX_MODE720_16;
            else if (stricmp(value, "13") == 0 || stricmp(value, "320") == 0)
                config->mode = GFX_MODE13;
        } else if (stricmp(key, "BUBBLES") == 0) {
            number = atoi(value);
            if (stricmp(value, "AUTO") == 0)
                config->bubbleCount = 0;
            else if (number >= 1 && number <= BUBBLES_MAX)
                config->bubbleCount = (unsigned)number;
        } else if (stricmp(key, "SPEED") == 0) {
            number = atoi(value);
            if (number >= 25 && number <= 200)
                config->speedPercent = (unsigned)number;
        } else if (stricmp(key, "FPS") == 0) {
            number = atoi(value);
            if (number >= 0 && number <= 120)
                config->fpsLimit = (unsigned)number;
        } else if (stricmp(key, "ASPECT") == 0) {
            if (strcmp(value, "16:10") == 0) config->aspect = ASPECT_16_10;
            else if (strcmp(value, "4:3") == 0) config->aspect = ASPECT_4_3;
            else if (strcmp(value, "18:10") == 0) config->aspect = ASPECT_18_10;
        } else if (stricmp(key, "SIZE") == 0) {
            if (strcmp(value, "1") == 0 || stricmp(value, "1X") == 0) config->bubbleSize = SIZE_1X;
            else if (strcmp(value, "0.5") == 0 || stricmp(value, "0.5X") == 0) config->bubbleSize = SIZE_HALF;
            else if (strcmp(value, "0.25") == 0 || stricmp(value, "0.25X") == 0) config->bubbleSize = SIZE_QUARTER;
            else if (stricmp(value, "AUTO") == 0) config->bubbleSize = SIZE_AUTO;
        }
    }
    fclose(fp);
}

int Config_Save(const SaverConfig *config, const char *path)
{
    FILE *fp;
    const char *mode;
    int failed = 0;
    if (config->mode == GFX_MODEX360) mode = "X360";
    else if (config->mode == GFX_MODEX320) mode = "X320";
    else if (config->mode == GFX_MODE640_256) mode = "640256";
    else if (config->mode == GFX_MODE640_16) mode = "64016";
    else if (config->mode == GFX_MODE720_256) mode = "720256";
    else if (config->mode == GFX_MODE720_16) mode = "72016";
    else mode = "13";
    fp = fopen(path, "wt");
    if (!fp) return 0;
    if (fprintf(fp, "; DOS bubbles saver settings\n") < 0 ||
        fprintf(fp, "MODE=%s\n", mode) < 0 ||
        (config->bubbleCount ?
             fprintf(fp, "BUBBLES=%u\n", config->bubbleCount) :
             fprintf(fp, "BUBBLES=AUTO\n")) < 0 ||
        fprintf(fp, "SPEED=%u\n", config->speedPercent) < 0 ||
        fprintf(fp, "FPS=%u\n", config->fpsLimit) < 0 ||
        fprintf(fp, "ASPECT=%s\n",
                config->aspect == ASPECT_16_10 ? "16:10" :
                config->aspect == ASPECT_4_3 ? "4:3" : "18:10") < 0 ||
        fprintf(fp, "SIZE=%s\n",
                config->bubbleSize == SIZE_1X ? "1X" :
                config->bubbleSize == SIZE_HALF ? "0.5X" :
                config->bubbleSize == SIZE_QUARTER ? "0.25X" : "AUTO") < 0)
        failed = 1;
    if (fclose(fp) != 0) failed = 1;
    return !failed;
}
