/*
 * PS3 SDL2 event/input backend smoke test.
 *
 * Initialises SDL with gamecontroller support, pumps the PS3 pad backend for a
 * few seconds and logs hotplug/button/axis events. Exercises the same
 * SDL_PeepEvents/SDL_PumpEvents path xrEngine's CInput uses.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_sdl_test.log.
 * Build target: ps3_sdl_test (added by ps3/ps3-platform.cmake).
 */
#include <SDL.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_sdl_test.log",
    "/dev_usb000/ps3_sdl_test.log",
    "/dev_usb001/ps3_sdl_test.log",
    "ps3_sdl_test.log",
};

std::FILE* g_log = nullptr;

void emit(const char* format, ...)
{
    char buffer[512];

    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    std::printf("%s", buffer);
    std::fflush(stdout);

    if (g_log != nullptr)
    {
        std::fputs(buffer, g_log);
        std::fflush(g_log);
    }
}

void open_log()
{
    for (const char* path : kLogCandidates)
    {
        g_log = std::fopen(path, "w");
        if (g_log != nullptr)
        {
            emit("[ps3] log file: %s\n", path);
            return;
        }
    }
}

const char* button_name(int button)
{
    switch (button)
    {
    case SDL_CONTROLLER_BUTTON_A: return "A(cross)";
    case SDL_CONTROLLER_BUTTON_B: return "B(circle)";
    case SDL_CONTROLLER_BUTTON_X: return "X(square)";
    case SDL_CONTROLLER_BUTTON_Y: return "Y(triangle)";
    case SDL_CONTROLLER_BUTTON_BACK: return "BACK(select)";
    case SDL_CONTROLLER_BUTTON_START: return "START";
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "L3";
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "R3";
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "L1";
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "R1";
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return "UP";
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "DOWN";
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "LEFT";
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "RIGHT";
    default: return "?";
    }
}

const char* axis_name(int axis)
{
    switch (axis)
    {
    case SDL_CONTROLLER_AXIS_LEFTX: return "L_X";
    case SDL_CONTROLLER_AXIS_LEFTY: return "L_Y";
    case SDL_CONTROLLER_AXIS_RIGHTX: return "R_X";
    case SDL_CONTROLLER_AXIS_RIGHTY: return "R_Y";
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return "L2";
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return "R2";
    default: return "?";
    }
}

const char* window_event_name(int event)
{
    switch (event)
    {
    case SDL_WINDOWEVENT_SHOWN: return "shown";
    case SDL_WINDOWEVENT_HIDDEN: return "hidden";
    case SDL_WINDOWEVENT_MOVED: return "moved";
    case SDL_WINDOWEVENT_RESIZED: return "resized";
    case SDL_WINDOWEVENT_SIZE_CHANGED: return "size_changed";
    case SDL_WINDOWEVENT_MINIMIZED: return "minimized";
    case SDL_WINDOWEVENT_FOCUS_GAINED: return "focus_gained";
    case SDL_WINDOWEVENT_FOCUS_LOST: return "focus_lost";
    default: return "?";
    }
}

bool test_video()
{
    bool ok = true;

    const int displays = SDL_GetNumVideoDisplays();
    emit("[ps3] video: displays=%d\n", displays);
    ok = ok && displays == 1;
    if (displays > 0)
    {
        emit("[ps3] video: display 0 name=\"%s\"\n", SDL_GetDisplayName(0));
        const int modes = SDL_GetNumDisplayModes(0);
        emit("[ps3] video: modes=%d\n", modes);
        ok = ok && modes > 0;
        for (int i = 0; i < modes; ++i)
        {
            SDL_DisplayMode mode;
            std::memset(&mode, 0, sizeof(mode));
            if (SDL_GetDisplayMode(0, i, &mode) == 0)
                emit("[ps3] video: mode %d: %dx%d @%dHz\n", i, mode.w, mode.h, mode.refresh_rate);
            else
                ok = false;
        }

        SDL_DisplayMode current;
        std::memset(&current, 0, sizeof(current));
        if (SDL_GetCurrentDisplayMode(0, &current) == 0)
            emit("[ps3] video: current %dx%d @%dHz\n", current.w, current.h, current.refresh_rate);
        else
            ok = false;

        SDL_Rect bounds;
        std::memset(&bounds, 0, sizeof(bounds));
        if (SDL_GetDisplayBounds(0, &bounds) == 0)
            emit("[ps3] video: bounds %dx%d+%d+%d\n", bounds.w, bounds.h, bounds.x, bounds.y);
        else
            ok = false;

        SDL_DisplayMode want;
        SDL_DisplayMode closest;
        std::memset(&want, 0, sizeof(want));
        std::memset(&closest, 0, sizeof(closest));
        want.w = 1024;
        want.h = 768;
        want.refresh_rate = 60;
        if (SDL_GetClosestDisplayMode(0, &want, &closest) != nullptr)
            emit("[ps3] video: closest to 1024x768@60 = %dx%d @%dHz\n",
                closest.w, closest.h, closest.refresh_rate);
        else
            ok = false;

        if (SDL_GetDisplayMode(0, 999, &current) == 0)
            ok = false;
    }

    SDL_Window* window = SDL_CreateWindow("ps3 sdl test", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, 640, 480, SDL_WINDOW_RESIZABLE);
    emit("[ps3] window: create 640x480 = %s\n", window ? "ok" : "failed");
    if (window == nullptr)
        return false;

    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(window, &x, &y);
    SDL_GetWindowSize(window, &w, &h);
    Uint32 flags = SDL_GetWindowFlags(window);
    emit("[ps3] window: pos=%d,%d size=%dx%d flags=0x%x (shown=%d focus=%d resizable=%d) display=%d\n",
        x, y, w, h, flags,
        (flags & SDL_WINDOW_SHOWN) != 0,
        (flags & SDL_WINDOW_INPUT_FOCUS) != 0,
        (flags & SDL_WINDOW_RESIZABLE) != 0,
        SDL_GetWindowDisplayIndex(window));
    ok = ok && w == 640 && h == 480 && (flags & SDL_WINDOW_SHOWN) != 0 &&
         (flags & SDL_WINDOW_INPUT_FOCUS) != 0 && (flags & SDL_WINDOW_RESIZABLE) != 0;

    SDL_SetWindowMinimumSize(window, 320, 240);
    SDL_SetWindowSize(window, 800, 600);
    SDL_GetWindowSize(window, &w, &h);
    emit("[ps3] window: resize -> %dx%d\n", w, h);
    ok = ok && w == 800 && h == 600;

    SDL_SetWindowSize(window, 100, 100);
    SDL_GetWindowSize(window, &w, &h);
    emit("[ps3] window: min clamp -> %dx%d\n", w, h);
    ok = ok && w == 320 && h == 240;

    SDL_SetWindowPosition(window, 10, 20);
    SDL_GetWindowPosition(window, &x, &y);
    emit("[ps3] window: move -> %d,%d\n", x, y);
    ok = ok && x == 10 && y == 20;

    SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN);
    flags = SDL_GetWindowFlags(window);
    ok = ok && (flags & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_SetWindowFullscreen(window, SDL_DISABLE);
    flags = SDL_GetWindowFlags(window);
    ok = ok && (flags & SDL_WINDOW_FULLSCREEN) == 0;

    SDL_DisplayMode window_mode;
    std::memset(&window_mode, 0, sizeof(window_mode));
    ok = ok && SDL_GetWindowDisplayMode(window, &window_mode) == 0;
    ok = ok && SDL_SetWindowDisplayMode(window, &window_mode) == 0;

    SDL_HideWindow(window);
    flags = SDL_GetWindowFlags(window);
    ok = ok && (flags & SDL_WINDOW_HIDDEN) != 0 && (flags & SDL_WINDOW_SHOWN) == 0;
    SDL_ShowWindow(window);
    flags = SDL_GetWindowFlags(window);
    ok = ok && (flags & SDL_WINDOW_SHOWN) != 0 && (flags & SDL_WINDOW_HIDDEN) == 0;

    SDL_Event events[32];
    const int count = SDL_PeepEvents(events, 32, SDL_GETEVENT, SDL_WINDOWEVENT, SDL_WINDOWEVENT);
    emit("[ps3] window: events=%d\n", count);
    for (int i = 0; i < count; ++i)
    {
        emit("[ps3] window: event %s id=%u\n",
            window_event_name(events[i].window.event), (unsigned)events[i].window.windowID);
    }
    ok = ok && count > 0;

    SDL_DestroyWindow(window);
    emit("[ps3] window: video test %s\n", ok ? "ok" : "FAILED");
    return ok;
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] SDL2 event/input test\n");

    const int init = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
    emit("[ps3] SDL_Init(VIDEO|GAMECONTROLLER) = %d%s\n", init, init == 0 ? "" : " (failed)");

    const bool video_ok = init == 0 ? test_video() : false;

    SDL_GameController* controllers[7] = {};
    const int joysticks = SDL_NumJoysticks();
    emit("[ps3] SDL_NumJoysticks() = %d\n", joysticks);
    for (int i = 0; i < joysticks && i < 7; ++i)
    {
        const SDL_bool is_pad = SDL_IsGameController(i);
        emit("[ps3] index %d: gamecontroller=%d\n", i, is_pad ? 1 : 0);
        if (is_pad)
        {
            controllers[i] = SDL_GameControllerOpen(i);
            emit("[ps3] SDL_GameControllerOpen(%d) = %s\n", i, controllers[i] ? "ok" : "failed");
        }
    }

    const Uint32 start = SDL_GetTicks();
    int events_total = 0;
    int button_events = 0;
    int axis_events = 0;
    int device_events = 0;

    while (SDL_GetTicks() - start < 10000)
    {
        SDL_PumpEvents();

        SDL_Event events[64];
        int count = SDL_PeepEvents(events, 64, SDL_GETEVENT,
            SDL_CONTROLLERDEVICEADDED, SDL_CONTROLLERDEVICEREMOVED);
        for (int i = 0; i < count; ++i)
        {
            SDL_Event& event = events[i];
            ++events_total;
            ++device_events;
            if (event.type == SDL_CONTROLLERDEVICEADDED)
            {
                const int index = event.cdevice.which;
                emit("[ps3] device added index=%d\n", index);
                if (index >= 0 && index < 7 && controllers[index] == nullptr)
                {
                    controllers[index] = SDL_GameControllerOpen(index);
                    emit("[ps3] SDL_GameControllerOpen(%d) = %s\n", index,
                        controllers[index] ? "ok" : "failed");
                }
            }
            else if (event.type == SDL_CONTROLLERDEVICEREMOVED)
            {
                emit("[ps3] device removed instance=%d\n", (int)event.cdevice.which);
                for (int j = 0; j < 7; ++j)
                {
                    if (controllers[j] != nullptr &&
                        controllers[j] == SDL_GameControllerFromInstanceID(event.cdevice.which))
                    {
                        SDL_GameControllerClose(controllers[j]);
                        controllers[j] = nullptr;
                    }
                }
            }
        }

        count = SDL_PeepEvents(events, 64, SDL_GETEVENT,
            SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERSENSORUPDATE);
        for (int i = 0; i < count; ++i)
        {
            SDL_Event& event = events[i];
            ++events_total;
            if (event.type == SDL_CONTROLLERAXISMOTION)
            {
                ++axis_events;
                emit("[ps3] axis %s value=%d which=%d\n", axis_name(event.caxis.axis),
                    (int)event.caxis.value, (int)event.caxis.which);
            }
            else if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP)
            {
                ++button_events;
                emit("[ps3] button %s %s which=%d\n", button_name(event.cbutton.button),
                    event.type == SDL_CONTROLLERBUTTONDOWN ? "down" : "up",
                    (int)event.cbutton.which);
            }
        }

        usleep(20000);
    }

    int opened = 0;
    for (int i = 0; i < 7; ++i)
    {
        if (controllers[i] != nullptr)
        {
            ++opened;
            SDL_GameControllerClose(controllers[i]);
        }
    }

    emit("[ps3] events=%d (device=%d button=%d axis=%d), controllers=%d\n",
        events_total, device_events, button_events, axis_events, opened);
    emit("[ps3] sdl test finished\n");

    SDL_Quit();

    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return (init == 0 && video_ok) ? 0 : 1;
}
