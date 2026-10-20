/*
 * PS3-STUB: subset of SDL_events.h. xrCore only calls SDL_PumpEvents().
 */
#ifndef SDL_events_h_
#define SDL_events_h_

#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

extern void SDL_PumpEvents(void);

#ifdef __cplusplus
}
#endif

#endif /* SDL_events_h_ */
