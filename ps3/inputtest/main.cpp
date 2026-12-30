/*
 * PS3 xrEngine CInput smoke test.
 *
 * Initialises xrCore (with a tiny test filesystem tree so log/config paths
 * work), starts SDL video+gamecontroller support, constructs the real xrEngine
 * CInput object and pumps its OnFrame() for ~8 s while the user moves sticks /
 * presses buttons. Logs every IR_OnController* / keyboard / mouse callback
 * that reaches an IInputReceiver, proving the SDL pad backend drives xrEngine's
 * input path end to end.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_input_test.log.
 * Build target: ps3_input_test (added by ps3/ps3-platform.cmake).
 */
#include "stdafx.h"
#include "xr_input.h"
#include "IInputReceiver.h"

#include <SDL.h>

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_input_test.log",
    "/dev_usb000/ps3_input_test.log",
    "/dev_usb001/ps3_input_test.log",
    "ps3_input_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/inputtest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/inputtest.ltx";

const char* const kFsGameLtx = R"($app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_levels$           = true|  false| $game_data$|          levels\
$level$                 = false| false| $game_levels$
$logs$                  = true|  false| $app_data_root$|      logs\
)";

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

bool ensure_dir(const char* path)
{
    if (mkdir(path, 0777) == 0)
        return true;
    return errno == EEXIST;
}

bool write_text_file(const char* path, const char* text)
{
    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr)
        return false;
    const size_t length = std::strlen(text);
    const bool ok = std::fwrite(text, 1, length, file) == length;
    std::fclose(file);
    return ok;
}

class TestReceiver : public IInputReceiver
{
public:
    int activations = 0;
    int deactivations = 0;
    int controller_presses = 0;
    int controller_releases = 0;
    int controller_holds = 0;
    int controller_attitudes = 0;
    int keyboard_presses = 0;
    int keyboard_releases = 0;
    int mouse_events = 0;
    int mouse_wheels = 0;
    int text_events = 0;

    void IR_OnActivate() override
    {
        ++activations;
        emit("[ps3] receiver: activate\n");
    }
    void IR_OnDeactivate() override
    {
        ++deactivations;
        emit("[ps3] receiver: deactivate\n");
    }
    void IR_OnControllerPress(int dik, const ControllerAxisState& state) override
    {
        ++controller_presses;
        emit("[ps3] controller: press key=%d mag=%.3f\n", dik, (double)state.magnitude);
    }
    void IR_OnControllerRelease(int dik, const ControllerAxisState& state) override
    {
        ++controller_releases;
        emit("[ps3] controller: release key=%d mag=%.3f\n", dik, (double)state.magnitude);
    }
    void IR_OnControllerHold(int dik, const ControllerAxisState& state) override
    {
        ++controller_holds;
        if (controller_holds <= 8 || (controller_holds % 500) == 0)
            emit("[ps3] controller: hold key=%d mag=%.3f (#%d)\n", dik, (double)state.magnitude,
                controller_holds);
    }
    void IR_OnControllerAttitudeChange(Fvector change) override
    {
        ++controller_attitudes;
        if (controller_attitudes <= 4)
            emit("[ps3] controller: attitude %.3f %.3f %.3f\n", (double)change.x, (double)change.y,
                (double)change.z);
    }
    void IR_OnKeyboardPress(int dik) override
    {
        ++keyboard_presses;
        emit("[ps3] keyboard: press key=%d\n", dik);
    }
    void IR_OnKeyboardRelease(int dik) override
    {
        ++keyboard_releases;
        emit("[ps3] keyboard: release key=%d\n", dik);
    }
    void IR_OnMousePress(int btn) override
    {
        ++mouse_events;
        emit("[ps3] mouse: press %d\n", btn);
    }
    void IR_OnMouseRelease(int btn) override
    {
        ++mouse_events;
        emit("[ps3] mouse: release %d\n", btn);
    }
    void IR_OnMouseMove(int x, int y) override
    {
        ++mouse_events;
        if (mouse_events <= 8)
            emit("[ps3] mouse: move %d %d\n", x, y);
    }
    void IR_OnMouseWheel(float x, float y) override
    {
        ++mouse_wheels;
        if (mouse_wheels <= 8)
            emit("[ps3] mouse: wheel %.3f %.3f\n", (double)x, (double)y);
    }
    void IR_OnTextInput(pcstr text) override
    {
        ++text_events;
        emit("[ps3] text: '%s'\n", text ? text : "");
    }
};
} // namespace

int main()
{
    open_log();
    emit("[ps3] xrEngine CInput test\n");

    const bool dirs_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir);
    const bool ltx_ok = write_text_file(kFsLtx, kFsGameLtx);
    emit("[ps3] test tree: dirs %s, fsgame %s\n", dirs_ok ? "ok" : "FAILED",
        ltx_ok ? "ok" : "FAILED");
    if (!dirs_ok || !ltx_ok)
    {
        if (g_log != nullptr)
            std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrInput test", kCmdLine, true, kFsLtx, false);
    emit("[ps3] Core.Initialize returned\n");

    const int init = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
    emit("[ps3] SDL_Init(VIDEO|GAMECONTROLLER) = %d\n", init);
    if (init != 0)
    {
        Core._destroy();
        if (g_log != nullptr)
            std::fclose(g_log);
        return 1;
    }

    TestReceiver receiver;
    pInput = xr_new<CInput>(false);
    emit("[ps3] CInput constructed: joysticks=%d controller_available=%d\n",
        SDL_NumJoysticks(), pInput->IsControllerAvailable() ? 1 : 0);
    receiver.IR_Capture();
    SDL_StartTextInput();
    emit("[ps3] receiver captured: current=%s\n",
        pInput->IsCurrentInputTypeController() ? "controller" : "keyboard_mouse");

    const Uint32 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 8000)
    {
        pInput->OnFrame();
        usleep(20000);
    }

    const bool controller_ok = receiver.controller_presses > 0 && receiver.controller_releases > 0;
    const bool keyboard_ok = receiver.keyboard_presses > 0 && receiver.keyboard_releases > 0;
    const bool mouse_ok = receiver.mouse_events > 0 || receiver.mouse_wheels > 0;
    const bool text_ok = receiver.text_events > 0;
    const bool any_ok = controller_ok || keyboard_ok || mouse_ok || text_ok;
    emit("[ps3] input summary: activations=%d deactivations=%d controller press=%d release=%d hold=%d attitude=%d keyboard=%d/%d text=%d mouse=%d wheel=%d type=%s\n",
        receiver.activations, receiver.deactivations, receiver.controller_presses,
        receiver.controller_releases, receiver.controller_holds, receiver.controller_attitudes,
        receiver.keyboard_presses, receiver.keyboard_releases, receiver.text_events,
        receiver.mouse_events, receiver.mouse_wheels,
        pInput->IsCurrentInputTypeController() ? "controller" : "keyboard_mouse");
    emit("[ps3] input test finished: %s (controller=%d keyboard=%d text=%d mouse=%d)\n",
        any_ok ? "PASS" : "NO INPUT EVENTS", controller_ok ? 1 : 0, keyboard_ok ? 1 : 0,
        text_ok ? 1 : 0, mouse_ok ? 1 : 0);

    receiver.IR_Release();
    xr_delete(pInput);
    pInput = nullptr;

    Core._destroy();
    SDL_Quit();

    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return any_ok ? 0 : 1;
}
