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
} // namespace

int main()
{
    open_log();
    emit("[ps3] SDL2 event/input test\n");

    const int init = SDL_Init(SDL_INIT_GAMECONTROLLER);
    emit("[ps3] SDL_Init(GAMECONTROLLER) = %d%s\n", init, init == 0 ? "" : " (failed)");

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
    return init == 0 ? 0 : 1;
}
