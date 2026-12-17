#ifndef BUBBLES_H
#define BUBBLES_H

#define BUBBLES_MAX 16

/* Returns 0 if there is not enough memory for the bubble shape and buffer. */
int Bubbles_Init(int width, int height, unsigned count);
void Bubbles_Shutdown(void);
void Bubbles_SetSpeed(unsigned percent);
void Bubbles_RestorePrevious(unsigned page,
                             void (*restore)(int, int, int, int),
                             int redrawAll);
void Bubbles_Update(void);
void Bubbles_Draw(unsigned page);
/* Single-page modes: redraws every changed area off-screen, then copies it
   to the screen in one piece (no erase-then-draw flicker). fetch copies a
   clipped background rectangle into RAM (see Render_FetchRect). */
void Bubbles_DrawComposited(void (*fetch)(int, int, int, int,
                                          unsigned char far *, unsigned));
/* Writes every live bubble's colour ramp; call right after vertical retrace
   starts. Does nothing in 16-colour modes. */
void Bubbles_UpdatePalette(void);
unsigned Bubbles_Count(void);
/* Auto bubble count: the most bubbles allowed out (spawning stops there). */
void Bubbles_SetTarget(unsigned count);
unsigned Bubbles_Target(void);
/* Takes the newest bubble away (single-page modes); 0 if it cannot. */
int Bubbles_RemoveLast(void);
/* Auto count calibration: draws one bubble moved by 2 pixels, as a frame
   would, at screen position (x, y) on the current screen. Call before the
   animation starts; leaves no bubble out. */
void Bubbles_CalibrateMove(int x, int y,
                           void (*fetch)(int, int, int, int,
                                         unsigned char far *, unsigned));

#endif
