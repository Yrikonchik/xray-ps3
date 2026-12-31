/*
 * PS3 shared DDS texture upload test.
 *
 * Draws the basic textured quad for 120 frames through the RSX renderer
 * module and ps3/render/rsx_pipeline.cpp, but samples a synthetic 32x32 DXT1
 * texture with two mip levels uploaded through ps3/render/rsx_texture2d.cpp
 * (ps3tex header parse + byte-order swap + linear mip-chain repack + RSX
 * memory). It also uploads a chain truncated after level 0 to check the
 * level-0 fallback, then reads five pixels from the presented buffer to prove
 * DXT1 decoding and quadrant orientation on hardware.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_rsx_dds_test.log.
 */
#include "stdafx.h"
#include "Include/xrAPI/xrAPI.h"
#include "Render.h"

#include "rsx_pipeline.h"
#include "rsx_renderer.h"
#include "rsx_texture2d.h"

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
    "/dev_hdd0/tmp/ps3_rsx_dds_test.log",
    "/dev_usb000/ps3_rsx_dds_test.log",
    "/dev_usb001/ps3_rsx_dds_test.log",
    "ps3_rsx_dds_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/rsxddstest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/rsxddstest.ltx";
const char* const kFsGameLtx = R"($app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_levels$           = true|  false| $game_data$|          levels\
$level$                 = false| false| $game_levels$
$logs$                  = true|  false| $app_data_root$|      logs\
)";

constexpr u32 kFrameCount = 120;
constexpr u32 kClearColour = 0x00112233;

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

void put_le16(std::uint8_t* at, std::uint16_t value)
{
    at[0] = static_cast<std::uint8_t>(value & 0xff);
    at[1] = static_cast<std::uint8_t>(value >> 8);
}

void put_le32(std::uint8_t* at, std::uint32_t value)
{
    at[0] = static_cast<std::uint8_t>(value & 0xff);
    at[1] = static_cast<std::uint8_t>((value >> 8) & 0xff);
    at[2] = static_cast<std::uint8_t>((value >> 16) & 0xff);
    at[3] = static_cast<std::uint8_t>((value >> 24) & 0xff);
}

// 32x32 DXT1, two mip levels. Level 0 is four solid 16x16 quadrants (RGB565
// red, green, blue, yellow); level 1 is 16x16 solid yellow. The block colour
// is written with color1=0 and all indices 0, so DXT1 4-colour mode decodes the
// exact endpoint everywhere in the block.
std::vector<std::uint8_t> make_dxt1_dds(bool include_mip1)
{
    constexpr u32 width = 32;
    constexpr u32 height = 32;
    constexpr u32 blocks = 8; // blocks across/down at level 0
    constexpr u32 level0_bytes = blocks * blocks * 8;
    constexpr u32 level1_bytes = 4 * 4 * 8;
    const u32 payload_bytes = include_mip1 ? level0_bytes + level1_bytes : level0_bytes;

    std::vector<std::uint8_t> dds(128 + payload_bytes, 0);
    std::memcpy(dds.data(), "DDS ", 4);
    put_le32(&dds[4], 124);
    put_le32(&dds[8], 0x000a1007u); // CAPS|HEIGHT|WIDTH|PIXELFORMAT|MIPMAPCOUNT|LINEARSIZE
    put_le32(&dds[12], height);
    put_le32(&dds[16], width);
    put_le32(&dds[20], level0_bytes);
    put_le32(&dds[24], 0);
    put_le32(&dds[28], 2); // mip count: level 0 + level 1
    // dwReserved1[11] at 32..75 stays zero.
    put_le32(&dds[76], 32); // DDS_PIXELFORMAT size
    put_le32(&dds[80], 0x4u); // DDPF_FOURCC
    dds[84] = 'D';
    dds[85] = 'X';
    dds[86] = 'T';
    dds[87] = '1';
    put_le32(&dds[108], 0x401008u); // COMPLEX|TEXTURE|MIPMAP

    const std::uint16_t kBlocks[4] = { 0xf800u, 0x07e0u, 0x001fu, 0xffe0u };
    std::uint8_t* const level0 = &dds[128];
    for (u32 by = 0; by < blocks; ++by)
    {
        for (u32 bx = 0; bx < blocks; ++bx)
        {
            const u32 quadrant = (by >= blocks / 2 ? 2u : 0u) + (bx >= blocks / 2 ? 1u : 0u);
            std::uint8_t* const block = level0 + (by * blocks + bx) * 8;
            put_le16(block + 0, kBlocks[quadrant]);
            put_le16(block + 2, 0);
            // Indices 0..3 (block + 4..7) stay zero: every texel is color0.
        }
    }
    if (include_mip1)
    {
        std::uint8_t* const level1 = level0 + level0_bytes;
        for (u32 block = 0; block < 16; ++block)
        {
            put_le16(level1 + block * 8 + 0, 0xffe0u);
            put_le16(level1 + block * 8 + 2, 0);
        }
    }
    return dds;
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] RSX DDS texture upload test\n");

    const bool tree_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir) && write_text_file(kFsLtx, kFsGameLtx);
    emit("[ps3] test tree: %s\n", tree_ok ? "ok" : "FAILED");
    if (!tree_ok)
    {
        if (g_log) std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrRsxDDS test", kCmdLine, true, kFsLtx, false);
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
            if (mode.first != nullptr && std::strcmp(mode.first, "renderer_ps3_rsx") == 0 &&
                mode.second == 0)
                mode_ok = true;
        }
        ok = ok && mode_ok;

        CEngineAPI api;
        std::array<RendererModule*, 2> list = { module, nullptr };
        api.CreateRendererList(list);
        module->SetupEnv(modes.empty() ? "" : modes[0].first);

        if (GEnv.Render != nullptr)
        {
            Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
            GEnv.Render->ObtainRequiredWindowFlags(flags);
            SDL_Window* window = SDL_CreateWindow("ps3 rsx dds test", SDL_WINDOWPOS_CENTERED,
                SDL_WINDOWPOS_CENTERED, 1280, 720, flags);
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
                ps3render::Texture2D truncated_texture;
                if (pipeline_ok)
                {
                    const ps3render::BasicVertex vertices[4] =
                    {
                        { { -0.5f, 0.5f, 0.5f }, { 0.0f, 0.0f } },
                        { { 0.5f, 0.5f, 0.5f }, { 1.0f, 0.0f } },
                        { { -0.5f, -0.5f, 0.5f }, { 0.0f, 1.0f } },
                        { { 0.5f, -0.5f, 0.5f }, { 1.0f, 1.0f } },
                    };
                    const u16 indices[6] = { 0, 1, 2, 1, 3, 2 };
                    pipeline_ok = pipeline.upload_mesh(vertices, 4, indices, 6, mesh);
                }

                const char* texture_error = nullptr;
                std::vector<std::uint8_t> dds = make_dxt1_dds(true);
                if (pipeline_ok)
                    pipeline_ok = ps3render::upload_dds_texture(context, dds.data(), dds.size(),
                        texture, &texture_error);
                if (!pipeline_ok)
                    emit("[ps3] DDS texture upload failed: %s\n",
                        texture_error != nullptr ? texture_error : "unknown");
                else
                    emit("[ps3] DDS texture: 32x32 DXT1 mips=%u max_lod=%u pitch=%u gcm_format=%u "
                         "at RSX 0x%x\n",
                        texture.mip_count, texture.max_lod, texture.pitch, texture.gcm_format,
                        texture.offset);

                if (pipeline_ok)
                {
                    std::vector<std::uint8_t> truncated = make_dxt1_dds(false);
                    const char* truncated_error = nullptr;
                    const bool truncated_ok = ps3render::upload_dds_texture(context, truncated.data(),
                        truncated.size(), truncated_texture, &truncated_error);
                    emit("[ps3] DDS truncated chain: mips=%u pitch=%u %s\n",
                        truncated_texture.mip_count, truncated_texture.pitch,
                        truncated_ok ? "ok" : (truncated_error != nullptr ? truncated_error : "FAILED"));
                    pipeline_ok = pipeline_ok && truncated_ok && truncated_texture.mip_count == 1 &&
                        truncated_texture.pitch == 64;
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

    emit("[ps3] rsx dds test finished: %s\n", ok ? "PASS" : "FAILED");
    if (g_log)
        std::fclose(g_log);
    return ok ? 0 : 1;
}
