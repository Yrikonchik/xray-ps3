/*
 * PS3-STUB: subset of SDL_loadso.h. There is no dlopen() on the PS3, so these
 * always fail; xrCore's ModuleLookup reports the error and carries on.
 */
#ifndef SDL_loadso_h_
#define SDL_loadso_h_

#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

extern void* SDL_LoadObject(const char* sofile);
extern void* SDL_LoadFunction(void* handle, const char* name);
extern void  SDL_UnloadObject(void* handle);

#ifdef __cplusplus
}
#endif

#endif /* SDL_loadso_h_ */
