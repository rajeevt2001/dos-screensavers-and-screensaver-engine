/* Text-cell rasterizer, coverage-scaled saver background, and 8-bit BMP output. */
#include <stdio.h>
#include <string.h>
#include <alloc.h>
#include <mem.h>
#include "RENDER.H"
#include "GFXMODE.H"

#define BACKGROUND_BLOCK_ROWS 50
#define BACKGROUND_MAX_BLOCKS 8

static unsigned char sourceRow[TEXTCAP_WIDTH];
static unsigned char sourceRowBottom[TEXTCAP_WIDTH];
static unsigned char scaledRow[TEXTCAP_WIDTH];
static unsigned char backgroundRow[720];
static unsigned char backgroundRgbRow[720][3];
static unsigned char smoothColors[GFX_SMOOTH_MAX][3];
static unsigned char far *backgroundBlocks[BACKGROUND_MAX_BLOCKS];
static const VgaTextImage *backgroundImage;
static unsigned backgroundWidth;
static unsigned backgroundHeight;
static unsigned backgroundBlockCount;
static unsigned smoothCount;

static void renderSourceRow(const VgaTextImage *image, unsigned y,
                           unsigned char *out)
{
    unsigned row, scan, col, x, bit, cellOffset;
    unsigned char ch, attr, fg, bg, glyph;
    const unsigned char *font;

    row = y / TEXTCAP_CELL_H;
    scan = y % TEXTCAP_CELL_H;
    x = 0;
    for (col = 0; col < TEXTCAP_COLS; ++col) {
        cellOffset = (row * TEXTCAP_COLS + col) * 2;
        ch = image->cells[cellOffset];
        attr = image->cells[cellOffset + 1];
        fg = attr & 0x0F;
        bg = (attr >> 4) & 0x07;
        if (!(image->modeControl & 0x08)) bg |= (attr & 0x80) >> 4;

        font = (attr & 0x08) ? image->fontA : image->fontB;
        glyph = font[(unsigned)ch * TEXTCAP_CELL_H + scan];
        for (bit = 0; bit < 8; ++bit)
            out[x++] = (glyph & (0x80 >> bit)) ? fg : bg;

        if ((image->modeControl & 0x04) && ch >= 0xC0 && ch <= 0xDF)
            out[x++] = (glyph & 0x01) ? fg : bg;
        else
            out[x++] = bg;
    }
}

static void makeBackgroundRgbRow(unsigned y)
{
    unsigned x, sourceY, first, end, sx, channel, weight, totalWeight;
    unsigned long left, right, lo, hi;
    unsigned sum[3];
    unsigned char topColor, bottomColor;
    /* Average the first and last of the 400 text scan lines this row covers. */
    sourceY = (unsigned)((unsigned long)y * 400UL / backgroundHeight);
    renderSourceRow(backgroundImage, sourceY, sourceRow);
    if (backgroundHeight == 400)
        memcpy(sourceRowBottom, sourceRow, TEXTCAP_WIDTH);
    else
        renderSourceRow(backgroundImage,
            (unsigned)(((unsigned long)(y + 1) * 400UL - 1) / backgroundHeight),
            sourceRowBottom);
    for (x = 0; x < backgroundWidth; ++x) {
        left = (unsigned long)x * TEXTCAP_WIDTH * 4UL / backgroundWidth;
        right = (unsigned long)(x + 1) * TEXTCAP_WIDTH * 4UL / backgroundWidth;
        first = (unsigned)(left / 4UL);
        end = (unsigned)((right + 3UL) / 4UL);
        totalWeight = (unsigned)((right - left) * 8UL);
        sum[0] = sum[1] = sum[2] = 0;
        for (sx = first; sx < end; ++sx) {
            lo = left > (unsigned long)sx * 4UL ? left : (unsigned long)sx * 4UL;
            hi = right < (unsigned long)(sx + 1) * 4UL ?
                 right : (unsigned long)(sx + 1) * 4UL;
            weight = (unsigned)(hi - lo) * 4;
            topColor = sourceRow[sx];
            bottomColor = sourceRowBottom[sx];
            for (channel = 0; channel < 3; ++channel)
                sum[channel] += backgroundImage->rgb[topColor][channel] * weight +
                                backgroundImage->rgb[bottomColor][channel] * weight;
        }
        for (channel = 0; channel < 3; ++channel)
            backgroundRgbRow[x][channel] =
                (unsigned char)((sum[channel] + totalWeight / 2) / totalWeight);
    }
}

static int isTextColor(unsigned char r, unsigned char g, unsigned char b)
{
    unsigned i;
    for (i = 0; i < 16; ++i)
        if (backgroundImage->rgb[i][0] == r &&
            backgroundImage->rgb[i][1] == g &&
            backgroundImage->rgb[i][2] == b) return 1;
    return 0;
}

static void addSmoothColor(unsigned char r, unsigned char g, unsigned char b)
{
    unsigned i;
    if (isTextColor(r, g, b)) return;
    for (i = 0; i < smoothCount; ++i)
        if (smoothColors[i][0] == r && smoothColors[i][1] == g &&
            smoothColors[i][2] == b) return;
    if (smoothCount >= GFX_SMOOTH_MAX) return; /* 128..255 belong to the bubbles. */
    smoothColors[smoothCount][0] = r;
    smoothColors[smoothCount][1] = g;
    smoothColors[smoothCount][2] = b;
    ++smoothCount;
}

static unsigned char matchPalette(unsigned char r, unsigned char g, unsigned char b)
{
    unsigned i, bestIndex = 0;
    unsigned long distance, bestDistance = 0xFFFFFFFFUL;
    int dr, dg, db;
    for (i = 0; i < 16; ++i) {
        dr = (int)r - backgroundImage->rgb[i][0];
        dg = (int)g - backgroundImage->rgb[i][1];
        db = (int)b - backgroundImage->rgb[i][2];
        distance = (unsigned long)(dr * dr + dg * dg + db * db);
        if (!distance) return (unsigned char)(48 + i);
        if (distance < bestDistance) { bestDistance = distance; bestIndex = 48 + i; }
    }
    for (i = 0; i < smoothCount; ++i) {
        dr = (int)r - smoothColors[i][0];
        dg = (int)g - smoothColors[i][1];
        db = (int)b - smoothColors[i][2];
        distance = (unsigned long)(dr * dr + dg * dg + db * db);
        if (!distance) return (unsigned char)(64 + i);
        if (distance < bestDistance) { bestDistance = distance; bestIndex = 64 + i; }
    }
    return (unsigned char)bestIndex;
}

int Render_CreateBackground(const VgaTextImage *image, unsigned width)
{
    return Render_CreateBackgroundSized(image, width,
                                        (width == 640 || width == 720) ? 400 : 200);
}

int Render_CreateBackgroundSized(const VgaTextImage *image, unsigned width,
                                 unsigned height)
{
    unsigned long blockBytes;
    unsigned y;
    Render_DestroyBackground();
    if (!image || (width != 320 && width != 360 && width != 640 && width != 720))
        return RENDER_WRITE_ERROR;
    backgroundImage = image;
    backgroundWidth = width;
    backgroundHeight = height;
    smoothCount = 0;
    backgroundBlockCount = (backgroundHeight + BACKGROUND_BLOCK_ROWS - 1) /
                           BACKGROUND_BLOCK_ROWS;
    if (backgroundBlockCount > BACKGROUND_MAX_BLOCKS) {
        Render_DestroyBackground();
        return RENDER_MEMORY_ERROR;
    }
    for (y = 0; y < backgroundBlockCount; ++y) {
        unsigned rows = backgroundHeight - y * BACKGROUND_BLOCK_ROWS;
        if (rows > BACKGROUND_BLOCK_ROWS) rows = BACKGROUND_BLOCK_ROWS;
        blockBytes = (unsigned long)width * rows;
        backgroundBlocks[y] = (unsigned char far *)farmalloc(blockBytes);
        if (!backgroundBlocks[y]) {
            Render_DestroyBackground();
            return RENDER_MEMORY_ERROR;
        }
    }
    if (width == 720) {
        for (y = 0; y < 400; ++y) {
            unsigned char far *dst = backgroundBlocks[y / BACKGROUND_BLOCK_ROWS] +
                (unsigned)(y % BACKGROUND_BLOCK_ROWS) * width;
            unsigned x;
            renderSourceRow(image, y, sourceRow);
            for (x = 0; x < width; ++x)
                backgroundRow[x] = (unsigned char)(48 + sourceRow[x]);
            _fmemcpy(dst, backgroundRow, width);
        }
        return RENDER_OK;
    }
    /* Collect exact edge blends first, using 4 horizontal subpixel units. */
    for (y = 0; y < backgroundHeight; ++y) {
        unsigned x;
        makeBackgroundRgbRow(y);
        for (x = 0; x < width; ++x)
            addSmoothColor(backgroundRgbRow[x][0], backgroundRgbRow[x][1],
                           backgroundRgbRow[x][2]);
    }
    /* Render again into the final 8-bit palette with nearest-color fallback. */
    for (y = 0; y < backgroundHeight; ++y) {
        unsigned char far *dst;
        unsigned x, block = y / BACKGROUND_BLOCK_ROWS;
        makeBackgroundRgbRow(y);
        for (x = 0; x < width; ++x)
            backgroundRow[x] = matchPalette(backgroundRgbRow[x][0],
                                            backgroundRgbRow[x][1],
                                            backgroundRgbRow[x][2]);
        dst = backgroundBlocks[block] +
              (unsigned)(y - block * BACKGROUND_BLOCK_ROWS) * width;
        _fmemcpy(dst, backgroundRow, width);
    }
    return RENDER_OK;
}

void Render_ApplyPalette(void)
{
    Gfx_SetSmoothPalette(smoothColors, smoothCount);
}

void Render_DrawBackground(void)
{
    unsigned block, y;
    if (!backgroundBlockCount) return;
    for (block = 0, y = 0; block < backgroundBlockCount; ++block) {
        unsigned rows = backgroundHeight - y;
        if (rows > BACKGROUND_BLOCK_ROWS) rows = BACKGROUND_BLOCK_ROWS;
        Gfx_CopyRect(0, y, backgroundWidth, rows,
                     backgroundBlocks[block], backgroundWidth);
        y += rows;
    }
}

void Render_RestoreRect(int x, int y, int width, int height)
{
    int right, bottom;
    if (!backgroundBlockCount || width <= 0 || height <= 0) return;
    if (x < 0) { width += x; x = 0; }
    if (y < 0) { height += y; y = 0; }
    right = x + width;
    bottom = y + height;
    if (right > (int)backgroundWidth) right = backgroundWidth;
    if (bottom > (int)backgroundHeight) bottom = backgroundHeight;
    if (right <= x || bottom <= y) return;
    width = right - x;
    while (y < bottom) {
        unsigned block = (unsigned)y / BACKGROUND_BLOCK_ROWS;
        const unsigned char far *src = backgroundBlocks[block] +
            (unsigned)(y - (int)(block * BACKGROUND_BLOCK_ROWS)) * backgroundWidth + x;
        Gfx_CopyRect(x, y, width, 1, src, backgroundWidth);
        ++y;
    }
}

void Render_FetchRect(int x, int y, int width, int height,
                      unsigned char far *dst, unsigned stride)
{
    int row;
    if (!backgroundBlockCount || width <= 0 || height <= 0) return;
    for (row = 0; row < height; ++row) {
        unsigned sy = (unsigned)(y + row);
        unsigned block = sy / BACKGROUND_BLOCK_ROWS;
        const unsigned char far *src = backgroundBlocks[block] +
            (sy - block * BACKGROUND_BLOCK_ROWS) * backgroundWidth + x;
        Gfx_FarCopy(dst + (unsigned)row * stride, src, width);
    }
}

void Render_DestroyBackground(void)
{
    unsigned i;
    for (i = 0; i < BACKGROUND_MAX_BLOCKS; ++i) {
        if (backgroundBlocks[i]) farfree(backgroundBlocks[i]);
        backgroundBlocks[i] = 0;
    }
    backgroundImage = 0;
    backgroundWidth = 0;
    backgroundHeight = 0;
    backgroundBlockCount = 0;
}

static void put16(unsigned char *dst, unsigned value)
{
    dst[0] = (unsigned char)value;
    dst[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *dst, unsigned long value)
{
    dst[0] = (unsigned char)value;
    dst[1] = (unsigned char)(value >> 8);
    dst[2] = (unsigned char)(value >> 16);
    dst[3] = (unsigned char)(value >> 24);
}

static unsigned char expand6(unsigned char value)
{
    value &= 0x3F;
    return (unsigned char)((value << 2) | (value >> 4));
}

int Render_WriteBmp(const char *path, const VgaTextImage *image,
                    unsigned width, unsigned height)
{
    unsigned char header[1078];
    unsigned char padding[3] = { 0, 0, 0 };
    unsigned char *row;
    unsigned stride, y, x, sourceY, sourceX, pad;
    unsigned long fileSize;
    FILE *fp;

    if ((width != TEXTCAP_WIDTH && width != 320 && width != 360) ||
        (height != TEXTCAP_HEIGHT && height != 200)) return RENDER_WRITE_ERROR;

    fp = fopen(path, "wb");
    if (!fp) return RENDER_OPEN_ERROR;

    stride = (width + 3) & 0xFFFC;
    fileSize = 1078UL + (unsigned long)stride * height;
    memset(header, 0, sizeof(header));
    header[0] = 'B';
    header[1] = 'M';
    put32(header + 2, fileSize);
    put32(header + 10, 1078);
    put32(header + 14, 40);
    put32(header + 18, width);
    put32(header + 22, height);
    put16(header + 26, 1);
    put16(header + 28, 8);
    put32(header + 34, (unsigned long)stride * height);
    put32(header + 38, 2835);
    put32(header + 42, 2835);
    put32(header + 46, 16);

    for (x = 0; x < 16; ++x) {
        unsigned char *entry = header + 54 + x * 4;
        entry[0] = expand6(image->rgb[x][2]);
        entry[1] = expand6(image->rgb[x][1]);
        entry[2] = expand6(image->rgb[x][0]);
    }
    if (fwrite(header, 1, sizeof(header), fp) != sizeof(header)) {
        fclose(fp);
        return RENDER_WRITE_ERROR;
    }

    row = width == TEXTCAP_WIDTH ? sourceRow : scaledRow;
    for (y = height; y > 0; --y) {
        sourceY = y - 1;
        if (width == TEXTCAP_WIDTH) {
            renderSourceRow(image, sourceY, row);
        } else {
            unsigned long sy = (unsigned long)sourceY * TEXTCAP_HEIGHT / height;
            renderSourceRow(image, (unsigned)sy, sourceRow);
            for (x = 0; x < width; ++x) {
                unsigned long sx = (unsigned long)x * TEXTCAP_WIDTH / width;
                row[x] = sourceRow[(unsigned)sx];
            }
        }
        if (fwrite(row, 1, width, fp) != width) {
            fclose(fp);
            return RENDER_WRITE_ERROR;
        }
        pad = stride - width;
        if (pad && fwrite(padding, 1, pad, fp) != pad) {
            fclose(fp);
            return RENDER_WRITE_ERROR;
        }
    }

    if (fclose(fp) != 0) return RENDER_WRITE_ERROR;
    return RENDER_OK;
}
