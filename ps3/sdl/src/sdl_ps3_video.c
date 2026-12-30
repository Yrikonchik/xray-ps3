/*
 * PS3-STUB: SDL2 display-mode and window state layer.
 *
 * Display modes come from the PSL1GHT video queries (videoGetResolutionAvailability
 * / videoGetResolution) for the primary output and are sorted smallest first.
 * SDL_Window objects are real bookkeeping (id, size, position, flags, title,
 * display mode, min size, hit-test/opacity state) and push SHOWN/HIDDEN/
 * FOCUS_GAINED/FOCUS_LOST/MINIMIZED window events into the SDL event queue so
 * xrEngine's device can activate/pause. No RSX surface or GL context is
 * created here yet; SDL_CreateWindow does not configure video (the future
 * renderer module owns RSX setup).
 */
#include "sdl_ps3_events.h"
#include "sdl_ps3_internal.h"

#include <SDL.h>

#include <sysutil/video.h>
#include <string.h>

#define PS3_SDL_MAX_WINDOWS 8
#define PS3_SDL_MAX_MODES 16

struct SDL_Window
{
    int in_use;
    Uint32 id;
    Uint32 flags;
    int x;
    int y;
    int w;
    int h;
    int min_w;
    int min_h;
    int display_index;
    char title[128];
    SDL_DisplayMode display_mode;
    float opacity;
    SDL_HitTest hit_test;
    void* hit_test_data;
};

static SDL_Window g_windows[PS3_SDL_MAX_WINDOWS];
static Uint32 g_next_window_id = 1;
static SDL_Window* g_focused_window = NULL;

static SDL_DisplayMode g_modes[PS3_SDL_MAX_MODES];
static int g_mode_count = 0;
static int g_modes_initialised = 0;

static void push_window_event(SDL_Window* window, Uint8 event, Sint32 data1, Sint32 data2)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_WINDOWEVENT;
    ev.window.timestamp = SDL_GetTicks();
    ev.window.windowID = window->id;
    ev.window.event = event;
    ev.window.data1 = data1;
    ev.window.data2 = data2;
    ps3_sdl_events_push(&ev);
}

static int display_valid(int display_index)
{
    return display_index == 0;
}

static int refresh_rate_from_mask(u16 mask)
{
    if (mask & VIDEO_REFRESH_60HZ)
        return 60;
    if (mask & VIDEO_REFRESH_59_94HZ)
        return 60;
    if (mask & VIDEO_REFRESH_50HZ)
        return 50;
    if (mask & VIDEO_REFRESH_30HZ)
        return 30;
    return 60;
}

static int current_refresh_rate(void)
{
    videoState state;
    memset(&state, 0, sizeof(state));
    if (videoGetState(VIDEO_PRIMARY, 0, &state) == 0)
        return refresh_rate_from_mask(state.displayMode.refreshRates);
    return 60;
}

static void sort_modes(void)
{
    for (int i = 1; i < g_mode_count; ++i)
    {
        SDL_DisplayMode key = g_modes[i];
        int j = i - 1;
        while (j >= 0)
        {
            const int left_area = g_modes[j].w * g_modes[j].h;
            const int key_area = key.w * key.h;
            if (left_area < key_area ||
                (left_area == key_area && g_modes[j].refresh_rate <= key.refresh_rate))
                break;
            g_modes[j + 1] = g_modes[j];
            --j;
        }
        g_modes[j + 1] = key;
    }
}

static void ensure_modes(void)
{
    if (g_modes_initialised)
        return;
    g_modes_initialised = 1;
    g_mode_count = 0;

    static const u32 kCandidates[] =
    {
        VIDEO_RESOLUTION_480,
        VIDEO_RESOLUTION_576,
        VIDEO_RESOLUTION_720,
        VIDEO_RESOLUTION_1080,
        VIDEO_RESOLUTION_1600x1080,
        VIDEO_RESOLUTION_1440x1080,
        VIDEO_RESOLUTION_1280x1080,
        VIDEO_RESOLUTION_960x1080,
    };

    const int refresh = current_refresh_rate();
    for (size_t i = 0; i < sizeof(kCandidates) / sizeof(kCandidates[0]); ++i)
    {
        if (g_mode_count >= PS3_SDL_MAX_MODES)
            break;
        if (videoGetResolutionAvailability(VIDEO_PRIMARY, kCandidates[i], VIDEO_ASPECT_AUTO, 0) != 1)
            continue;

        videoResolution resolution;
        memset(&resolution, 0, sizeof(resolution));
        if (videoGetResolution((s32)kCandidates[i], &resolution) != 0)
            continue;
        if (resolution.width == 0 || resolution.height == 0)
            continue;

        SDL_DisplayMode mode;
        memset(&mode, 0, sizeof(mode));
        mode.format = SDL_PIXELFORMAT_UNKNOWN;
        mode.w = resolution.width;
        mode.h = resolution.height;
        mode.refresh_rate = refresh;
        g_modes[g_mode_count++] = mode;
    }

    if (g_mode_count == 0)
    {
        SDL_DisplayMode fallback;
        memset(&fallback, 0, sizeof(fallback));
        fallback.w = 1280;
        fallback.h = 720;
        fallback.refresh_rate = refresh;
        g_modes[g_mode_count++] = fallback;
    }
    sort_modes();
}

static SDL_DisplayMode fallback_current_mode(void)
{
    ensure_modes();

    videoState state;
    memset(&state, 0, sizeof(state));
    if (videoGetState(VIDEO_PRIMARY, 0, &state) == 0)
    {
        videoResolution resolution;
        memset(&resolution, 0, sizeof(resolution));
        if (videoGetResolution((s32)state.displayMode.resolution, &resolution) == 0 &&
            resolution.width != 0 && resolution.height != 0)
        {
            SDL_DisplayMode mode;
            memset(&mode, 0, sizeof(mode));
            mode.w = resolution.width;
            mode.h = resolution.height;
            mode.refresh_rate = refresh_rate_from_mask(state.displayMode.refreshRates);
            return mode;
        }
    }
    return g_modes[0];
}

static SDL_Window* window_from_pointer(SDL_Window* window)
{
    if (window == NULL)
        return NULL;
    for (int i = 0; i < PS3_SDL_MAX_WINDOWS; ++i)
    {
        if (window == &g_windows[i] && g_windows[i].in_use)
            return window;
    }
    return NULL;
}

static void focus_window(SDL_Window* window)
{
    if (window != NULL && !window_from_pointer(window))
        return;
    if (g_focused_window == window)
        return;

    if (g_focused_window != NULL)
    {
        g_focused_window->flags &= ~(SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
        push_window_event(g_focused_window, SDL_WINDOWEVENT_FOCUS_LOST, 0, 0);
    }

    g_focused_window = window;
    if (window != NULL)
    {
        window->flags |= SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
        push_window_event(window, SDL_WINDOWEVENT_FOCUS_GAINED, 0, 0);
    }
}

SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags)
{
    if (w <= 0 || h <= 0)
    {
        ps3_sdl_set_error("SDL_CreateWindow: invalid size");
        return NULL;
    }

    SDL_Window* window = NULL;
    for (int i = 0; i < PS3_SDL_MAX_WINDOWS; ++i)
    {
        if (!g_windows[i].in_use)
        {
            window = &g_windows[i];
            break;
        }
    }
    if (window == NULL)
    {
        ps3_sdl_set_error("SDL_CreateWindow: too many windows");
        return NULL;
    }

    memset(window, 0, sizeof(*window));
    window->in_use = 1;
    window->id = g_next_window_id++;
    window->w = w;
    window->h = h;
    window->min_w = 1;
    window->min_h = 1;
    window->opacity = 1.0f;
    window->display_index = 0;
    window->flags = flags;
    if (title != NULL)
        SDL_strlcpy(window->title, title, sizeof(window->title));

    SDL_DisplayMode current = fallback_current_mode();
    window->display_mode = current;

    const SDL_Rect bounds = { 0, 0, current.w, current.h };
    const int centered_x = (x == SDL_WINDOWPOS_CENTERED) ||
                           ((Uint32)x & 0xffff0000u) == SDL_WINDOWPOS_CENTERED_MASK ||
                           x == 0;
    const int centered_y = (y == SDL_WINDOWPOS_CENTERED) ||
                           ((Uint32)y & 0xffff0000u) == SDL_WINDOWPOS_CENTERED_MASK ||
                           y == 0;
    window->x = centered_x ? (bounds.w - w) / 2 : x;
    window->y = centered_y ? (bounds.h - h) / 2 : y;

    const int hidden = (flags & SDL_WINDOW_HIDDEN) != 0;
    if (hidden)
    {
        window->flags &= ~(SDL_WINDOW_SHOWN | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
        window->flags |= SDL_WINDOW_HIDDEN;
    }
    else
    {
        window->flags &= ~SDL_WINDOW_HIDDEN;
        window->flags |= SDL_WINDOW_SHOWN;
        push_window_event(window, SDL_WINDOWEVENT_SHOWN, 0, 0);
        focus_window(window);
    }
    return window;
}

void SDL_DestroyWindow(SDL_Window* window)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if (g_focused_window == window)
    {
        window->flags &= ~(SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
        push_window_event(window, SDL_WINDOWEVENT_FOCUS_LOST, 0, 0);
        g_focused_window = NULL;
    }
    window->in_use = 0;
    window->id = 0;
    memset(window, 0, sizeof(*window));
}

Uint32 SDL_GetWindowFlags(SDL_Window* window)
{
    window = window_from_pointer(window);
    return window ? window->flags : 0;
}

SDL_Window* SDL_GetWindowFromID(Uint32 id)
{
    if (id == 0)
        return NULL;
    for (int i = 0; i < PS3_SDL_MAX_WINDOWS; ++i)
    {
        if (g_windows[i].in_use && g_windows[i].id == id)
            return &g_windows[i];
    }
    return NULL;
}

SDL_Surface* SDL_GetWindowSurface(SDL_Window* window)
{
    (void)window;
    ps3_sdl_set_error("SDL_GetWindowSurface is not implemented on the PS3");
    return NULL;
}

int SDL_UpdateWindowSurface(SDL_Window* window)
{
    (void)window;
    return -1;
}

int SDL_SetWindowDisplayMode(SDL_Window* window, const SDL_DisplayMode* mode)
{
    window = window_from_pointer(window);
    if (window == NULL || mode == NULL || mode->w <= 0 || mode->h <= 0)
    {
        ps3_sdl_set_error("SDL_SetWindowDisplayMode: invalid window or mode");
        return -1;
    }
    window->display_mode = *mode;
    return 0;
}

int SDL_GetWindowDisplayMode(SDL_Window* window, SDL_DisplayMode* mode)
{
    window = window_from_pointer(window);
    if (window == NULL || mode == NULL)
        return -1;
    *mode = window->display_mode;
    mode->w = window->w;
    mode->h = window->h;
    return 0;
}

void SDL_SetWindowPosition(SDL_Window* window, int x, int y)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    const SDL_Rect bounds = { 0, 0, window->display_mode.w, window->display_mode.h };
    if (x == SDL_WINDOWPOS_CENTERED || (Uint32)x == SDL_WINDOWPOS_CENTERED_MASK)
        x = (bounds.w - window->w) / 2;
    if (y == SDL_WINDOWPOS_CENTERED || (Uint32)y == SDL_WINDOWPOS_CENTERED_MASK)
        y = (bounds.h - window->h) / 2;
    window->x = x;
    window->y = y;
}

void SDL_GetWindowPosition(SDL_Window* window, int* x, int* y)
{
    window = window_from_pointer(window);
    if (x)
        *x = window ? window->x : 0;
    if (y)
        *y = window ? window->y : 0;
}

void SDL_SetWindowSize(SDL_Window* window, int w, int h)
{
    window = window_from_pointer(window);
    if (window == NULL || w <= 0 || h <= 0)
        return;
    if (w < window->min_w)
        w = window->min_w;
    if (h < window->min_h)
        h = window->min_h;
    window->w = w;
    window->h = h;
}

void SDL_GetWindowSize(SDL_Window* window, int* w, int* h)
{
    window = window_from_pointer(window);
    if (w)
        *w = window ? window->w : 0;
    if (h)
        *h = window ? window->h : 0;
}

int SDL_GetWindowBordersSize(SDL_Window* window, int* top, int* left, int* bottom, int* right)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return -1;
    if (top) *top = 0;
    if (left) *left = 0;
    if (bottom) *bottom = 0;
    if (right) *right = 0;
    return 0;
}

int SDL_GetWindowDisplayIndex(SDL_Window* window)
{
    window = window_from_pointer(window);
    return window ? window->display_index : -1;
}

void SDL_SetWindowTitle(SDL_Window* window, const char* title)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    SDL_strlcpy(window->title, title ? title : "", sizeof(window->title));
}

void SDL_SetWindowIcon(SDL_Window* window, SDL_Surface* icon)
{
    (void)window;
    (void)icon;
}

int SDL_SetWindowOpacity(SDL_Window* window, float opacity)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return -1;
    window->opacity = opacity;
    return 0;
}

int SDL_SetWindowModalFor(SDL_Window* modal, SDL_Window* parent)
{
    (void)modal;
    (void)parent;
    return -1;
}

void SDL_SetWindowResizable(SDL_Window* window, SDL_bool resizable)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if (resizable)
        window->flags |= SDL_WINDOW_RESIZABLE;
    else
        window->flags &= ~SDL_WINDOW_RESIZABLE;
}

void SDL_SetWindowBordered(SDL_Window* window, SDL_bool bordered)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if (bordered)
        window->flags &= ~SDL_WINDOW_BORDERLESS;
    else
        window->flags |= SDL_WINDOW_BORDERLESS;
}

void SDL_SetWindowAlwaysOnTop(SDL_Window* window, SDL_bool on_top)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if (on_top)
        window->flags |= SDL_WINDOW_ALWAYS_ON_TOP;
    else
        window->flags &= ~SDL_WINDOW_ALWAYS_ON_TOP;
}

void SDL_SetWindowGrab(SDL_Window* window, SDL_bool grabbed)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if (grabbed)
        window->flags |= SDL_WINDOW_MOUSE_GRABBED | SDL_WINDOW_KEYBOARD_GRABBED;
    else
        window->flags &= ~(SDL_WINDOW_MOUSE_GRABBED | SDL_WINDOW_KEYBOARD_GRABBED);
}

int SDL_SetWindowFullscreen(SDL_Window* window, Uint32 flags)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return -1;
    window->flags &= ~(SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (flags & SDL_WINDOW_FULLSCREEN_DESKTOP)
        window->flags |= SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP;
    else if (flags & SDL_WINDOW_FULLSCREEN)
        window->flags |= SDL_WINDOW_FULLSCREEN;
    return 0;
}

void SDL_SetWindowMinimumSize(SDL_Window* window, int min_w, int min_h)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    window->min_w = min_w > 0 ? min_w : 1;
    window->min_h = min_h > 0 ? min_h : 1;
    if (window->w < window->min_w)
        window->w = window->min_w;
    if (window->h < window->min_h)
        window->h = window->min_h;
}

int SDL_SetWindowHitTest(SDL_Window* window, SDL_HitTest callback, void* callback_data)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return -1;
    window->hit_test = callback;
    window->hit_test_data = callback_data;
    return 0;
}

void SDL_ShowWindow(SDL_Window* window)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    const int was_shown = (window->flags & SDL_WINDOW_SHOWN) != 0 &&
                          (window->flags & SDL_WINDOW_HIDDEN) == 0;
    window->flags &= ~(SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED);
    window->flags |= SDL_WINDOW_SHOWN;
    if (!was_shown)
        push_window_event(window, SDL_WINDOWEVENT_SHOWN, 0, 0);
    if (g_focused_window == NULL)
        focus_window(window);
}

void SDL_HideWindow(SDL_Window* window)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    const int was_shown = (window->flags & SDL_WINDOW_SHOWN) != 0;
    if (g_focused_window == window)
        focus_window(NULL);
    window->flags &= ~(SDL_WINDOW_SHOWN | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
    window->flags |= SDL_WINDOW_HIDDEN;
    if (was_shown)
        push_window_event(window, SDL_WINDOWEVENT_HIDDEN, 0, 0);
}

void SDL_RaiseWindow(SDL_Window* window)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if ((window->flags & SDL_WINDOW_SHOWN) != 0)
        focus_window(window);
}

void SDL_MinimizeWindow(SDL_Window* window)
{
    window = window_from_pointer(window);
    if (window == NULL)
        return;
    if (g_focused_window == window)
        focus_window(NULL);
    window->flags |= SDL_WINDOW_MINIMIZED;
    window->flags &= ~(SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
    push_window_event(window, SDL_WINDOWEVENT_MINIMIZED, 0, 0);
}

SDL_bool SDL_GetWindowWMInfo(SDL_Window* window, SDL_SysWMinfo* info)
{
    (void)window;
    (void)info;
    ps3_sdl_set_error("SDL_GetWindowWMInfo is not available on the PS3");
    return SDL_FALSE;
}

int SDL_GetNumVideoDisplays(void)
{
    return 1;
}

const char* SDL_GetDisplayName(int display_index)
{
    if (!display_valid(display_index))
    {
        ps3_sdl_set_error("SDL_GetDisplayName: invalid display");
        return "";
    }
    return "PS3 Video Output";
}

int SDL_GetNumDisplayModes(int display_index)
{
    if (!display_valid(display_index))
    {
        ps3_sdl_set_error("SDL_GetNumDisplayModes: invalid display");
        return -1;
    }
    ensure_modes();
    return g_mode_count;
}

int SDL_GetDisplayMode(int display_index, int mode_index, SDL_DisplayMode* mode)
{
    if (!display_valid(display_index) || mode == NULL)
    {
        ps3_sdl_set_error("SDL_GetDisplayMode: invalid argument");
        return -1;
    }
    ensure_modes();
    if (mode_index < 0 || mode_index >= g_mode_count)
    {
        ps3_sdl_set_error("SDL_GetDisplayMode: invalid mode index");
        return -1;
    }
    *mode = g_modes[mode_index];
    return 0;
}

int SDL_GetCurrentDisplayMode(int display_index, SDL_DisplayMode* mode)
{
    if (!display_valid(display_index) || mode == NULL)
    {
        ps3_sdl_set_error("SDL_GetCurrentDisplayMode: invalid argument");
        return -1;
    }
    *mode = fallback_current_mode();
    return 0;
}

SDL_DisplayMode* SDL_GetClosestDisplayMode(int display_index, const SDL_DisplayMode* mode,
    SDL_DisplayMode* closest)
{
    if (!display_valid(display_index) || mode == NULL || closest == NULL)
    {
        ps3_sdl_set_error("SDL_GetClosestDisplayMode: invalid argument");
        return NULL;
    }
    ensure_modes();

    int best = -1;
    int best_score = 0;
    for (int i = 0; i < g_mode_count; ++i)
    {
        int dx = g_modes[i].w - mode->w;
        int dy = g_modes[i].h - mode->h;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        int score = dx + dy;
        if (mode->refresh_rate > 0 && g_modes[i].refresh_rate != mode->refresh_rate)
            score += 10000;
        if (best < 0 || score < best_score)
        {
            best = i;
            best_score = score;
        }
    }
    if (best < 0)
        return NULL;
    *closest = g_modes[best];
    return closest;
}

int SDL_GetDisplayBounds(int display_index, SDL_Rect* rect)
{
    if (!display_valid(display_index) || rect == NULL)
        return -1;
    SDL_DisplayMode mode = fallback_current_mode();
    rect->x = 0;
    rect->y = 0;
    rect->w = mode.w;
    rect->h = mode.h;
    return 0;
}

int SDL_GetDisplayUsableBounds(int display_index, SDL_Rect* rect)
{
    return SDL_GetDisplayBounds(display_index, rect);
}

int SDL_GetDisplayDPI(int display_index, float* ddpi, float* hdpi, float* vdpi)
{
    if (!display_valid(display_index))
        return -1;
    ps3_sdl_set_error("SDL_GetDisplayDPI is not available on the PS3");
    (void)ddpi;
    (void)hdpi;
    (void)vdpi;
    return -1;
}
