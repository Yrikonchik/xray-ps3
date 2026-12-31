/*
 * PS3 headless renderer-module smoke test.
 *
 * Exercises the RendererModule contract plus the no-op IRender/IRenderFactory
 * stub from ps3/render/headless_renderer.cpp: CEngineAPI renderer list
 * creation, SetupEnv, window flags, device Create/Reset/Begin/Clear/End and
 * the ImGui render factory path. No RSX rendering happens.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_renderer_test.log.
 */
#include "stdafx.h"
#include "Include/xrAPI/xrAPI.h"
#include "Render.h"

#include "headless_renderer.h"

#include <SDL.h>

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
    "/dev_hdd0/tmp/ps3_renderer_test.log",
    "/dev_usb000/ps3_renderer_test.log",
    "/dev_usb001/ps3_renderer_test.log",
    "ps3_renderer_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/renderertest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/renderertest.ltx";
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
} // namespace

int main()
{
    open_log();
    emit("[ps3] headless renderer module test\n");

    const bool tree_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir) && write_text_file(kFsLtx, kFsGameLtx);
    emit("[ps3] test tree: %s\n", tree_ok ? "ok" : "FAILED");
    if (!tree_ok)
    {
        if (g_log) std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrRenderer test", kCmdLine, true, kFsLtx, false);
    const int init = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
    emit("[ps3] SDL_Init = %d\n", init);
    bool ok = init == 0;

    RendererModule* module = GetPs3HeadlessRendererModule();
    ok = ok && module != nullptr;
    if (module != nullptr)
    {
        const auto& modes = module->ObtainSupportedModes();
        emit("[ps3] renderer modes=%lu\n", (unsigned long)modes.size());
        for (const auto& mode : modes)
            emit("[ps3] mode '%s' index=%d\n", mode.first ? mode.first : "", mode.second);
        ok = ok && !modes.empty();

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
            emit("[ps3] generation=%d backend=%d sun_static=%d dx_level=%lu shader_path='%s'\n",
                (int)GEnv.Render->GetGeneration(), (int)GEnv.Render->GetBackendAPI(),
                GEnv.Render->is_sun_static() ? 1 : 0, (unsigned long)GEnv.Render->get_dx_level(),
                GEnv.Render->getShaderPath());
            const bool backend_ok = GEnv.Render->GetBackendAPI() == IRender::BackendAPI::PS3;
            emit("[ps3] backend is PS3: %s\n", backend_ok ? "ok" : "FAILED");
            ok = ok && backend_ok;

            Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
            GEnv.Render->ObtainRequiredWindowFlags(flags);
            SDL_Window* window = SDL_CreateWindow("ps3 headless test", SDL_WINDOWPOS_CENTERED,
                SDL_WINDOWPOS_CENTERED, 640, 480, flags);
            emit("[ps3] SDL_CreateWindow=%s flags=0x%x\n", window ? "ok" : "failed", flags);
            ok = ok && window != nullptr;
            if (window != nullptr)
            {
                u32 width = 640;
                u32 height = 480;
                float half_w = 0.0f;
                float half_h = 0.0f;
                GEnv.Render->Create(window, width, height, half_w, half_h);
                emit("[ps3] Render::Create -> %ux%u half=%.1f,%.1f\n", width, height, (double)half_w,
                    (double)half_h);
                GEnv.Render->OnDeviceCreate("shaders.xr");
                GEnv.Render->SetupStates();
                GEnv.Render->Begin();
                GEnv.Render->Clear();
                GEnv.Render->End();
                Fmatrix view, proj;
                view.identity();
                proj.identity();
                GEnv.Render->SetCacheXform(view, proj);
                GEnv.Render->OnCameraUpdated();
                GEnv.Render->ResourcesDeferredUpload();
                GEnv.Render->ResourcesDumpMemoryUsage();
                emit("[ps3] device frame calls ok\n");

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
                GEnv.Render->OnDeviceDestroy(false);
                GEnv.Render->Destroy();
                SDL_DestroyWindow(window);
            }
        }
        module->ClearEnv();
        emit("[ps3] ClearEnv: Render=%p Factory=%p\n", (void*)GEnv.Render, (void*)GEnv.RenderFactory);
        ok = ok && GEnv.Render == nullptr && GEnv.RenderFactory == nullptr;
    }

    SDL_Quit();
    Core._destroy();
    emit("[ps3] renderer test finished: %s\n", ok ? "PASS" : "FAILED");
    if (g_log)
        std::fclose(g_log);
    return ok ? 0 : 1;
}
