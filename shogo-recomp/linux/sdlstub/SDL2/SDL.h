/* A headless server links no SDL. win32hle's gdidc.c (DCs and fonts, which
 * the server's MFC console window still calls) includes SDL for TrueType
 * text; this stub makes TTF_Init fail, so every text call takes gdidc's
 * own "no font" path: extents are estimated and nothing is drawn. */
#ifndef SHOGO_SDL_STUB_H
#define SHOGO_SDL_STUB_H
#include <stdint.h>
typedef struct SDL_RWops SDL_RWops;
typedef struct { int w, h, pitch; void *pixels; struct { int BytesPerPixel; } *format; } SDL_Surface;
typedef struct { uint8_t r, g, b, a; } SDL_Color;
static inline SDL_RWops *SDL_RWFromConstMem(const void *m, int n) { (void)m; (void)n; return 0; }
static inline int  SDL_LockSurface(SDL_Surface *s) { (void)s; return -1; }
static inline void SDL_UnlockSurface(SDL_Surface *s) { (void)s; }
static inline void SDL_FreeSurface(SDL_Surface *s) { (void)s; }
#endif
