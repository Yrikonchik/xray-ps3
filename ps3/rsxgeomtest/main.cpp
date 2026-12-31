/*
 * PS3 RSX geometry/shader slice test.
 *
 * Drives the RSX renderer module through CEngineAPI, then draws one textured,
 * tinted quad with ps3/render/rsx_pipeline.cpp: the original basic vertex and
 * fragment programs (ps3/render/shaders), RSX-local vertex/index buffers, a
 * synthetic 16x16 A8R8G8B8 quadrant texture uploaded from little-endian DDS
 * byte order, and a 120-frame Begin/Clear/End loop.
 *
 * After the loop the test waits for the RSX to go idle and reads five pixels
 * from the last presented display buffer: the four texture quadrants and one
 * clear-colour point outside the quad. The run passes only if the readback
 * matches the expected colours.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_rsx_geom_test.log.
 */
#include "stdafx.h"
#include "Include/xrAPI/xrAPI.h"
#include "Render.h"

#include "rsx_pipeline.h"
#include "rsx_renderer.h"

#include <SDL.h>
#include <sysutil/sysutil.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_rsx_geom_test.log",
    "/dev_usb000/ps3_rsx_geom_test.log",
    "/dev_usb001/ps3_rsx_geom_test.log",
    "ps3_rsx_geom_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/rsxgeomtest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/rsxgeomtest.ltx";
const char* const kFsGameLtx = R"($app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_levels$           = true|  false| $game_data$|          levels\
$level$                 = false| false| $game_levels$
$logs$                  = true|  false| $app_data_root$|      logs\
)";

constexpr u32 kFrameCount = 120;
constexpr u32 kClearColour = 0x00102030;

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

bool colour_close(u32 actual, u32 expected, int tolerance = 2)
{
    const int actual_r = (actual >> 16) & 0xff;
    const int actual_g = (actual >> 8) & 0xff;
    const int actual_b = actual & 0xff;
    const int expected_r = (expected >> 16) & 0xff;
    const int expected_g = (expected >> 8) & 0xff;
    const int expected_b = expected & 0xff;
    return std::abs(actual_r - expected_r) <= tolerance &&
        std::abs(actual_g - expected_g) <= tolerance &&
        std::abs(actual_b - expected_b) <= tolerance;
}

bool check_pixel(u32 x, u32 y, u32 expected, const char* label)
{
    u32 actual = 0;
    if (!ps3RsxReadPixel(x, y, actual))
    {
        emit("[ps3] pixel %s (%u,%u): read failed\n", label, x, y);
        return false;
    }
    const bool ok = colour_close(actual, expected);
    emit("[ps3] pixel %s (%u,%u): 0x%08x, expected 0x%08x -> %s\n", label, x, y, actual, expected,
        ok ? "ok" : "FAILED");
    return ok;
}

std::vector<std::uint8_t> make_quadrant_texture()
{
    // 16x16, four solid 8x8 quadrants: red, green / blue, yellow.
    std::vector<std::uint8_t> payload(16 * 16 * 4, 0);
    for (u32 y = 0; y < 16; ++y)
    {
        for (u32 x = 0; x < 16; ++x)
        {
            u32 argb = 0;
            if (y < 8)
                argb = x < 8 ? 0xffff0000u : 0xff00ff00u;
            else
                argb = x < 8 ? 0xff0000ffu : 0xffffff00u;
            std::uint8_t* const texel = &payload[(y * 16 + x) * 4];
            // Little-endian DDS A8R8G8B8 byte order: B, G, R, A.
            texel[0] = static_cast<std::uint8_t>(argb & 0xffu);
            texel[1] = static_cast<std::uint8_t>((argb >> 8) & 0xffu);
            texel[2] = static_cast<std::uint8_t>((argb >> 16) & 0xffu);
            texel[3] = static_cast<std::uint8_t>((argb >> 24) & 0xffu);
        }
    }
    return payload;
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] RSX geometry/shader test\n");

    const bool tree_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir) && write_text_file(kFsLtx, kFsGameLtx);
    emit("[ps3] test tree: %s\n", tree_ok ? "ok" : "FAILED");
    if (!tree_ok)
    {
        if (g_log) std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrRsxGeom test", kCmdLine, true, kFsLtx, false);
    sysUtilRegisterCallback(0, sysutil_callback, nullptr);
    const int init = SDL_Init(SDL_INIT_VIDEO);
    emit("[ps3] SDL_Init = %d\n", init);
    bool ok = init == 0;

    RendererModule* module = GetPs3RsxRendererModule();
    ok = ok && module != nullptr;
    if (module != nullptr)
    {
        const auto& modes = module->ObtainSupportedModes();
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
        module->SetupEnv(modes.empty() ? "" : modes[0].first);
        emit("[ps3] SetupEnv: Render=%p Factory=%p\n", (void*)GEnv.Render, (void*)GEnv.RenderFactory);
        ok = ok && GEnv.Render != nullptr && GEnv.RenderFactory != nullptr;

        if (GEnv.Render != nullptr)
        {
            Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
            GEnv.Render->ObtainRequiredWindowFlags(flags);
            SDL_Window* window = SDL_CreateWindow("ps3 rsx geom test", SDL_WINDOWPOS_CENTERED,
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
                ok = ok && stats.ready;
                GEnv.Render->OnDeviceCreate("shaders.xr");
                GEnv.Render->SetupStates();

                gcmContextData* context = ps3RsxGetContext();
                emit("[ps3] rsx context=%p\n", (void*)context);
                ok = ok && context != nullptr;

                ps3render::BasicPipeline pipeline;
                bool pipeline_ok = context != nullptr && pipeline.initialize(context);
                if (!pipeline_ok)
                    emit("[ps3] pipeline init failed: %s\n",
                        pipeline.last_error() != nullptr ? pipeline.last_error() : "no context");
                else
                    emit("[ps3] pipeline ready: position attr %u, texcoord attr %u, texture unit %u\n",
                        pipeline.position_attrib(), pipeline.texcoord_attrib(), pipeline.texture_unit());

                ps3render::BasicMesh mesh;
                ps3render::Texture2D texture;
                if (pipeline_ok)
                {
                    // NDC quad 320..960 x 180..540 at 1280x720. NDC +y maps to
                    // the top of the screen because the viewport y scale is
                    // negative (same convention as the PSL1GHT rsxtest sample).
                    const ps3render::BasicVertex vertices[4] =
                    {
                        { { -0.5f, 0.5f, 0.5f }, { 0.0f, 0.0f } },
                        { { 0.5f, 0.5f, 0.5f }, { 1.0f, 0.0f } },
                        { { -0.5f, -0.5f, 0.5f }, { 0.0f, 1.0f } },
                        { { 0.5f, -0.5f, 0.5f }, { 1.0f, 1.0f } },
                    };
                    // TL,TR,BR and TR,BR,BL: the diagonal runs TR-BL, so the
                    // four quadrant-centre samples are all interior to one of
                    // the two triangles.
                    const u16 indices[6] = { 0, 1, 2, 1, 3, 2 };
                    pipeline_ok = pipeline.upload_mesh(vertices, 4, indices, 6, mesh);
                    if (!pipeline_ok)
                        emit("[ps3] mesh upload failed: %s\n",
                            pipeline.last_error() != nullptr ? pipeline.last_error() : "unknown");
                    else
                        emit("[ps3] mesh: %u vertices at RSX 0x%x, %u indices at RSX 0x%x\n",
                            mesh.vertex_count, mesh.vertex_offset, mesh.index_count, mesh.index_offset);

                    std::vector<std::uint8_t> texels = make_quadrant_texture();
                    if (pipeline_ok)
                    {
                        const char* texture_error = nullptr;
                        pipeline_ok = ps3render::upload_a8r8g8b8_texture(context, texels.data(),
                            texels.size(), 16, 16, texture, &texture_error);
                        if (!pipeline_ok)
                            emit("[ps3] texture upload failed: %s\n",
                                texture_error != nullptr ? texture_error : "unknown");
                    }
                    if (pipeline_ok)
                        emit("[ps3] texture: 16x16 A8R8G8B8 pitch %u at RSX 0x%x\n", texture.pitch,
                            texture.offset);
                }

                ok = ok && pipeline_ok;
                if (stats.ready && pipeline_ok && mesh.index_count != 0 &&
                    texture.width != 0 && texture.height != 0)
                {
                    static const float kIdentity[16] =
                    {
                        1.0f, 0.0f, 0.0f, 0.0f,
                        0.0f, 1.0f, 0.0f, 0.0f,
                        0.0f, 0.0f, 1.0f, 0.0f,
                        0.0f, 0.0f, 0.0f, 1.0f,
                    };
                    const float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
                    const Uint32 start = SDL_GetTicks();
                    u32 frames = 0;
                    for (u32 frame = 0; frame < kFrameCount && g_running; ++frame)
                    {
                        sysUtilCheckCallback();
                        ps3RsxSetClearColor(kClearColour);
                        GEnv.Render->Begin();
                        GEnv.Render->Clear();
                        pipeline.begin_frame(stats.width, stats.height);
                        pipeline.set_mvp(kIdentity);
                        pipeline.set_tint(tint);
                        pipeline.set_alpha_test(0.0f);
                        pipeline.bind_texture(texture);
                        pipeline.draw(mesh);
                        GEnv.Render->End();
                        ++frames;
                    }
                    const Uint32 elapsed = SDL_GetTicks() - start;
                    emit("[ps3] draw loop: %u frames in %u ms (%.1f fps)\n", frames, elapsed,
                        elapsed > 0 ? 1000.0 * (double)frames / (double)elapsed : 0.0);
                    ok = ok && (frames == kFrameCount || !g_running);

                    const bool idle_ok = ps3RsxWaitIdle();
                    emit("[ps3] wait idle: %s\n", idle_ok ? "ok" : "failed");
                    ok = ok && idle_ok;
                    if (idle_ok)
                    {
                        bool pixels_ok = true;
                        // Pick points well inside each 8x8 texture quadrant and
                        // clearly off the shared triangle diagonal.
                        pixels_ok &= check_pixel(480, 270, 0xffff0000u, "top-left red");
                        pixels_ok &= check_pixel(880, 230, 0xff00ff00u, "top-right green");
                        pixels_ok &= check_pixel(400, 490, 0xff0000ffu, "bottom-left blue");
                        pixels_ok &= check_pixel(800, 450, 0xffffff00u, "bottom-right yellow");
                        pixels_ok &= check_pixel(100, 360, kClearColour, "outside clear");
                        ok = ok && pixels_ok;
                    }
                }

                GEnv.Render->OnDeviceDestroy(false);
                SDL_DestroyWindow(window);
            }
        }
    }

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

    emit("[ps3] rsx geom test finished: %s\n", ok ? "PASS" : "FAILED");
    if (g_log)
        std::fclose(g_log);
    return ok ? 0 : 1;
}
