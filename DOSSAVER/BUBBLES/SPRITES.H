#ifndef SPRITES_H
#define SPRITES_H

/* One shared shape; pixel values 1..7 are shade levels that each bubble
   offsets into its own palette ramp (see GFX_BUBBLE_BASE). 0 = transparent.
   The shape lives in far memory so large bubbles (1x = 176 px) fit. */
#define BUBBLE_SPRITE_COUNT 1
#define SPRITE_DIAMETER_MAX 177

typedef struct {
    unsigned width;
    unsigned height;
    unsigned stride;
    const unsigned char far *pixels;
    /* Per row, the columns holding anything opaque, as two spans:
       [left0, left1) on the left half (rim, glow, glint) and
       [right0, right1) on the right half. The rest of the row is
       transparent, so drawing can skip it. Empty span: start == end. */
    const unsigned char *left0, *left1, *right0, *right1;
} BubbleSprite;

/* Bubble height in pixels (clamped to 9..SPRITE_DIAMETER_MAX). */
void Sprites_SetDiameter(unsigned diameter);
/* Width = height * num / den, for screens whose pixels are not square. */
void Sprites_SetWidthScale(unsigned num, unsigned den);
/* Builds the shape if settings changed; returns 0 if out of memory. */
int Sprites_Init(void);
const BubbleSprite *Sprites_Get(unsigned index);
void Sprites_Free(void);

#endif
