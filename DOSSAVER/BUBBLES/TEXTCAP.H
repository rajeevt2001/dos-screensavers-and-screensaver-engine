#ifndef TEXTCAP_H
#define TEXTCAP_H

#define TEXTCAP_COLS 80
#define TEXTCAP_ROWS 25
#define TEXTCAP_CELL_W 9
#define TEXTCAP_CELL_H 16
#define TEXTCAP_WIDTH (TEXTCAP_COLS * TEXTCAP_CELL_W)
#define TEXTCAP_HEIGHT (TEXTCAP_ROWS * TEXTCAP_CELL_H)

#define TEXTCAP_OK 0
#define TEXTCAP_BAD_MODE 1
#define TEXTCAP_NO_VGA_STATE 2
#define TEXTCAP_RESTORE_FAILED 3

typedef struct {
    unsigned char cells[TEXTCAP_COLS * TEXTCAP_ROWS * 2];
    unsigned char fontA[256 * TEXTCAP_CELL_H];
    unsigned char fontB[256 * TEXTCAP_CELL_H];
    unsigned char rgb[16][3];
    unsigned char attrPalette[16];
    unsigned char colorPlaneEnable;
    unsigned char colorSelect;
    unsigned char modeControl;
    unsigned char activePage;
    unsigned char cursorRow[8];
    unsigned char cursorCol[8];
    unsigned char cursorStart;
    unsigned char cursorEnd;
} VgaTextImage;

int TextCap_Capture(VgaTextImage *image);
int TextCap_Restore(const VgaTextImage *image);

#endif
