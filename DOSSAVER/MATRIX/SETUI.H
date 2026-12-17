#ifndef SETUI_H
#define SETUI_H

/* MATRIX's copy of ..\SAVECFG.H (the FIREWORK settings page), extended:
   8 main settings; the Display tab shows 3 rows (display mode, the
   resolution list of that mode, aspect) and the Other tab 4 rows.
   Include conio.h, dos.h and stdio.h first. */
#include <bios.h>
#include <io.h>
#include <string.h>

enum {
    HOVER_SETTING = 8, COLOR_SETTING, ASCII_SETTING,
    BACKGROUND_SETTING, FOREGROUND_SETTING, SELECTION_SETTING, CRITICAL_SETTING,
    SETTING_COUNT
};
#define UI_DEFAULTS 1, 1, 1, 0, 7, 1, 4
#define CFG_PATH_SIZE 128
#define CHOICE_COUNT(choices) (sizeof(choices) / sizeof((choices)[0]))

typedef struct {
    const char *label;
    const char *const *choices;
    unsigned count;
} Setting;

typedef struct {
    char path[CFG_PATH_SIZE];
    char temporary[CFG_PATH_SIZE];
    char backup[CFG_PATH_SIZE];
} SettingsPaths;

static const unsigned uiDefaults[] = {UI_DEFAULTS};

static void settingsPaths(SettingsPaths *paths, const char *program, const char *name)
{
    const char *p;
    unsigned directory = 0;
    for (p = program; *p; ++p)
        if (*p == '\\' || *p == '/' || *p == ':')
            directory = p - program + 1;
    if (directory + strlen(name) + 5 > sizeof(paths->path))
        directory = 0;
    memcpy(paths->path, program, directory);
    strcpy(paths->path + directory, name);
    strcpy(paths->temporary, paths->path);
    strcpy(paths->backup, paths->path);
    strcat(paths->path, ".CFG");
    strcat(paths->temporary, ".CTM");
    strcat(paths->backup, ".CBK");
}

static int readSettings(const char *path, const Setting *fields, unsigned *values)
{
    FILE *file = fopen(path, "rt");
    unsigned loaded[SETTING_COUNT], i;
    long value;
    int scanned;
    if (!file)
        return 0;
    for (i = 0; i < SETTING_COUNT; ++i) {
        scanned = fscanf(file, "%ld", &value);
        if ((i == HOVER_SETTING || i == COLOR_SETTING) &&
            scanned == EOF && feof(file) && !ferror(file)) {
            for (; i < SETTING_COUNT; ++i)
                loaded[i] = uiDefaults[i - HOVER_SETTING];
            break;
        }
        if (scanned != 1 || value < 0 ||
            value >= (i < HOVER_SETTING ? fields[i].count : i < BACKGROUND_SETTING ? 2 : 8)) {
            fclose(file);
            return 0;
        }
        loaded[i] = (unsigned)value;
    }
    fclose(file);
    memcpy(values, loaded, sizeof(loaded));
    return 1;
}

static void loadSettings(const SettingsPaths *paths, const Setting *fields, unsigned *values)
{
    if (!readSettings(paths->path, fields, values))
        readSettings(paths->backup, fields, values);
}

static int saveSettings(const SettingsPaths *paths, const unsigned *values)
{
    FILE *file = fopen(paths->temporary, "wt");
    unsigned i;
    int failed = 0, moved;
    if (!file)
        return 0;
    for (i = 0; i < SETTING_COUNT; ++i)
        if (fprintf(file, "%u\n", values[i]) < 0)
            failed = 1;
    if (fclose(file) != 0)
        failed = 1;
    if (!failed) {
        /* Keep the previous settings available if replacement fails. */
        if (access(paths->path, 0) == 0) {
            remove(paths->backup);
            moved = rename(paths->path, paths->backup) == 0;
            if (!moved)
                failed = 1;
        } else {
            moved = 0;
        }
        if (!failed) {
            if (rename(paths->temporary, paths->path) == 0) {
                remove(paths->backup);
                return 1;
            }
            if (moved)
                rename(paths->backup, paths->path);
        }
    }
    remove(paths->temporary);
    return 0;
}

static int settingsKey(void)
{
    unsigned key = bioskey(0);
    unsigned character = key & 255;
    return character == 0 || character == 0xE0 ? 0x100 | (key >> 8) : character;
}

/* Mode 3 text cells use a CP437 character followed by its color attribute. */
static unsigned char settingsScreen[25][80][2];
/* Two tabs shown: Display (tab 0) and Other (tab 2); the Graphics tab
   (tab 1, the page's own look) is hidden. */
static const unsigned tabLeft[] = {1, 11};
static const unsigned dividers[] = {10, 17, 71};
#define BUTTON_ROW 22
#define SAVE_LEFT 61
#define CANCEL_LEFT 49
#define SETTINGS_HIGHLIGHT 0x1F
#define SETTINGS_CRITICAL 0x4F
static unsigned settingsNormal, settingsHighlight, settingsCritical;
static int settingsExtended;
static const char saveLabel[] = " Save Settings ";
static const char cancelLabel[] = " Cancel ";

enum {
    TARGET_NONE = -1,
    TARGET_DISPLAY, TARGET_GRAPHICS, TARGET_OTHER,
    TARGET_FIRST_ROW, TARGET_SECOND_ROW, TARGET_THIRD_ROW, TARGET_FOURTH_ROW,
    TARGET_CLOSE, TARGET_BACK, TARGET_CANCEL, TARGET_SAVE,
    TARGET_HOVER_OFF, TARGET_HOVER_ON, TARGET_COLOR, TARGET_ANSI, TARGET_ASCII,
    TARGET_THEME
};

typedef struct {
    unsigned left, top, right, bottom;
} SettingsTarget;

static const SettingsTarget settingsTargets[] = {
    {1, 3, 9, 3}, {11, 3, 16, 3}, {99, 99, 99, 99},
    {2, 8, 55, 8}, {2, 10, 55, 10}, {2, 12, 55, 12}, {2, 14, 55, 14},
    {76, 1, 78, 1}, {72, 3, 78, 3},
    {CANCEL_LEFT, BUTTON_ROW - 1, CANCEL_LEFT + sizeof(cancelLabel), BUTTON_ROW + 1},
    {SAVE_LEFT, BUTTON_ROW - 1, SAVE_LEFT + sizeof(saveLabel), BUTTON_ROW + 1},
    {4, 7, 10, 7},
    {4, 8, 9, 8},
    {2, 10, 17, 10},
    {4, 13, 25, 13},
    {4, 14, 25, 14},
    {28, 17, 36, 17},
    {39, 17, 47, 17},
    {50, 17, 57, 17},
    {60, 17, 68, 17},
    {71, 17, 77, 17},
    {28, 18, 36, 18},
    {39, 18, 47, 18},
    {50, 18, 57, 18},
    {60, 18, 68, 18},
    {71, 18, 77, 18},
    {28, 19, 36, 19},
    {39, 19, 47, 19},
    {50, 19, 57, 19},
    {60, 19, 68, 19},
    {71, 19, 77, 19},
    {28, 20, 36, 20},
    {39, 20, 47, 20},
    {50, 20, 57, 20},
    {60, 20, 68, 20},
    {71, 20, 77, 20},
};

static unsigned settingsRows(unsigned tab, const unsigned *values)
{
    return tab == 1 ? (values[COLOR_SETTING] ? 7 : 5) : tab == 0 ? 3 : 4;
}

/* Set by the program: 0 for a choice this PC cannot use (skipped). */
static int (*settingAvailable)(unsigned field, unsigned value);

static void stepSetting(const Setting *fields, unsigned *values,
                        unsigned field, int back)
{
    unsigned n = fields[field].count, k;
    for (k = 0; k < n; ++k) {
        values[field] = (values[field] + (back ? n - 1 : 1)) % n;
        if (!settingAvailable || settingAvailable(field, values[field]))
            break;
    }
}

/* Which setting row `selected` of tab 0 or 2 edits: the Display tab shows
   the text or the graphics resolution list, following the display mode. */
static unsigned fieldFor(unsigned tab, unsigned selected, const unsigned *values)
{
    if (tab == 0)
        return selected == 0 ? 0 : selected == 1 ? (values[0] ? 2 : 1) : 3;
    return 4 + selected;
}

static int settingsTargetAt(unsigned x, unsigned y, unsigned tab, const unsigned *values)
{
    unsigned i;
    const SettingsTarget *area;
    for (i = 0; i < CHOICE_COUNT(settingsTargets); ++i) {
        if (i >= TARGET_FIRST_ROW && i <= TARGET_FOURTH_ROW &&
            (tab == 1 || i - TARGET_FIRST_ROW >= settingsRows(tab, values)))
            continue;
        if (i >= TARGET_HOVER_OFF && (tab != 1 ||
            (!values[COLOR_SETTING] && i >= TARGET_THEME + 10)))
            continue;
        if (!values[COLOR_SETTING] && i >= TARGET_THEME && (i - TARGET_THEME) % 5 >= 2)
            continue;
        area = &settingsTargets[i];
        if (x >= area->left && x <= area->right && y >= area->top && y <= area->bottom)
            return i;
    }
    return TARGET_NONE;
}

static unsigned hoverAttribute(int target)
{
    return target == TARGET_CLOSE || target == TARGET_BACK || target == TARGET_CANCEL ?
           settingsCritical : settingsHighlight;
}

static void paintSettingsHover(int target, int highlighted)
{
    const SettingsTarget *area;
    unsigned char cells[80][2];
    unsigned x, y, width;
    if (target == TARGET_NONE)
        return;
    area = &settingsTargets[target];
    width = area->right - area->left + 1;
    for (y = area->top; y <= area->bottom; ++y) {
        memcpy(cells, settingsScreen[y][area->left], width * sizeof(cells[0]));
        if (highlighted)
            for (x = 0; x < width; ++x)
                cells[x][1] = hoverAttribute(target);
        puttext(area->left + 1, y + 1, area->right + 1, y + 1, cells);
    }
}

static void settingsCursorGlyph(const unsigned char far *glyph)
{
    struct REGPACK regs;
    memset(&regs, 0, sizeof(regs));
    regs.r_ax = 0x1100;
    regs.r_bx = 0x1000;
    regs.r_cx = 1;
    regs.r_dx = 0x0D;
    regs.r_es = FP_SEG(glyph);
    regs.r_bp = FP_OFF(glyph);
    intr(0x10, &regs);
}

static const unsigned char far *startSettingsMouse(void)
{
    /* PAL's 8x16 arrow, loaded into the same text character slot. */
    static const unsigned char arrow[16] = {
        0x00, 0x00, 0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC,
        0xFE, 0xFF, 0xFF, 0xF8, 0xEC, 0xCC, 0x86, 0x02
    };
    union REGS mouse;
    struct REGPACK font;
    void interrupt (*driver)(void) = getvect(0x33);
    if (!driver || *(unsigned char far *)driver == 0xCF)
        return 0;
    mouse.x.ax = 0;
    int86(0x33, &mouse, &mouse);
    if (mouse.x.ax != 0xFFFFu)
        return 0;
    mouse.x.ax = 7;
    mouse.x.cx = 0;
    mouse.x.dx = 639;
    int86(0x33, &mouse, &mouse);
    mouse.x.ax = 8;
    mouse.x.cx = 0;
    mouse.x.dx = 199;
    int86(0x33, &mouse, &mouse);
    memset(&font, 0, sizeof(font));
    font.r_ax = 0x1130;
    font.r_bx = 0x0600;
    intr(0x10, &font);
    if (!font.r_es && !font.r_bp)
        return 0;
    settingsCursorGlyph(arrow);
    return (const unsigned char far *)MK_FP(font.r_es, font.r_bp) + 0x0D * 16;
}

static void restoreSettingsCell(int x, int y, int hover)
{
    unsigned char cell[2];
    if (x >= 0) {
        cell[0] = settingsScreen[y][x][0];
        cell[1] = hover == TARGET_NONE ? settingsScreen[y][x][1] : hoverAttribute(hover);
        puttext(x + 1, y + 1, x + 1, y + 1, cell);
    }
}

static int settingsInput(int mouseEnabled, const unsigned *values, int *mouseDown,
                         unsigned *tab, unsigned *selected)
{
    unsigned char cursor[2] = {0x0D, 15};
    union REGS regs;
    int x, y, previousX = -1, previousY = -1, pressed, key = 0;
    int target, hover, previousHover = TARGET_NONE;
    if (!mouseEnabled)
        return settingsKey();
    for (;;) {
        regs.x.ax = 3;
        int86(0x33, &regs, &regs);
        x = regs.x.cx / 8;
        y = regs.x.dx / 8;
        pressed = (regs.x.bx & 1) != 0;
        if (x >= 80 || y >= 25) x = -1;
        target = settingsTargetAt(x, y, *tab, values);
        hover = values[HOVER_SETTING] ? target : TARGET_NONE;
        if (x != previousX || y != previousY) {
            restoreSettingsCell(previousX, previousY, previousHover);
            if (hover != previousHover) {
                paintSettingsHover(previousHover, 0);
                paintSettingsHover(hover, 1);
            }
            if (x >= 0) {
                cursor[1] = hover == TARGET_NONE ? settingsScreen[y][x][1] : hoverAttribute(hover);
                cursor[1] = (cursor[1] & 0xF0) | (cursor[1] >= 0x70 ? 0 : 15);
                puttext(x + 1, y + 1, x + 1, y + 1, cursor);
            }
            previousX = x;
            previousY = y;
            previousHover = hover;
        }
        if (bioskey(1)) {
            key = settingsKey();
            break;
        }
        if (pressed && !*mouseDown && target != TARGET_NONE) {
            *mouseDown = pressed;
            if (target == TARGET_CLOSE || target == TARGET_BACK || target == TARGET_CANCEL)
                key = 27;
            else if (target == TARGET_SAVE)
                key = 13;
            else if (target <= TARGET_OTHER) {
                *tab = target == TARGET_GRAPHICS ? 2 : target;   /* 2nd tab: Other */
                *selected = 0;
            } else if (target <= TARGET_FOURTH_ROW) {
                *selected = target - TARGET_FIRST_ROW;
                if (x == 26) key = 0x14B;
                else if (x == 55) key = 0x14D;
            } else {
                static const unsigned focus[] = {0, 0, 1, 2, 2};
                *selected = target < TARGET_THEME ? focus[target - TARGET_HOVER_OFF] :
                            3 + (target - TARGET_THEME) / 5;
                key = 0x200 + target;
            }
            break;
        }
        *mouseDown = pressed;
        delay(10);
    }
    restoreSettingsCell(previousX, previousY, previousHover);
    paintSettingsHover(previousHover, 0);
    return key;
}

static void settingsCell(unsigned x, unsigned y, unsigned ch, unsigned attribute)
{
    if (!settingsExtended) {
        if (ch == 179) ch = '|';
        else if (ch == 196) ch = '-';
        else if (ch >= 191 && ch <= 218) ch = '+';
    }
    if (attribute == SETTINGS_HIGHLIGHT) attribute = settingsHighlight;
    else if (attribute == SETTINGS_CRITICAL) attribute = settingsCritical;
    else if (attribute == 15) attribute = (settingsNormal & 0xF0) |
                                         (settingsNormal >= 0x70 ? 0 : 15);
    else attribute = settingsNormal;
    settingsScreen[y][x][0] = ch;
    settingsScreen[y][x][1] = attribute;
}

static void settingsText(unsigned x, unsigned y, const char *text, unsigned attribute)
{
    while (*text && x < 79)
        settingsCell(x++, y, (unsigned char)*text++, attribute);
}

static void settingsButton(unsigned left, const char *label)
{
    unsigned x, right = left + strlen(label) + 1;
    settingsCell(left, BUTTON_ROW - 1, 218, 7);
    settingsCell(right, BUTTON_ROW - 1, 191, 7);
    settingsCell(left, BUTTON_ROW + 1, 192, 7);
    settingsCell(right, BUTTON_ROW + 1, 217, 7);
    settingsCell(left, BUTTON_ROW, 179, 7);
    settingsCell(right, BUTTON_ROW, 179, 7);
    for (x = left + 1; x < right; ++x) {
        settingsCell(x, BUTTON_ROW - 1, 196, 7);
        settingsCell(x, BUTTON_ROW + 1, 196, 7);
    }
    settingsText(left + 1, BUTTON_ROW, label, 15);
}

static void settingsTheme(const unsigned *values)
{
    unsigned bg = values[BACKGROUND_SETTING], fg = values[FOREGROUND_SETTING];
    unsigned sel = values[SELECTION_SETTING], crit = values[CRITICAL_SETTING];
    if (!values[COLOR_SETTING]) {
        bg = bg == 7 ? 7 : 0;
        fg = bg == 7 ? 0 : 7;
        sel = crit = fg;
    }
    settingsNormal = (bg << 4) | fg;
    settingsHighlight = (sel << 4) | (sel == 7 ? 0 : 15);
    settingsCritical = (crit << 4) | (crit == 7 ? 0 : 15);
    settingsExtended = values[ASCII_SETTING];
}

static void drawGraphicsSettings(const unsigned *values, unsigned selected)
{
    static const char *const labels[] = {
        "Background Color(BG)", "Foreground Color(FG)",
        "Selection  Color(BG)", "Critical   Color(BG)"
    };
    static const char *const colors[] = {"Black", "White", "Blue", "Green", "Red"};
    unsigned row, i, value, x, count;
    char line[32];
    char radio = settingsExtended ? 7 : '*';
    char check = settingsExtended ? (char)0xFB : 'V';
    settingsText(2, 6, "Hover Effects:", 7);
    sprintf(line, "(%c) Off", values[HOVER_SETTING] ? ' ' : radio);
    settingsText(4, 7, line, selected == 0 && !values[HOVER_SETTING] ? SETTINGS_HIGHLIGHT : 7);
    sprintf(line, "(%c) On", values[HOVER_SETTING] ? radio : ' ');
    settingsText(4, 8, line, selected == 0 && values[HOVER_SETTING] ? SETTINGS_HIGHLIGHT : 7);
    sprintf(line, "Enable Color [%c]", values[COLOR_SETTING] ? check : ' ');
    settingsText(2, 10, line, selected == 1 ? SETTINGS_HIGHLIGHT : 7);
    settingsText(2, 12, "ANSI vs Unicode compatibility Mode:", 7);
    sprintf(line, "(%c) Standard ANSI Mode", settingsExtended ? ' ' : radio);
    settingsText(4, 13, line, selected == 2 && !settingsExtended ? SETTINGS_HIGHLIGHT : 7);
    sprintf(line, "(%c) Extended ASCII Mode", settingsExtended ? radio : ' ');
    settingsText(4, 14, line, selected == 2 && settingsExtended ? SETTINGS_HIGHLIGHT : 7);
    settingsText(2, 16, "Theme Settings:", 7);
    count = values[COLOR_SETTING] ? 5 : 2;
    for (row = 0; row < settingsRows(1, values) - 3; ++row) {
        value = values[BACKGROUND_SETTING + row];
        if (count == 2)
            value = row == 0 ? settingsNormal >> 4 : settingsNormal & 7;
        settingsText(4, 17 + row, labels[row], selected == 3 + row ? SETTINGS_HIGHLIGHT : 7);
        settingsText(25, 17 + row, "-", 7);
        for (i = 0; i < count; ++i) {
            x = settingsTargets[TARGET_THEME + i].left;
            if (i < 2)
                sprintf(line, "%s (%c)", colors[i], value == (i == 0 ? 0 : 7) ? radio : ' ');
            else
                sprintf(line, "%s [%c]", colors[i], value & (1 << (i - 2)) ? check : ' ');
            settingsText(x, 17 + row, line, 7);
            if (i + 1 < count)
                settingsText(x + strlen(line), 17 + row, ",", 7);
        }
    }
}

static void setThemeColor(unsigned *values, unsigned field, unsigned color)
{
    unsigned other;
    values[field] = color;
    if (field == BACKGROUND_SETTING || field == FOREGROUND_SETTING) {
        other = field == BACKGROUND_SETTING ? FOREGROUND_SETTING : BACKGROUND_SETTING;
        if (values[other] == color)
            values[other] = color == 7 ? 0 : 7;
    }
}

static void changeGraphicsSetting(unsigned *values, unsigned selected, int key)
{
    unsigned field, choice, color;
    if (selected < 3) {
        field = HOVER_SETTING + selected;
        if (key >= 0x200 && field != COLOR_SETTING)
            values[field] = key == 0x200 + TARGET_HOVER_ON || key == 0x200 + TARGET_ASCII;
        else
            values[field] = !values[field];
        if (field == COLOR_SETTING && !values[field]) {
            color = values[BACKGROUND_SETTING] == 7 ? 7 : 0;
            values[BACKGROUND_SETTING] = color;
            values[FOREGROUND_SETTING] = color == 7 ? 0 : 7;
        }
    } else {
        field = BACKGROUND_SETTING + selected - 3;
        if (key >= 0x200) {
            choice = (key - 0x200 - TARGET_THEME) % 5;
            color = choice < 2 ? choice * 7 : values[field] ^ (1 << (choice - 2));
        } else if (!values[COLOR_SETTING]) {
            color = values[field] == 7 ? 0 : 7;
        } else {
            color = (values[field] + (key == 0x14B ? 7 : 1)) % 8;
        }
        setThemeColor(values, field, color);
    }
}

static void drawSettings(const char *title, const SettingsPaths *paths,
                         const Setting *fields, const unsigned *values,
                         unsigned tab, unsigned selected, unsigned mode, int failed)
{
    static const char *const tabs[] = {"Display", "Other"};
    unsigned x, y, i, field;
    char line[80];
    settingsTheme(values);
    for (y = 0; y < 25; ++y)
        for (x = 0; x < 80; ++x)
            settingsCell(x, y, ' ', 7);

    for (x = 1; x < 79; ++x) {
        settingsCell(x, 0, 196, 7);
        settingsCell(x, 2, 196, 7);
        settingsCell(x, 4, 196, 7);
        settingsCell(x, 24, 196, 7);
    }
    for (y = 1; y < 24; ++y) {
        settingsCell(0, y, 179, 7);
        settingsCell(79, y, 179, 7);
    }
    settingsCell(0, 0, 218, 7);
    settingsCell(79, 0, 191, 7);
    settingsCell(0, 24, 192, 7);
    settingsCell(79, 24, 217, 7);
    settingsCell(0, 2, 195, 7);
    settingsCell(79, 2, 180, 7);
    settingsCell(0, 4, 195, 7);
    settingsCell(79, 4, 180, 7);
    settingsCell(11, 0, 194, 7);
    settingsCell(11, 1, 179, 7);
    settingsCell(11, 2, 193, 7);
    settingsCell(75, 0, 194, 7);
    settingsCell(75, 1, 179, 7);
    settingsCell(75, 2, 193, 7);
    for (i = 0; i < CHOICE_COUNT(dividers); ++i) {
        settingsCell(dividers[i], 2, 194, 7);
        settingsCell(dividers[i], 3, 179, 7);
        settingsCell(dividers[i], 4, 193, 7);
    }
    settingsText(2, 1, "Settings", 7);
    settingsText(13, 1, title, 7);
    settingsText(77, 1, "X", 7);
    settingsText(72, 3, settingsExtended ? "\x1b Back" : "< Back", 7);
    for (i = 0; i < CHOICE_COUNT(tabs); ++i) {
        settingsText(tabLeft[i] + 1, 3, tabs[i], i == (tab == 2) ? SETTINGS_HIGHLIGHT : 7);
        if (i == (tab == 2)) {
            for (x = tabLeft[i]; x < dividers[i]; ++x)
                settingsCell(x, 4, ' ', 7);
            settingsCell(tabLeft[i] - 1, 4, i == 0 ? 179 : 217, 7);
            settingsCell(dividers[i], 4, 192, 7);
        }
    }

    if (tab == 0) {
        sprintf(line, "Current Display Mode: 0x%X (%u)", mode, mode);
        settingsText(2, 6, line, 7);
    }
    if (tab == 1) {
        drawGraphicsSettings(values, selected);
    } else {
        for (i = 0; i < settingsRows(tab, values); ++i) {
            field = fieldFor(tab, i, values);
            sprintf(line, "%c %-20s  < %-27s>",
                    i == selected ? '>' : ' ', fields[field].label,
                    fields[field].choices[values[field]]);
            if (settingAvailable && !settingAvailable(field, values[field]))
                sprintf(line + 26, "%-27s>", "(not on this card)");
            settingsText(2, 8 + i * 2, line, i == selected ? SETTINGS_HIGHLIGHT : 7);
        }
        if (tab == 2) {
            settingsText(2, 17, "Settings file", 15);
            settingsText(2, 18, paths->path, 7);
        }
    }

    settingsButton(CANCEL_LEFT, cancelLabel);
    settingsButton(SAVE_LEFT, saveLabel);
    if (failed)
        settingsText(2, 5, "Could not save settings. Check the destination disk.", SETTINGS_CRITICAL);
    puttext(1, 1, 80, 25, settingsScreen);
}

static int editSettings(const char *title, const SettingsPaths *paths,
                        const Setting *fields, unsigned *values)
{
    union REGS regs;
    unsigned tab = 0, selected = 0, field, mode;
    int key, failed = 0, result = 0, mouseDown = 1;
    const unsigned char far *originalGlyph;
    regs.x.ax = 0x0F00;
    int86(0x10, &regs, &regs);
    mode = regs.h.al;
    textmode(C80);
    _setcursortype(_NOCURSOR);
    originalGlyph = startSettingsMouse();
    for (;;) {
        drawSettings(title, paths, fields, values, tab, selected, mode, failed);
        key = settingsInput(originalGlyph != 0, values, &mouseDown, &tab, &selected);
        if (key == 27 || key == 'x' || key == 'X')
            break;
        field = fieldFor(tab, selected, values);
        if (key == 13) {
            if (saveSettings(paths, values)) {
                result = 1;
                break;
            }
            failed = 1;
        } else if (key == 9 || key == 0x10F) {
            tab = tab ? 0 : 2;
            selected = 0;
        } else {
            if (key == 0x148)
                selected = (selected + settingsRows(tab, values) - 1) % settingsRows(tab, values);
            else if (key == 0x150)
                selected = (selected + 1) % settingsRows(tab, values);
            else if (tab == 1 && (key == 0x14B || key == 0x14D || key >= 0x200))
                changeGraphicsSetting(values, selected, key);
            else if (key == 0x14B || key == 0x14D)
                stepSetting(fields, values, field, key == 0x14B);
        }
    }
    if (originalGlyph)
        settingsCursorGlyph(originalGlyph);
    _setcursortype(_NORMALCURSOR);
    textattr(7);
    clrscr();
    if (result)
        puts("Settings saved.");
    return 0;
}

#endif
