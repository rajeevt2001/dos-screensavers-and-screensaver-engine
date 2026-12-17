/* SSSET.EXE - main screen of the screensaver engine (SSENGINE with no
   arguments runs it). Laid out like PAL.EXE: a framed window with
   "Settings | title | X", a numbered list chosen with keys or the mouse,
   a status box on the right and a message line at the bottom. The
   Settings button opens the FIREWORK settings page (..\SAVECFG.H).
   Writes SSENGINE.CFG next to the EXE: saver, wait time, start inside
   programs (0 = yes), mouse wakes (0 = yes), then the UI values; every
   change goes to the loaded engine at once (INT 2Fh AX=D7E0h). */
#include <conio.h>
#include <dir.h>
#include <dos.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "..\VGAMODE.H"
#include "..\SAVECFG.H"

static const char *const saverNames[] = { "Bubbles", "Matrix", "Firework", "Color Circle", "All screensavers in turn" };
static const char *const waitNames[] = {
    "1 minute", "2 minutes", "3 minutes", "5 minutes", "10 minutes",
    "15 minutes", "20 minutes", "30 minutes", "60 minutes"
};
static const char *const programNames[] = { "Yes (text-mode programs)", "No (DOS prompt only)" };
static const char *const mouseNames[] = { "Yes", "No" };
/* Display tab: 0, 1. Other tab: 2, 3. */
static const Setting fields[] = {
    {"Screensaver", saverNames, CHOICE_COUNT(saverNames)},
    {"Start after", waitNames, CHOICE_COUNT(waitNames)},
    {"Start in programs", programNames, CHOICE_COUNT(programNames)},
    {"Mouse moves wake", mouseNames, CHOICE_COUNT(mouseNames)}
};

static SettingsPaths paths;
static unsigned values[SETTING_COUNT] = { 4, 3, 0, 0, UI_DEFAULTS };
static char folder[MAXDRIVE + MAXDIR];
static char message[60];

#define LIST_TOP 7          /* rows 7..9: savers */
#define WAIT_ROW 13         /* start after: < n minutes > */
#define ACTION_TOP 16       /* rows 16..17: preview, configure */
#define ROW_LEFT 2
#define ROW_RIGHT 33
#define SELECTED 0x87       /* PAL's grey selection bar */

enum { HIT_NONE = -1, HIT_SETTINGS = 100, HIT_CLOSE };

static int engineLoaded(void)
{
    union REGS r;
    r.x.ax = 0xD7E0; r.x.bx = 0x5353; r.x.cx = 0;
    int86(0x2F, &r, &r);
    return r.x.ax == 0xFFFF;
}

static void sendToEngine(void)
{
    union REGS r;
    if (!engineLoaded()) return;
    r.x.ax = 0xD7E0; r.x.bx = 0x5353; r.x.cx = 1;
    r.h.dl = (unsigned char)values[0]; r.h.dh = (unsigned char)values[1];
    r.x.si = (values[2] ? 0 : 1) | (values[3] ? 0 : 2);
    int86(0x2F, &r, &r);
}

static void store(void)
{
    if (!saveSettings(&paths, values))
        strcpy(message, "Could not save settings. Check the disk.");
    sendToEngine();
}

static void frameBox(unsigned l, unsigned t, unsigned r, unsigned b)
{
    unsigned x, y;
    for (x = l + 1; x < r; ++x) { settingsCell(x, t, 196, 7); settingsCell(x, b, 196, 7); }
    for (y = t + 1; y < b; ++y) { settingsCell(l, y, 179, 7); settingsCell(r, y, 179, 7); }
    settingsCell(l, t, 218, 7); settingsCell(r, t, 191, 7);
    settingsCell(l, b, 192, 7); settingsCell(r, b, 217, 7);
}

static void paintRow(unsigned y, unsigned attribute)
{
    unsigned x;
    for (x = ROW_LEFT; x <= ROW_RIGHT; ++x) settingsScreen[y][x][1] = attribute;
}

/* hover: row or HIT_ value under the mouse (or HIT_NONE). */
static void drawMain(int hover)
{
    static const char *const listText[] = {
        "1. Bubbles", "2. Matrix", "3. Firework", "4. Color Circle", "5. All screensavers in turn"
    };
    unsigned x, y, i, loaded = engineLoaded();
    char line[40];
    settingsTheme(values);
    for (y = 0; y < 25; ++y)
        for (x = 0; x < 80; ++x)
            settingsCell(x, y, ' ', 7);
    frameBox(0, 0, 79, 24);
    for (x = 1; x < 79; ++x) settingsCell(x, 2, 196, 7);
    settingsCell(0, 2, 195, 7); settingsCell(79, 2, 180, 7);
    settingsCell(11, 0, 194, 7); settingsCell(11, 1, 179, 7); settingsCell(11, 2, 193, 7);
    settingsCell(75, 0, 194, 7); settingsCell(75, 1, 179, 7); settingsCell(75, 2, 193, 7);
    settingsText(1, 1, " Settings ", hover == HIT_SETTINGS ? SETTINGS_HIGHLIGHT : 7);
    settingsText(13, 1, "Screensaver Engine", 7);
    settingsText(76, 1, " X ", hover == HIT_CLOSE ? SETTINGS_CRITICAL : 7);

    settingsText(2, 4, "Select screensaver using numbers:", 7);
    settingsText(2, 6, "Screensavers:", 7);
    for (i = 0; i < 5; ++i) settingsText(2, LIST_TOP + i, listText[i], 7);
    sprintf(line, "W. Start after:   < %-10s >", waitNames[values[1]]);
    settingsText(2, WAIT_ROW, line, 7);
    settingsText(2, ACTION_TOP - 1, "Actions:", 7);
    settingsText(2, ACTION_TOP, "P. Preview screensaver", 7);
    settingsText(2, ACTION_TOP + 1, "C. Configure screensaver", 7);

    /* Status box, where PAL has its palette preview. */
    settingsText(51, 4, "Engine Status:", 7);
    frameBox(50, 5, 77, 9);
    settingsText(52, 6, loaded ? "Loaded" : "Not loaded", 15);
    sprintf(line, "Starts after %s", waitNames[values[1]]);
    settingsText(52, 7, line, 7);
    settingsText(52, 8, values[2] ? "At DOS prompt only" : "Also in programs", 7);
    if (!loaded) {
        settingsText(52, 11, "Load it: SSENGINE /LOAD", 7);
        settingsText(52, 12, "(last line of AUTOEXEC)", 7);
    }
    settingsText(2, 22, message, 7);

    paintRow(LIST_TOP + values[0], SELECTED);
    if (hover >= LIST_TOP && hover < ACTION_TOP + 2 && hover != LIST_TOP + (int)values[0] &&
        (hover < LIST_TOP + 5 || hover >= WAIT_ROW))
        paintRow(hover, settingsHighlight);
    puttext(1, 1, 80, 25, settingsScreen);
}

static int hitAt(int x, int y)
{
    if (y == 1 && x >= 1 && x <= 10) return HIT_SETTINGS;
    if (y == 1 && x >= 76 && x <= 78) return HIT_CLOSE;
    if (x >= ROW_LEFT && x <= ROW_RIGHT) {
        if (y >= LIST_TOP && y < LIST_TOP + 5) return y;
        if (y == ACTION_TOP || y == ACTION_TOP + 1 || y == WAIT_ROW) return y;
    }
    return HIT_NONE;
}

/* Keys, or the key a mouse click stands for. */
static int mainInput(int mouse)
{
    static int mouseDown = 1;
    union REGS r;
    unsigned char cursor[2];
    int x, y, px = -1, py = -1, hit, pressed, hover = -2, shown;
    drawMain(HIT_NONE);
    if (!mouse) return settingsKey();
    for (;;) {
        r.x.ax = 3; int86(0x33, &r, &r);
        x = r.x.cx / 8; y = r.x.dx / 8;
        if (x > 79) x = 79;
        if (y > 24) y = 24;
        pressed = r.x.bx & 1;
        hit = hitAt(x, y);
        if (x != px || y != py) {
            shown = values[HOVER_SETTING] ? hit : HIT_NONE;
            if (shown != hover) { drawMain(shown); hover = shown; }
            else if (px >= 0) puttext(px + 1, py + 1, px + 1, py + 1, settingsScreen[py][px]);
            cursor[0] = 0x0D;
            cursor[1] = settingsScreen[y][x][1];
            cursor[1] = (cursor[1] & 0xF0) | (cursor[1] >= 0x70 ? 0 : 15);
            puttext(x + 1, y + 1, x + 1, y + 1, cursor);
            px = x; py = y;
        }
        if (bioskey(1)) return settingsKey();
        if (pressed && !mouseDown && hit != HIT_NONE) {
            mouseDown = 1;
            if (hit == HIT_SETTINGS) return 's';
            if (hit == HIT_CLOSE) return 27;
            if (hit == ACTION_TOP) return 'p';
            if (hit == ACTION_TOP + 1) return 'c';
            if (hit == WAIT_ROW) return x <= 20 ? 0x14B : 0x14D;   /* '<' half: shorter */
            return '1' + hit - LIST_TOP;
        }
        mouseDown = pressed;
        delay(10);
    }
}

static const unsigned char far *startMouse(void)
{
    const unsigned char far *glyph;
    union REGS r;
    textmode(C80);
    _setcursortype(_NOCURSOR);
    glyph = startSettingsMouse();
    r.x.ax = 0x1003; r.h.bl = 0; int86(0x10, &r, &r);     /* bright backgrounds */
    return glyph;
}

static void stopMouse(const unsigned char far *glyph)
{
    union REGS r;
    if (glyph) settingsCursorGlyph(glyph);
    r.x.ax = 0x1003; r.h.bl = 1; int86(0x10, &r, &r);
    _setcursortype(_NORMALCURSOR);
    textattr(7);
    clrscr();
}

/* The saver EXE for the current choice (all in turn: Bubbles). */
static void runSaver(const char *option)
{
    char exe[96];
    static const char *const files[] = { "BUBBLES.EXE", "MATRIX.EXE", "FIREWORK.EXE", "CLRCIRCL.EXE", "BUBBLES.EXE" };
    sprintf(exe, "%s%s", folder, files[values[0]]);
    if ((option ? spawnl(P_WAIT, exe, exe, option, NULL) : spawnl(P_WAIT, exe, exe, NULL)) < 0)
        sprintf(message, "Cannot run %s", exe);
}

int main(int argc, char *argv[])
{
    char drive[MAXDRIVE], dir[MAXDIR];
    const unsigned char far *glyph;
    int key;
    (void)argc;
    fnsplit(argv[0], drive, dir, 0, 0);
    strcpy(folder, drive); strcat(folder, dir);
    settingsPaths(&paths, argv[0], "SSENGINE");
    loadSettings(&paths, fields, values);
    glyph = startMouse();
    for (;;) {
        key = mainInput(glyph != 0);
        if (key == 27 || key == 'x' || key == 'X') break;
        message[0] = 0;
        if (key >= '1' && key <= '5') {
            values[0] = key - '1';
            sprintf(message, "%s selected.", saverNames[values[0]]);
            store();
        } else if (key == 0x148 || key == 0x150) {            /* up, down */
            values[0] = (values[0] + (key == 0x148 ? 4 : 1)) % 5;
            sprintf(message, "%s selected.", saverNames[values[0]]);
            store();
        } else if (key == 'w' || key == 'W' || key == 0x14B || key == 0x14D) {
            values[1] = (values[1] + (key == 0x14B ? 8 : 1)) % 9;
            sprintf(message, "Screensaver starts after %s.", waitNames[values[1]]);
            store();
        } else if (key == 'p' || key == 'P' || key == 'c' || key == 'C') {
            int preview = key == 'p' || key == 'P';
            stopMouse(glyph);
            if (!preview && values[0] == 4)
                strcpy(message, "Choose one screensaver (1-4) to configure it.");
            else
                runSaver(preview ? NULL : values[0] == 0 ? "/SETTINGS" : "-settings");
            glyph = startMouse();
        } else if (key == 's' || key == 'S') {
            stopMouse(glyph);
            editSettings("SCREENSAVER ENGINE", &paths, fields, values);
            loadSettings(&paths, fields, values);
            sendToEngine();
            glyph = startMouse();
        }
    }
    stopMouse(glyph);
    return 0;
}
