/*
 * PS3-STUB: subset of SDL_stdinc.h.
 *
 * OpenXRay's Platform.inl uses SDL_itoa/SDL_strupr (via `itoa`/`strupr`
 * macros) when <SDL_stdinc.h> is available, so the minimal string helpers are
 * provided here with the same signatures as real SDL2 2.32.74.
 */
#ifndef SDL_stdinc_h_
#define SDL_stdinc_h_

#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

extern char* SDL_strrev(char* str);
extern char* SDL_strupr(char* str);
extern char* SDL_strlwr(char* str);
extern char* SDL_itoa(int value, char* str, int radix);

#ifdef __cplusplus
}
#endif

#endif /* SDL_stdinc_h_ */
