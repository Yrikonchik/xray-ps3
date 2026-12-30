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

static void ps3_sdl_set_error(const char* msg)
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

/* --- events ------------------------------------------------------------- */
/* PS3-STUB: nothing to pump until a real input backend exists. */
void SDL_PumpEvents(void)
{
}

/* --- dynamic loading ---------------------------------------------------- */void* SDL_LoadObject(const char* sofile)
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
/* No windowing/input/gamecontroller backend exists on the PS3 yet; these
 * satisfy the xrEngine compile/link target with documented failure/no-op
 * values. Replace with a real backend one subsystem at a time. */
int SDL_Init(Uint32 flags)
{
    (void)flags;
    return 0;
}

void SDL_Quit(void) {}
SDL_bool SDL_QuitRequested(void) { return SDL_FALSE; }
const char* SDL_GetCurrentVideoDriver(void) { return "ps3"; }

SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags)
{
    (void)title; (void)x; (void)y; (void)w; (void)h; (void)flags;
    ps3_sdl_set_error("SDL video window is not implemented on the PS3");
    return NULL;
}
void SDL_DestroyWindow(SDL_Window* window) { (void)window; }
Uint32 SDL_GetWindowFlags(SDL_Window* window) { (void)window; return 0; }
SDL_Window* SDL_GetWindowFromID(Uint32 id) { (void)id; return NULL; }
SDL_Surface* SDL_GetWindowSurface(SDL_Window* window) { (void)window; return NULL; }
int SDL_UpdateWindowSurface(SDL_Window* window) { (void)window; return -1; }
int SDL_SetWindowDisplayMode(SDL_Window* window, const SDL_DisplayMode* mode) { (void)window; (void)mode; return -1; }
int SDL_GetWindowDisplayMode(SDL_Window* window, SDL_DisplayMode* mode) { (void)window; (void)mode; return -1; }
void SDL_SetWindowPosition(SDL_Window* window, int x, int y) { (void)window; (void)x; (void)y; }
void SDL_GetWindowPosition(SDL_Window* window, int* x, int* y) { (void)window; if (x) *x = 0; if (y) *y = 0; }
void SDL_SetWindowSize(SDL_Window* window, int w, int h) { (void)window; (void)w; (void)h; }
void SDL_GetWindowSize(SDL_Window* window, int* w, int* h) { (void)window; if (w) *w = 0; if (h) *h = 0; }
int SDL_GetWindowBordersSize(SDL_Window* window, int* top, int* left, int* bottom, int* right)
{
    (void)window;
    if (top) *top = 0; if (left) *left = 0; if (bottom) *bottom = 0; if (right) *right = 0;
    return 0;
}
int SDL_GetWindowDisplayIndex(SDL_Window* window) { (void)window; return 0; }
void SDL_SetWindowTitle(SDL_Window* window, const char* title) { (void)window; (void)title; }
void SDL_SetWindowIcon(SDL_Window* window, SDL_Surface* icon) { (void)window; (void)icon; }
int SDL_SetWindowOpacity(SDL_Window* window, float opacity) { (void)window; (void)opacity; return -1; }
int SDL_SetWindowModalFor(SDL_Window* modal, SDL_Window* parent) { (void)modal; (void)parent; return -1; }
void SDL_SetWindowResizable(SDL_Window* window, SDL_bool resizable) { (void)window; (void)resizable; }
void SDL_SetWindowBordered(SDL_Window* window, SDL_bool bordered) { (void)window; (void)bordered; }
void SDL_SetWindowAlwaysOnTop(SDL_Window* window, SDL_bool on_top) { (void)window; (void)on_top; }
void SDL_SetWindowGrab(SDL_Window* window, SDL_bool grabbed) { (void)window; (void)grabbed; }
int SDL_SetWindowFullscreen(SDL_Window* window, Uint32 flags) { (void)window; (void)flags; return -1; }
void SDL_SetWindowMinimumSize(SDL_Window* window, int min_w, int min_h) { (void)window; (void)min_w; (void)min_h; }
int SDL_SetWindowHitTest(SDL_Window* window, SDL_HitTest callback, void* callback_data)
{
    (void)window; (void)callback; (void)callback_data;
    return -1;
}
void SDL_ShowWindow(SDL_Window* window) { (void)window; }
void SDL_HideWindow(SDL_Window* window) { (void)window; }
void SDL_RaiseWindow(SDL_Window* window) { (void)window; }
void SDL_MinimizeWindow(SDL_Window* window) { (void)window; }
SDL_bool SDL_GetWindowWMInfo(SDL_Window* window, SDL_SysWMinfo* info) { (void)window; (void)info; return SDL_FALSE; }
int SDL_GetNumVideoDisplays(void) { return 0; }
const char* SDL_GetDisplayName(int display_index) { (void)display_index; return ""; }
int SDL_GetNumDisplayModes(int display_index) { (void)display_index; return 0; }
int SDL_GetDisplayMode(int display_index, int mode_index, SDL_DisplayMode* mode)
{
    (void)display_index; (void)mode_index; (void)mode;
    return -1;
}
int SDL_GetCurrentDisplayMode(int display_index, SDL_DisplayMode* mode)
{
    (void)display_index; (void)mode;
    return -1;
}
SDL_DisplayMode* SDL_GetClosestDisplayMode(int display_index, const SDL_DisplayMode* mode, SDL_DisplayMode* closest)
{
    (void)display_index; (void)mode; (void)closest;
    return NULL;
}
int SDL_GetDisplayBounds(int display_index, SDL_Rect* rect) { (void)display_index; (void)rect; return -1; }
int SDL_GetDisplayUsableBounds(int display_index, SDL_Rect* rect) { (void)display_index; (void)rect; return -1; }
int SDL_GetDisplayDPI(int display_index, float* ddpi, float* hdpi, float* vdpi)
{
    (void)display_index; (void)ddpi; (void)hdpi; (void)vdpi;
    return -1;
}
int SDL_SetHint(const char* name, const char* value) { (void)name; (void)value; return 0; }
const char* SDL_GetHint(const char* name) { (void)name; return NULL; }
void SDL_StartTextInput(void) {}
void SDL_StopTextInput(void) {}
void SDL_SetTextInputRect(const SDL_Rect* rect) { (void)rect; }
SDL_Window* SDL_GetKeyboardFocus(void) { return NULL; }
SDL_Keymod SDL_GetModState(void) { return KMOD_NONE; }
SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode scancode) { return (SDL_Keycode)scancode; }
const char* SDL_GetKeyName(SDL_Keycode key) { (void)key; return ""; }
int SDL_PeepEvents(SDL_Event* events, int numevents, int action, Uint32 minType, Uint32 maxType)
{
    (void)events; (void)numevents; (void)action; (void)minType; (void)maxType;
    return 0;
}
int SDL_PushEvent(SDL_Event* event) { (void)event; return 0; }
int SDL_FlushEvent(Uint32 type) { (void)type; return 0; }
void SDL_FlushEvents(Uint32 minType, Uint32 maxType) { (void)minType; (void)maxType; }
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
int SDL_NumJoysticks(void) { return 0; }
SDL_bool SDL_IsGameController(int joystick_index) { (void)joystick_index; return SDL_FALSE; }
SDL_GameController* SDL_GameControllerOpen(int joystick_index) { (void)joystick_index; return NULL; }
void SDL_GameControllerClose(SDL_GameController* gamecontroller) { (void)gamecontroller; }
SDL_GameController* SDL_GameControllerFromInstanceID(SDL_JoystickID joyid) { (void)joyid; return NULL; }
Sint16 SDL_GameControllerGetAxis(SDL_GameController* gamecontroller, SDL_GameControllerAxis axis)
{
    (void)gamecontroller; (void)axis;
    return 0;
}
int SDL_GameControllerRumble(SDL_GameController* gamecontroller, Uint16 low_frequency_rumble,
    Uint16 high_frequency_rumble, Uint32 duration_ms)
{
    (void)gamecontroller; (void)low_frequency_rumble; (void)high_frequency_rumble; (void)duration_ms;
    return -1;
}
int SDL_GameControllerRumbleTriggers(SDL_GameController* gamecontroller, Uint16 left_rumble,
    Uint16 right_rumble, Uint32 duration_ms)
{
    (void)gamecontroller; (void)left_rumble; (void)right_rumble; (void)duration_ms;
    return -1;
}
int SDL_GameControllerSetSensorEnabled(SDL_GameController* gamecontroller, SDL_SensorType type,
    SDL_bool enabled)
{
    (void)gamecontroller; (void)type; (void)enabled;
    return -1;
}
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
