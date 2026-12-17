#ifndef RENDER_H
#define RENDER_H

#include "TEXTCAP.H"

#define RENDER_OK 0
#define RENDER_OPEN_ERROR 1
#define RENDER_WRITE_ERROR 2
#define RENDER_MEMORY_ERROR 3

int Render_WriteBmp(const char *path, const VgaTextImage *image,
                    unsigned width, unsigned height);
int Render_CreateBackground(const VgaTextImage *image, unsigned width);
/* Same, for a height other than the usual one (320x240). */
int Render_CreateBackgroundSized(const VgaTextImage *image, unsigned width,
                                 unsigned height);
void Render_ApplyPalette(void);
void Render_DrawBackground(void);
void Render_RestoreRect(int x, int y, int width, int height);
/* Copies a background rectangle (already clipped to the screen) into RAM. */
void Render_FetchRect(int x, int y, int width, int height,
                      unsigned char far *dst, unsigned stride);
void Render_DestroyBackground(void);

#endif
