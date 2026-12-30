/*
 * PS3-STUB: PS3 implementations of the SDL2 subset declared in
 * ps3/sdl/include/SDL2/SDL.h.
 *
 * Only the APIs xrCore uses are provided. Time comes from the lv2 syscall
 * sysGetCurrentTime() (declared in $PS3DEV/ppu/include/sys/systime.h), file
 * paths from the macros in $PS3DEV/ppu/include/sys/paths.h.
 *
 * Replace this with a real SDL2 port if the engine ever needs a real video,
 * audio or input backend; nothing here touches RSX.
 */
#include <SDL.h>
#include <SDL_events.h>
#include <SDL_loadso.h>
#include <SDL_stdinc.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/paths.h>
#include <sys/systime.h>

/* --- error state -------------------------------------------------------- */
static char g_sdlError[256] = "no error";

void ps3_sdl_set_error(const char* msg)
{
    if (!msg)
        msg = "";
    strncpy(g_sdlError, msg, sizeof(g_sdlError) - 1);
    g_sdlError[sizeof(g_sdlError) - 1] = 0;
}

const char* SDL_GetError(void)
{
    return g_sdlError;
}

/* --- memory / strings --------------------------------------------------- */
void SDL_free(void* mem)
{
    free(mem);
}

size_t SDL_strlen(const char* str)
{
    return str ? strlen(str) : 0;
}

size_t SDL_strlcpy(char* dst, const char* src, size_t maxlen)
{
    if (!dst || maxlen == 0)
        return 0;
    if (!src)
    {
        dst[0] = 0;
        return 0;
    }

    const size_t len = strlen(src);
    const size_t copy = (len >= maxlen) ? maxlen - 1 : len;
    memcpy(dst, src, copy);
    dst[copy] = 0;
    return len;
}

/* --- time --------------------------------------------------------------- */
/* PS3-STUB: the wall clock from lv2 is used as a monotonic-enough counter.
 * sysGetCurrentTime() costs a syscall, so do not call SDL_GetTicks() in a
 * tight loop; the real renderer will want a PPU timebase read instead. */
static Uint64 ps3_sdl_nanoseconds(void)
{
    u64 sec = 0;
    u64 nsec = 0;
    if (sysGetCurrentTime(&sec, &nsec) != 0)
        return 0;
    return sec * 1000000000ull + nsec;
}

Uint32 SDL_GetTicks(void)
{
    return (Uint32)(ps3_sdl_nanoseconds() / 1000000ull);
}

Uint64 SDL_GetPerformanceCounter(void)
{
    return ps3_sdl_nanoseconds();
}

Uint64 SDL_GetPerformanceFrequency(void)
{
    return 1000000000ull; /* nanoseconds */
}

/* --- platform ----------------------------------------------------------- */
const char* SDL_GetPlatform(void)
{
    return "PS3";
}

/* --- filesystem --------------------------------------------------------- */
/* PS3-STUB: no "base path" exists; the app is mounted at SYS_APP_HOME. */
char* SDL_GetBasePath(void)
{
    const char* base = SYS_APP_HOME "/";
    const size_t len = strlen(base);
    char* result = (char*)malloc(len + 1);
    if (!result)
    {
        ps3_sdl_set_error("out of memory");
        return NULL;
    }
    memcpy(result, base, len + 1);
    return result;
}

/* PS3-STUB: preferences go under the writable /dev_hdd0 mount. The real
 * location depends on the final package id, which is not decided yet. */
char* SDL_GetPrefPath(const char* org, const char* app)
{
    (void)org;
    if (!app)
        app = "OpenXRay";

    char buffer[256];
    const int written = snprintf(buffer, sizeof(buffer), SYS_DEV_HDD0 "/game/%s/", app);
    if (written <= 0 || (size_t)written >= sizeof(buffer))
    {
        ps3_sdl_set_error("preference path too long");
        return NULL;
    }

    char* result = (char*)malloc(strlen(buffer) + 1);
    if (!result)
    {
        ps3_sdl_set_error("out of memory");
        return NULL;
    }
    memcpy(result, buffer, strlen(buffer) + 1);
    return result;
}

/* --- CPU features ------------------------------------------------------- */
/* PS3-STUB: the Cell PPU has neither x86 nor ARM SIMD. AltiVec (VMX) is part
 * of -mcpu=cell, so that one is reported as available. */
SDL_bool SDL_HasRDTSC(void)     { return SDL_FALSE; }
SDL_bool SDL_HasMMX(void)       { return SDL_FALSE; }
SDL_bool SDL_Has3DNow(void)     { return SDL_FALSE; }
SDL_bool SDL_HasSSE(void)       { return SDL_FALSE; }
SDL_bool SDL_HasSSE2(void)      { return SDL_FALSE; }
SDL_bool SDL_HasSSE3(void)      { return SDL_FALSE; }
SDL_bool SDL_HasSSE41(void)     { return SDL_FALSE; }
SDL_bool SDL_HasSSE42(void)     { return SDL_FALSE; }
SDL_bool SDL_HasAVX(void)       { return SDL_FALSE; }
SDL_bool SDL_HasAVX2(void)      { return SDL_FALSE; }
SDL_bool SDL_HasAVX512F(void)   { return SDL_FALSE; }
SDL_bool SDL_HasAltiVec(void)   { return SDL_TRUE; }
SDL_bool SDL_HasNEON(void)      { return SDL_FALSE; }
SDL_bool SDL_HasARMSIMD(void)   { return SDL_FALSE; }
SDL_bool SDL_HasLSX(void)       { return SDL_FALSE; }
SDL_bool SDL_HasLASX(void)      { return SDL_FALSE; }

/* --- clipboard ---------------------------------------------------------- */
/* PS3-STUB: no clipboard on the PS3; all three fail like SDL does when the
 * video subsystem is not initialized. */
int SDL_SetClipboardText(const char* text)
{
    (void)text;
    ps3_sdl_set_error("clipboard is not available on the PS3");
    return -1;
}

char* SDL_GetClipboardText(void)
{
    ps3_sdl_set_error("clipboard is not available on the PS3");
    return NULL;
}

SDL_bool SDL_HasClipboardText(void)
{
    return SDL_FALSE;
}

/* --- message boxes ------------------------------------------------------ */
/* PS3-STUB: no GUI dialog; everything is printed to the TTY instead. */
int SDL_ShowSimpleMessageBox(Uint32 flags, const char* title, const char* message, SDL_Window* window)
{
    (void)flags;
    (void)window;
    printf("[SDL message box] %s: %s\n", title ? title : "", message ? message : "");
    return 0;
}

int SDL_ShowMessageBox(const SDL_MessageBoxData* data, int* buttonid)
{
    if (!data)
    {
        ps3_sdl_set_error("invalid message box data");
        return -1;
    }

    printf("[SDL message box] %s: %s\n", data->title ? data->title : "",
        data->message ? data->message : "");

    if (buttonid)
        *buttonid = (data->numbuttons > 0 && data->buttons) ? data->buttons[0].buttonid : 0;
    return 0;
}

/* --- assertions --------------------------------------------------------- */
static SDL_AssertionHandler g_assertHandler = NULL;
static void* g_assertUserData = NULL;

void SDL_SetAssertionHandler(SDL_AssertionHandler handler, void* userdata)
{
    g_assertHandler = handler;
    g_assertUserData = userdata;
}

/* --- logging ------------------------------------------------------------ */
/* PS3-STUB: the default SDL log sink. xrCore installs its own via
 * SDL_LogSetOutputFunction(); this one exists so that early SDL-level logs
 * still reach stdout. */
static SDL_LogOutputFunction g_logOutput = NULL;
static void* g_logUserData = NULL;

void SDL_LogSetOutputFunction(SDL_LogOutputFunction callback, void* userdata)
{
    g_logOutput = callback;
    g_logUserData = userdata;
}

void SDL_LogGetOutputFunction(SDL_LogOutputFunction* callback, void** userdata)
{
    if (callback)
        *callback = g_logOutput;
    if (userdata)
        *userdata = g_logUserData;
}

/* --- dynamic loading ---------------------------------------------------- */
void* SDL_LoadObject(const char* sofile)
{
    ps3_sdl_set_error("SDL_LoadObject: dynamic loading is not supported on the PS3");
    (void)sofile;
    return NULL;
}

void* SDL_LoadFunction(void* handle, const char* name)
{
    (void)handle;
    (void)name;
    ps3_sdl_set_error("SDL_LoadFunction: dynamic loading is not supported on the PS3");
    return NULL;
}

void SDL_UnloadObject(void* handle)
{
    (void)handle;
}

/* --- SDL_stdinc.h string helpers ---------------------------------------- */
/* PS3-STUB: plain reimplementations of the SDL helpers OpenXRay's
 * Platform.inl maps onto (itoa/strupr). */
char* SDL_strrev(char* str)
{
    if (!str)
        return NULL;
    const size_t len = strlen(str);
    for (size_t i = 0, j = len ? len - 1 : 0; i < j; ++i, --j)
    {
        const char tmp = str[i];
        str[i] = str[j];
        str[j] = tmp;
    }
    return str;
}

char* SDL_strupr(char* str)
{
    if (!str)
        return NULL;
    for (char* p = str; *p; ++p)
    {
        if (*p >= 'a' && *p <= 'z')
            *p = (char)(*p - 'a' + 'A');
    }
    return str;
}

char* SDL_strlwr(char* str)
{
    if (!str)
        return NULL;
    for (char* p = str; *p; ++p)
    {
        if (*p >= 'A' && *p <= 'Z')
            *p = (char)(*p - 'A' + 'a');
    }
    return str;
}

char* SDL_itoa(int value, char* str, int radix)
{
    if (!str)
        return NULL;
    if (radix < 2 || radix > 36)
        return NULL;

    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    char buffer[34];
    int i = 0;
    int negative = 0;
    unsigned int magnitude;

    if (radix == 10 && value < 0)
    {
        negative = 1;
        magnitude = (unsigned int)(-(value + 1)) + 1u;
    }
    else
    {
        magnitude = (unsigned int)value;
    }

    do
    {
        buffer[i++] = digits[magnitude % (unsigned int)radix];
        magnitude /= (unsigned int)radix;
    } while (magnitude && i < (int)sizeof(buffer) - 1);

    if (negative)
        buffer[i++] = '-';

    int out = 0;
    while (i > 0)
        str[out++] = buffer[--i];
    str[out] = 0;
    return str;
}


/* --- xrEngine SDL2 surface (PS3-STUB) ----------------------------------- */
/* SDL_Init/Quit, the event queue and the gamecontroller/pad backend live in
 * sdl_ps3_events.c / sdl_ps3_input.c; display modes and SDL_Window state live
 * in sdl_ps3_video.c. There is still no real RSX/GL context, keyboard/mouse
 * hardware or graphics surface on the PS3; these remaining helpers keep
 * documented failure/no-op values. */
const char* SDL_GetCurrentVideoDriver(void) { return "ps3"; }

int SDL_SetHint(const char* name, const char* value) { (void)name; (void)value; return 0; }
const char* SDL_GetHint(const char* name) { (void)name; return NULL; }
void SDL_StartTextInput(void) {}
void SDL_StopTextInput(void) {}
void SDL_SetTextInputRect(const SDL_Rect* rect) { (void)rect; }
SDL_Window* SDL_GetKeyboardFocus(void) { return NULL; }
SDL_Keymod SDL_GetModState(void) { return KMOD_NONE; }
SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode scancode) { return (SDL_Keycode)scancode; }
const char* SDL_GetKeyName(SDL_Keycode key) { (void)key; return ""; }
Uint32 SDL_GetMouseState(int* x, int* y) { if (x) *x = 0; if (y) *y = 0; return 0; }
Uint32 SDL_GetGlobalMouseState(int* x, int* y) { if (x) *x = 0; if (y) *y = 0; return 0; }
void SDL_WarpMouseInWindow(SDL_Window* window, int x, int y) { (void)window; (void)x; (void)y; }
int SDL_WarpMouseGlobal(int x, int y) { (void)x; (void)y; return -1; }
int SDL_SetRelativeMouseMode(SDL_bool enabled) { (void)enabled; return -1; }
int SDL_CaptureMouse(SDL_bool enabled) { (void)enabled; return -1; }
int SDL_ShowCursor(int toggle) { (void)toggle; return 0; }
SDL_Cursor* SDL_CreateSystemCursor(SDL_SystemCursor id) { (void)id; return NULL; }
void SDL_SetCursor(SDL_Cursor* cursor) { (void)cursor; }
void SDL_FreeCursor(SDL_Cursor* cursor) { (void)cursor; }
SDL_Surface* SDL_CreateRGBSurfaceFrom(void* pixels, int width, int height, int depth, int pitch,
    Uint32 Rmask, Uint32 Gmask, Uint32 Bmask, Uint32 Amask)
{
    (void)pixels; (void)width; (void)height; (void)depth; (void)pitch;
    (void)Rmask; (void)Gmask; (void)Bmask; (void)Amask;
    return NULL;
}
SDL_Surface* SDL_SetVideoMode(int width, int height, int bpp, Uint32 flags)
{
    (void)width; (void)height; (void)bpp; (void)flags;
    return NULL;
}
void SDL_FreeSurface(SDL_Surface* surface) { (void)surface; }
SDL_Surface* SDL_LoadBMP(const char* file) { (void)file; return NULL; }
int SDL_LockSurface(SDL_Surface* surface) { (void)surface; return -1; }
void SDL_UnlockSurface(SDL_Surface* surface) { (void)surface; }
int SDL_BlitSurface(SDL_Surface* src, const SDL_Rect* srcrect, SDL_Surface* dst, SDL_Rect* dstrect)
{
    (void)src; (void)srcrect; (void)dst; (void)dstrect;
    return -1;
}
SDL_Overlay* SDL_CreateYUVOverlay(int width, int height, Uint32 format, SDL_Surface* display)
{
    (void)width; (void)height; (void)format; (void)display;
    return NULL;
}
int SDL_LockYUVOverlay(SDL_Overlay* overlay) { (void)overlay; return -1; }
void SDL_UnlockYUVOverlay(SDL_Overlay* overlay) { (void)overlay; }
int SDL_DisplayYUVOverlay(SDL_Overlay* overlay, SDL_Rect* dstrect) { (void)overlay; (void)dstrect; return -1; }
