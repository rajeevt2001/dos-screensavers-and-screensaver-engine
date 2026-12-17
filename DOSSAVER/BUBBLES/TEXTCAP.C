/* Capture standard VGA text cells, active 8x16 font maps, and text colors. */
#include <dos.h>
#include <mem.h>
#include "TEXTCAP.H"

#define VGA_STATE_MASK 0x0007
#define VGA_STATE_BYTES 4096

static unsigned char stateBuffer[VGA_STATE_BYTES];
static unsigned char dacTable[256 * 3];

static unsigned char readSeq(unsigned char index)
{
    outportb(0x3C4, index);
    return (unsigned char)inportb(0x3C5);
}

static void writeSeq(unsigned char index, unsigned char value)
{
    outport(0x3C4, ((unsigned)value << 8) | index);
}

static void writeGc(unsigned char index, unsigned char value)
{
    outport(0x3CE, ((unsigned)value << 8) | index);
}

static unsigned char readAttr(unsigned char index)
{
    inportb(0x3DA);                 /* reset Attribute Controller flip-flop */
    outportb(0x3C0, index | 0x20);  /* keep display enabled while reading */
    index = (unsigned char)inportb(0x3C1);
    inportb(0x3DA);
    return index;
}

static int saveBiosState(void)
{
    union REGS inregs, outregs;
    struct SREGS segregs;

    inregs.x.ax = 0x1C00;
    inregs.x.cx = VGA_STATE_MASK;
    int86(0x10, &inregs, &outregs);
    if (outregs.h.al != 0x1C || outregs.x.bx == 0 ||
        outregs.x.bx > VGA_STATE_BYTES / 64) return 0;

    inregs.x.ax = 0x1C01;
    inregs.x.cx = VGA_STATE_MASK;
    inregs.x.bx = FP_OFF(stateBuffer);
    segregs.es = FP_SEG(stateBuffer);
    int86x(0x10, &inregs, &outregs, &segregs);
    return outregs.h.al == 0x1C;
}

static int restoreBiosState(void)
{
    union REGS inregs, outregs;
    struct SREGS segregs;

    inregs.x.ax = 0x1C02;
    inregs.x.cx = VGA_STATE_MASK;
    inregs.x.bx = FP_OFF(stateBuffer);
    segregs.es = FP_SEG(stateBuffer);
    int86x(0x10, &inregs, &outregs, &segregs);
    return outregs.h.al == 0x1C;
}

static void captureFontMap(unsigned char mapNumber, unsigned char *font)
{
    static unsigned int mapOffset[8] = {
        0x0000, 0x4000, 0x8000, 0xC000,
        0x2000, 0x6000, 0xA000, 0xE000
    };
    unsigned char far *fontPlane = (unsigned char far *)MK_FP(0xA000, 0);
    unsigned int base, offset;
    unsigned int ch, row;

    base = mapOffset[mapNumber & 7];
    for (ch = 0; ch < 256; ++ch) {
        offset = base + ch * 32;
        for (row = 0; row < TEXTCAP_CELL_H; ++row)
            font[ch * TEXTCAP_CELL_H + row] = fontPlane[offset + row];
    }
}

static int captureFonts(VgaTextImage *image)
{
    unsigned char mapSelect, oldMemoryMode;
    unsigned char mapA, mapB;
    union REGS inregs, outregs;
    struct SREGS segregs;

    mapSelect = readSeq(3);
    oldMemoryMode = readSeq(4);

    mapA = (unsigned char)(((mapSelect >> 2) & 3) |
                          ((mapSelect >> 3) & 4));
    mapB = (unsigned char)((mapSelect & 3) |
                          ((mapSelect >> 2) & 4));

    /* Put plane 2 at A000:0000 for reads, without writing font memory. */
    writeSeq(0, 0x01);                /* synchronous sequencer reset */
    writeSeq(2, 0x04);                /* plane 2 */
    writeSeq(4, (oldMemoryMode & 0xF0) | 0x06); /* ext mem, no odd/even */
    writeSeq(0, 0x03);                /* release reset */
    writeGc(4, 0x02);                 /* read map select: plane 2 */
    writeGc(5, 0x00);                 /* read mode 0 */
    writeGc(6, 0x04);                 /* A0000-AFFFF memory window */

    captureFontMap(mapA, image->fontA);
    captureFontMap(mapB, image->fontB);

    /* Restore the complete BIOS-managed VGA register and DAC state. */
    if (!restoreBiosState()) return 0;

    /* Read the attribute-to-DAC map and the current 256-entry DAC palette. */
    inregs.x.ax = 0x1009;
    inregs.x.dx = FP_OFF(image->attrPalette);
    segregs.es = FP_SEG(image->attrPalette);
    int86x(0x10, &inregs, &outregs, &segregs);

    inregs.x.ax = 0x1017;
    inregs.x.bx = 0;
    inregs.x.cx = 256;
    inregs.x.dx = FP_OFF(dacTable);
    segregs.es = FP_SEG(dacTable);
    int86x(0x10, &inregs, &outregs, &segregs);

    image->modeControl = readAttr(0x10);
    image->colorPlaneEnable = readAttr(0x12);
    image->colorSelect = readAttr(0x14);
    return 1;
}

int TextCap_Capture(VgaTextImage *image)
{
    union REGS inregs, outregs;
    struct SREGS segregs;
    unsigned char mode, columns, rows, page, fontHeight, cursorPage;
    unsigned int pageOffset;
    unsigned int color, dacIndex;

    memset(image, 0, sizeof(VgaTextImage));

    inregs.x.ax = 0x0F00;
    int86(0x10, &inregs, &outregs);
    mode = outregs.h.al & 0x7F;
    columns = outregs.h.ah;
    page = outregs.h.bh;

    inregs.x.ax = 0x1130;
    inregs.h.bh = 0;
    int86(0x10, &inregs, &outregs);
    rows = outregs.h.dl + 1;
    fontHeight = outregs.h.cl;

    if (mode != 3 || columns != TEXTCAP_COLS || rows != TEXTCAP_ROWS ||
        fontHeight != TEXTCAP_CELL_H || page > 7) return TEXTCAP_BAD_MODE;
    if (!saveBiosState()) return TEXTCAP_NO_VGA_STATE;

    image->activePage = page;
    pageOffset = (unsigned int)page * 0x1000;
    movedata(0xB800, pageOffset, FP_SEG(image->cells), FP_OFF(image->cells),
             TEXTCAP_COLS * TEXTCAP_ROWS * 2);

    for (cursorPage = 0; cursorPage < 8; ++cursorPage) {
        inregs.x.ax = 0x0300;
        inregs.h.bh = cursorPage;
        int86(0x10, &inregs, &outregs);
        image->cursorRow[cursorPage] = outregs.h.dh;
        image->cursorCol[cursorPage] = outregs.h.dl;
        if (cursorPage == page) {
            image->cursorStart = outregs.h.ch;
            image->cursorEnd = outregs.h.cl;
        }
    }

    if (!captureFonts(image)) return TEXTCAP_RESTORE_FAILED;

    for (color = 0; color < 16; ++color) {
        unsigned char paletteValue;
        paletteValue = image->attrPalette[color & image->colorPlaneEnable];
        if (image->modeControl & 0x80)
            dacIndex = (paletteValue & 0x0F) |
                       ((image->colorSelect & 0x03) << 4) |
                       ((image->colorSelect & 0x0C) << 4);
        else
            dacIndex = (paletteValue & 0x3F) |
                       ((image->colorSelect & 0x0C) << 4);

        image->rgb[color][0] = dacTable[dacIndex * 3];
        image->rgb[color][1] = dacTable[dacIndex * 3 + 1];
        image->rgb[color][2] = dacTable[dacIndex * 3 + 2];
    }
    return TEXTCAP_OK;
}

int TextCap_Restore(const VgaTextImage *image)
{
    union REGS inregs, outregs;
    unsigned int pageOffset;
    unsigned char page;

    if (!image) return TEXTCAP_RESTORE_FAILED;
    /* The saved BIOS VGA state does not switch back from graphics on every
       BIOS implementation, so establish text mode before restoring it. */
    inregs.x.ax = 0x0003;
    int86(0x10, &inregs, &outregs);
    if (!restoreBiosState()) return TEXTCAP_RESTORE_FAILED;
    pageOffset = (unsigned int)image->activePage * 0x1000;
    movedata(FP_SEG(image->cells), FP_OFF(image->cells), 0xB800,
             pageOffset, TEXTCAP_COLS * TEXTCAP_ROWS * 2);
    inregs.x.ax = 0x0500;
    inregs.h.al = image->activePage;
    int86(0x10, &inregs, &outregs);
    inregs.x.ax = 0x0100;
    inregs.h.ch = image->cursorStart;
    inregs.h.cl = image->cursorEnd;
    int86(0x10, &inregs, &outregs);
    for (page = 0; page < 8; ++page) {
        inregs.x.ax = 0x0200;
        inregs.h.bh = page;
        inregs.h.dh = image->cursorRow[page];
        inregs.h.dl = image->cursorCol[page];
        int86(0x10, &inregs, &outregs);
    }
    return TEXTCAP_OK;
}
