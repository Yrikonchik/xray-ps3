/*
 * PS3 RSX renderer-module frame loop smoke test.
 *
 * Exercises the real RSX renderer module (ps3/render/rsx_renderer.cpp)
 * through the RendererModule / IRender contract: CEngineAPI renderer list,
 * SetupEnv, BackendAPI::PS3, window creation, a real PSL1GHT video mode + RSX
 * context with two display buffers and depth buffer, 120 Begin/Clear/End
 * frames with VSync flips (cycling clear colours), a Reset in the middle, and
 * clean RSX teardown.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_rsx_renderer_test.log.
 */
#include "stdafx.h"
#include "Include/xrAPI/xrAPI.h"
#include "Render.h"

#include "rsx_renderer.h"

#include <SDL.h>
#include <sysutil/sysutil.h>

#include <array>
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
    "/dev_hdd0/tmp/ps3_rsx_renderer_test.log",
    "/dev_usb000/ps3_rsx_renderer_test.log",
    "/dev_usb001/ps3_rsx_renderer_test.log",
    "ps3_rsx_renderer_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/rsxrendertest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/rsxrendertest.ltx";
const char* const kFsGameLtx = R"($app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_levels$           = true|  false| $game_data$|          levels\
$level$                 = false| false| $game_levels$
$logs$                  = true|  false| $app_data_root$|      logs\
)";

constexpr u32 kFrameCount = 120;
constexpr u32 kFramesPerColour = kFrameCount / 4;
const u32 kColours[] = { 0x00ff0000, 0x0000ff00, 0x000000ff, 0x00ffffff };

std::FILE* g_log = nullptr;
bool g_running = true;

void sysutil_callback(u64 status, u64 /*param*/, void* /*userdata*/)
{
    if (status == SYSUTIL_EXIT_GAME)
        g_running = false;
}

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
} // namespace

int main()
{
    open_log();
    emit("[ps3] RSX renderer module test\n");

    const bool tree_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir) && write_text_file(kFsLtx, kFsGameLtx);
    emit("[ps3] test tree: %s\n", tree_ok ? "ok" : "FAILED");
    if (!tree_ok)
    {
        if (g_log) std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrRsxRenderer test", kCmdLine, true, kFsLtx, false);
    sysUtilRegisterCallback(0, sysutil_callback, nullptr);
    const int init = SDL_Init(SDL_INIT_VIDEO);
    emit("[ps3] SDL_Init = %d\n", init);
    bool ok = init == 0;

    RendererModule* module = GetPs3RsxRendererModule();
    ok = ok && module != nullptr;
    if (module != nullptr)
    {
        const auto& modes = module->ObtainSupportedModes();
        emit("[ps3] renderer modes=%lu\n", (unsigned long)modes.size());
        bool mode_ok = false;
        for (const auto& mode : modes)
        {
            emit("[ps3] mode '%s' index=%d\n", mode.first ? mode.first : "", mode.second);
            if (mode.first != nullptr && std::strcmp(mode.first, "renderer_ps3_rsx") == 0 &&
                mode.second == 0)
                mode_ok = true;
        }
        ok = ok && mode_ok;

        CEngineAPI api;
        std::array<RendererModule*, 2> list = { module, nullptr };
        api.CreateRendererList(list);
        emit("[ps3] CEngineAPI renderer list created\n");

        const bool req = module->CheckGameRequirements();
        emit("[ps3] CheckGameRequirements=%d\n", req ? 1 : 0);
        ok = ok && req;
        module->SetupEnv(modes.empty() ? "" : modes[0].first);
        emit("[ps3] SetupEnv: Render=%p Factory=%p\n", (void*)GEnv.Render, (void*)GEnv.RenderFactory);
        ok = ok && GEnv.Render != nullptr && GEnv.RenderFactory != nullptr;

        if (GEnv.Render != nullptr)
        {
            const bool backend_ok = GEnv.Render->GetBackendAPI() == IRender::BackendAPI::PS3;
            emit("[ps3] backend=%d (ps3=%d) generation=%d shader_path='%s'\n",
                (int)GEnv.Render->GetBackendAPI(), (int)IRender::BackendAPI::PS3,
                (int)GEnv.Render->GetGeneration(), GEnv.Render->getShaderPath());
            ok = ok && backend_ok;

            Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
            GEnv.Render->ObtainRequiredWindowFlags(flags);
            SDL_Window* window = SDL_CreateWindow("ps3 rsx test", SDL_WINDOWPOS_CENTERED,
                SDL_WINDOWPOS_CENTERED, 1280, 720, flags);
            emit("[ps3] SDL_CreateWindow=%s flags=0x%x\n", window ? "ok" : "failed", flags);
            ok = ok && window != nullptr;
            if (window != nullptr)
            {
                u32 width = 1280;
                u32 height = 720;
                float half_w = 0.0f;
                float half_h = 0.0f;
                GEnv.Render->Create(window, width, height, half_w, half_h);

                Ps3RsxStats stats = {};
                ps3RsxGetStats(stats);
                emit("[ps3] Render::Create -> %ux%u half=%.1f,%.1f ready=%d\n", width, height,
                    (double)half_w, (double)half_h, stats.ready ? 1 : 0);
                emit("[ps3] rsx: pitch=%u depth_pitch=%u colour=%u B depth=%u B host=%u KiB cmd=%u KiB\n",
                    stats.pitch, stats.depth_pitch, stats.color_bytes, stats.depth_bytes,
                    stats.host_buffer_bytes / 1024, stats.command_buffer_bytes / 1024);
                emit("[ps3] rsx: fb offsets 0x%x/0x%x depth offset 0x%x clear=0x%06x\n",
                    stats.color_offset[0], stats.color_offset[1], stats.depth_offset,
                    stats.clear_color);

                const bool create_ok = stats.ready && width == stats.width && height == stats.height &&
                    stats.width > 0 && stats.height > 0 && stats.pitch == stats.width * 4 &&
                    stats.color_bytes > 0 && stats.depth_bytes > 0 &&
                    (unsigned)half_w * 2u == width && (unsigned)half_h * 2u == height;
                ok = ok && create_ok;
                emit("[ps3] create contract: %s\n", create_ok ? "ok" : "FAILED");

                GEnv.Render->OnDeviceCreate("shaders.xr");
                GEnv.Render->SetupStates();

                IImGuiRender* imgui = GEnv.RenderFactory->CreateImGuiRender();
                emit("[ps3] CreateImGuiRender=%s\n", imgui ? "ok" : "failed");
                ok = ok && imgui != nullptr;
                if (imgui != nullptr)
                {
                    imgui->OnDeviceCreate(nullptr);
                    imgui->Frame();
                    imgui->Render(nullptr);
                    imgui->OnDeviceResetBegin();
                    imgui->OnDeviceResetEnd();
                    imgui->OnDeviceDestroy();
                    GEnv.RenderFactory->DestroyImGuiRender(imgui);
                }

                if (stats.ready)
                {
                    const Uint32 start = SDL_GetTicks();
                    for (u32 frame = 0; frame < kFrameCount && g_running; ++frame)
                    {
                        sysUtilCheckCallback();
                        ps3RsxSetClearColor(kColours[frame / kFramesPerColour]);
                        GEnv.Render->Begin();
                        GEnv.Render->Clear();
                        GEnv.Render->End();
                        if (frame == kFrameCount / 2)
                        {
                            const Uint32 mid = SDL_GetTicks();
                            emit("[ps3] frame %u: %.1f ms elapsed, colour=0x%06x\n", frame,
                                (double)(mid - start), kColours[frame / kFramesPerColour]);
                            GEnv.Render->Reset(window, width, height, half_w, half_h);
                            emit("[ps3] Reset -> %ux%u half=%.1f,%.1f\n", width, height,
                                (double)half_w, (double)half_h);
                            ok = ok && width == stats.width && height == stats.height;
                        }
                    }
                    const Uint32 elapsed = SDL_GetTicks() - start;
                    ps3RsxGetStats(stats);
                    const double fps = elapsed > 0 ? 1000.0 * (double)stats.frames / (double)elapsed : 0.0;
                    emit("[ps3] rsx loop: %u frames in %u ms (%.1f fps), ready=%d\n",
                        stats.frames, elapsed, fps, stats.ready ? 1 : 0);
                    ok = ok && (stats.frames == kFrameCount || !g_running) && stats.ready;
                }

                GEnv.Render->OnDeviceDestroy(false);
                SDL_DestroyWindow(window);
            }
        }
    }

    // Match ps3_demo/rstest teardown order: finish the xrCore/SDL side first,
    // then run rsxFinish as the last RSX step before closing the log and
    // returning to the XMB.
    SDL_Quit();
    Core._destroy();
    if (GEnv.Render != nullptr)
    {
        GEnv.Render->Destroy();
        Ps3RsxStats final_stats = {};
        ps3RsxGetStats(final_stats);
        emit("[ps3] Render::Destroy -> ready=%d\n", final_stats.ready ? 1 : 0);
        ok = ok && !final_stats.ready;
    }
    if (module != nullptr)
    {
        module->ClearEnv();
        emit("[ps3] ClearEnv: Render=%p Factory=%p\n", (void*)GEnv.Render, (void*)GEnv.RenderFactory);
        ok = ok && GEnv.Render == nullptr && GEnv.RenderFactory == nullptr;
    }

    emit("[ps3] rsx renderer test finished: %s\n", ok ? "PASS" : "FAILED");
    if (g_log)
        std::fclose(g_log);
    return ok ? 0 : 1;
}
