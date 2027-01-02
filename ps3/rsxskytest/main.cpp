/*
 * PS3 shared RSX sky cubemap test.
 *
 * Uploads a synthetic 32x32 DXT1 six-face cubemap through
 * ps3/render/rsx_texture2d.cpp (DDS header parse + linear chain repack + RSX
 * face layout) and draws it through ps3/render/rsx_sky.cpp with the R1 sky
 * program. For each of the six world-axis directions it presents the
 * full-screen sky and checks the centre pixel against that face's colour,
 * proving the cubemap face order and cube sampling on hardware. It then
 * renders 120 frames aimed at +Z to measure the frame rate.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_rsx_sky_test.log.
 */
#include "stdafx.h"
#include "Include/xrAPI/xrAPI.h"
#include "Render.h"

#include "rsx_renderer.h"
#include "rsx_sky.h"
#include "rsx_texture2d.h"

#include <SDL.h>
#include <sysutil/sysutil.h>

#include <array>
#include <cerrno>
#include <cmath>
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
    "/dev_hdd0/tmp/ps3_rsx_sky_test.log",
    "/dev_usb000/ps3_rsx_sky_test.log",
    "/dev_usb001/ps3_rsx_sky_test.log",
    "ps3_rsx_sky_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/rsxskytest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/rsxskytest.ltx";
const char* const kFsGameLtx = R"($app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_levels$           = true|  false| $game_data$|          levels\
$level$                 = false| false| $game_levels$
$logs$                  = true|  false| $app_data_root$|      logs\
)";

constexpr u32 kFrameCount = 120;
constexpr u32 kClearColour = 0x00112233;
constexpr u32 kWidth = 32;
constexpr u32 kHeight = 32;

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

// 32x32 DXT1 cubemap, six solid-colour faces in DDS face order
// +X, -X, +Y, -Y, +Z, -Z. color1 = 0 and all indices 0 decode color0.
std::vector<std::uint8_t> make_cube_dds(const std::uint16_t face_colours[6])
{
    constexpr u32 blocks = kWidth / 4;
    constexpr u32 face_bytes = blocks * blocks * 8;
    std::vector<std::uint8_t> dds(128 + face_bytes * 6, 0);
    std::memcpy(dds.data(), "DDS ", 4);
    put_le32(&dds[4], 124);
    put_le32(&dds[8], 0x00081007u); // CAPS|HEIGHT|WIDTH|PIXELFORMAT|LINEARSIZE
    put_le32(&dds[12], kHeight);
    put_le32(&dds[16], kWidth);
    put_le32(&dds[20], face_bytes);
    put_le32(&dds[24], 0);
    put_le32(&dds[28], 1);
    put_le32(&dds[76], 32); // DDS_PIXELFORMAT size
    put_le32(&dds[80], 0x4u); // DDPF_FOURCC
    dds[84] = 'D';
    dds[85] = 'X';
    dds[86] = 'T';
    dds[87] = '1';
    put_le32(&dds[108], 0x1008u); // COMPLEX|TEXTURE
    put_le32(&dds[112], 0x0000fe00u); // DDSCAPS2_CUBEMAP | all six faces

    for (u32 face = 0; face < 6; ++face)
    {
        std::uint8_t* const base = &dds[128 + face * face_bytes];
        for (u32 block = 0; block < blocks * blocks; ++block)
        {
            put_le16(base + block * 8 + 0, face_colours[face]);
            put_le16(base + block * 8 + 2, 0);
        }
    }
    return dds;
}

bool colour_close(u32 actual, u32 expected, int tolerance = 10)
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
} // namespace

int main()
{
    open_log();
    emit("[ps3] RSX sky cubemap test\n");

    const bool tree_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir) && write_text_file(kFsLtx, kFsGameLtx);
    emit("[ps3] test tree: %s\n", tree_ok ? "ok" : "FAILED");
    if (!tree_ok)
    {
        if (g_log) std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrRsxSky test", kCmdLine, true, kFsLtx, false);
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
            SDL_Window* window = SDL_CreateWindow("ps3 rsx sky test", SDL_WINDOWPOS_CENTERED,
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
                ps3render::SkyPipeline pipeline;
                bool pipeline_ok = context != nullptr && pipeline.initialize(context);
                if (!pipeline_ok)
                    emit("[ps3] sky pipeline init failed: %s\n",
                        pipeline.last_error() != nullptr ? pipeline.last_error() : "no context");
                else
                    emit("[ps3] sky pipeline ready: position attr %u, sky unit %u, blend units %u,%u\n",
                        pipeline.position_attrib(), pipeline.sky_texture_unit(),
                        pipeline.blend_texture_unit0(), pipeline.blend_texture_unit1());

                ps3render::CloudPipeline cloud_pipeline;
                bool cloud_pipeline_ok = context != nullptr &&
                    cloud_pipeline.initialize(context);
                if (!cloud_pipeline_ok)
                    emit("[ps3] cloud pipeline init failed: %s\n",
                        cloud_pipeline.last_error() != nullptr ?
                            cloud_pipeline.last_error() : "no context");
                else
                    emit("[ps3] cloud pipeline ready: position attr %u, clouds unit %u, "
                         "blend units %u,%u\n",
                        cloud_pipeline.position_attrib(), cloud_pipeline.clouds_texture_unit(),
                        cloud_pipeline.blend_texture_unit0(),
                        cloud_pipeline.blend_texture_unit1());

                // +X red, -X green, +Y blue, -Y yellow, +Z magenta, -Z cyan.
                const std::uint16_t kFaceColours[6] =
                    { 0xf800u, 0x07e0u, 0x001fu, 0xffe0u, 0xf81fu, 0x07ffu };
                // Second cube swaps each primary pair, so every blended face
                // differs from both source faces (+X green, -X red, +Y yellow,
                // -Y blue, +Z cyan, -Z magenta).
                const std::uint16_t kSecondFaceColours[6] =
                    { 0x07e0u, 0xf800u, 0xffe0u, 0x001fu, 0x07ffu, 0xf81fu };
                ps3render::Texture2D cube;
                ps3render::Texture2D cube_b;
                const char* cube_error = nullptr;
                if (pipeline_ok)
                {
                    std::vector<std::uint8_t> dds = make_cube_dds(kFaceColours);
                    pipeline_ok = ps3render::upload_dds_texture(context, dds.data(), dds.size(),
                        cube, &cube_error);
                    if (pipeline_ok)
                    {
                        std::vector<std::uint8_t> dds_b = make_cube_dds(kSecondFaceColours);
                        pipeline_ok = ps3render::upload_dds_texture(context, dds_b.data(),
                            dds_b.size(), cube_b, &cube_error);
                    }
                }
                if (!pipeline_ok)
                    emit("[ps3] cubemap upload failed: %s\n",
                        cube_error != nullptr ? cube_error : "unknown");
                else
                    emit("[ps3] cubemap: %ux%u DXT1 mips=%u pitch=%u gcm_format=%u cubemap=%d "
                         "at RSX 0x%x\n",
                        cube.width, cube.height, cube.mip_count, cube.pitch, cube.gcm_format,
                        cube.cubemap ? 1 : 0, cube.offset);
                ok = ok && pipeline_ok && cube.cubemap && cube.width == kWidth &&
                    cube.height == kHeight && cube.pitch == 64 && cube.mip_count == 1 &&
                    cube_b.cubemap && cube_b.width == kWidth && cube_b.height == kHeight &&
                    cube_b.pitch == 64 && cube_b.mip_count == 1;

                auto make_solid_texture = [](u32 argb) {
                    std::vector<std::uint8_t> payload(kWidth * kHeight * 4);
                    for (u32 i = 0; i < kWidth * kHeight; ++i)
                    {
                        std::uint8_t* const texel = &payload[i * 4];
                        texel[0] = static_cast<std::uint8_t>(argb & 0xffu);
                        texel[1] = static_cast<std::uint8_t>((argb >> 8) & 0xffu);
                        texel[2] = static_cast<std::uint8_t>((argb >> 16) & 0xffu);
                        texel[3] = static_cast<std::uint8_t>((argb >> 24) & 0xffu);
                    }
                    return payload;
                };
                ps3render::Texture2D cloud_tex0;
                ps3render::Texture2D cloud_tex1;
                bool cloud_textures_ok = cloud_pipeline_ok;
                if (cloud_pipeline_ok)
                {
                    // Half-intensity solids: the cloud shader sums two samples
                    // (2 * 0.25 = 0.5), so endpoint colours stay unsaturated
                    // and the weight-0.5 result is the true linear midpoint.
                    const std::vector<std::uint8_t> red = make_solid_texture(0xff400000u);
                    const std::vector<std::uint8_t> green = make_solid_texture(0xff004000u);
                    const char* cloud_tex_error = nullptr;
                    cloud_textures_ok = ps3render::upload_a8r8g8b8_texture(context, red.data(),
                        red.size(), kWidth, kHeight, cloud_tex0, &cloud_tex_error) &&
                        ps3render::upload_a8r8g8b8_texture(context, green.data(), green.size(),
                            kWidth, kHeight, cloud_tex1, &cloud_tex_error);
                    if (!cloud_textures_ok)
                        emit("[ps3] cloud texture upload failed: %s\n",
                            cloud_tex_error != nullptr ? cloud_tex_error : "unknown");
                    else
                        emit("[ps3] cloud textures: %ux%u A8R8G8B8 x2\n",
                            cloud_tex0.width, cloud_tex0.height);
                }
                ok = ok && cloud_textures_ok;

                if (stats.ready && pipeline_ok && cube.width != 0 && cube.height != 0)
                {
                    // DDS face order +X,-X,+Y,-Y,+Z,-Z.
                    const float kDirections[6][3] =
                    {
                        { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
                        { 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f },
                        { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f },
                    };
                    const u32 kExpected[6] =
                    {
                        0xffff0000u, 0xff00ff00u, 0xff0000ffu,
                        0xffffff00u, 0xffff00ffu, 0xff00ffffu,
                    };
                    const char* const kFaceNames[6] =
                    {
                        "+X red", "-X green", "+Y blue", "-Y yellow", "+Z magenta", "-Z cyan",
                    };
                    const float right[3] = { 0.5f, 0.0f, 0.0f };
                    const float up[3] = { 0.0f, 0.5f, 0.0f };
                    const float colour[3] = { 0.5f, 0.5f, 0.5f };
                    for (int face = 0; face < 6 && g_running; ++face)
                    {
                        for (int frame = 0; frame < 2; ++frame)
                        {
                            sysUtilCheckCallback();
                            ps3RsxSetClearColor(kClearColour);
                            GEnv.Render->Begin();
                            GEnv.Render->Clear();
                            pipeline.begin_frame(stats.width, stats.height);
                            pipeline.draw(cube, kDirections[face], right, up, colour);
                            GEnv.Render->End();
                        }
                        const bool idle = ps3RsxWaitIdle();
                        u32 pixel = 0;
                        const bool read = ps3RsxReadPixel(stats.width / 2, stats.height / 2, pixel);
                        const bool match = read && colour_close(pixel, kExpected[face]);
                        emit("[ps3] sky face %s: 0x%08x, expected 0x%08x -> %s\n",
                            kFaceNames[face], pixel, kExpected[face],
                            idle && match ? "ok" : "FAILED");
                        ok = ok && idle && match;
                    }

                    // Two-cube blend: R1 sky2 lerp(cube0, cube1, weight).
                    for (int face = 0; face < 6 && g_running; ++face)
                    {
                        for (int frame = 0; frame < 2; ++frame)
                        {
                            sysUtilCheckCallback();
                            ps3RsxSetClearColor(kClearColour);
                            GEnv.Render->Begin();
                            GEnv.Render->Clear();
                            pipeline.begin_frame(stats.width, stats.height);
                            pipeline.draw_blended(cube, cube_b, kDirections[face], right, up, colour,
                                0.0f, 0.5f);
                            GEnv.Render->End();
                        }
                        const bool idle = ps3RsxWaitIdle();
                        u32 pixel = 0;
                        const bool read = ps3RsxReadPixel(stats.width / 2, stats.height / 2, pixel);
                        const u32 a = kExpected[face];
                        const u32 b = kExpected[(face ^ 1)];
                        const u32 expected = 0xff000000u |
                            (((((a >> 16) & 0xff) + ((b >> 16) & 0xff)) / 2) << 16) |
                            (((((a >> 8) & 0xff) + ((b >> 8) & 0xff)) / 2) << 8) |
                            ((((a & 0xff) + (b & 0xff)) / 2));
                        const bool match = read && colour_close(pixel, expected);
                        emit("[ps3] sky blend face %s: 0x%08x, expected 0x%08x -> %s\n",
                            kFaceNames[face], pixel, expected,
                            idle && match ? "ok" : "FAILED");
                        ok = ok && idle && match;
                    }
                    // Endpoint weights: 0 = cube0 -Z cyan, 1 = cube1 -Z magenta.
                    for (int endpoint = 0; endpoint < 2 && g_running; ++endpoint)
                    {
                        for (int frame = 0; frame < 2; ++frame)
                        {
                            sysUtilCheckCallback();
                            ps3RsxSetClearColor(kClearColour);
                            GEnv.Render->Begin();
                            GEnv.Render->Clear();
                            pipeline.begin_frame(stats.width, stats.height);
                            pipeline.draw_blended(cube, cube_b, kDirections[5], right, up, colour,
                                0.0f, endpoint == 0 ? 0.0f : 1.0f);
                            GEnv.Render->End();
                        }
                        const bool idle = ps3RsxWaitIdle();
                        u32 pixel = 0;
                        const bool read = ps3RsxReadPixel(stats.width / 2, stats.height / 2, pixel);
                        const u32 expected = endpoint == 0 ? kExpected[5] : kExpected[4];
                        const bool match = read && colour_close(pixel, expected);
                        emit("[ps3] sky blend weight %.0f -Z: 0x%08x, expected 0x%08x -> %s\n",
                            (double)endpoint, pixel, expected,
                            idle && match ? "ok" : "FAILED");
                        ok = ok && idle && match;
                    }

                    if (cloud_pipeline_ok && cloud_tex0.width != 0 && cloud_tex1.width != 0)
                    {
                        // Map the dome's top (world y = 0.4) to clip y = 0 so the
                        // centre pixel samples the high-alpha top instead of the
                        // alpha-zero horizon ring: clipY = 5*y - 2.
                        static const float kCloudProjection[16] =
                        {
                            1.0f, 0.0f, 0.0f, 0.0f,
                            0.0f, 5.0f, 0.0f, -2.0f,
                            0.0f, 0.0f, 1.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, 1.0f,
                        };
                        const float cloud_colour[4] = { 1.0f, 1.0f, 1.0f, 0.5f };
                        const float cloud_eye[3] = { 0.0f, 0.0f, 0.0f };
                        const float weights[3] = { 0.0f, 0.5f, 1.0f };
                        u32 cloud_pixels[3] = {};
                        for (int sample = 0; sample < 3 && g_running; ++sample)
                        {
                            for (int frame = 0; frame < 2; ++frame)
                            {
                                sysUtilCheckCallback();
                                ps3RsxSetClearColor(kClearColour);
                                GEnv.Render->Begin();
                                GEnv.Render->Clear();
                                pipeline.begin_frame(stats.width, stats.height);
                                cloud_pipeline.draw_blended(cloud_tex0, cloud_tex1, cloud_eye,
                                    kCloudProjection, cloud_colour, 0.0f, 0.0f, 1.0f,
                                    weights[sample]);
                                GEnv.Render->End();
                            }
                            const bool idle = ps3RsxWaitIdle();
                            const bool read = ps3RsxReadPixel(stats.width / 2, stats.height / 2,
                                cloud_pixels[sample]);
                            emit("[ps3] cloud blend weight %.1f: 0x%08x%s\n",
                                (double)weights[sample], cloud_pixels[sample],
                                idle && read ? "" : " (read failed)");
                            ok = ok && idle && read;
                        }
                        const u32 p0 = cloud_pixels[0];
                        const u32 p1 = cloud_pixels[2];
                        const u32 mid = cloud_pixels[1];
                        const u32 expected_mid = 0xff000000u |
                            (((((p0 >> 16) & 0xff) + ((p1 >> 16) & 0xff)) / 2) << 16) |
                            (((((p0 >> 8) & 0xff) + ((p1 >> 8) & 0xff)) / 2) << 8) |
                            ((((p0 & 0xff) + (p1 & 0xff)) / 2));
                        const bool distinct = p0 != p1;
                        const bool blend_ok = colour_close(mid, expected_mid, 12);
                        emit("[ps3] cloud blend 0.5: 0x%08x, endpoints 0x%08x/0x%08x, "
                             "expected 0x%08x -> %s\n",
                            mid, p0, p1, expected_mid,
                            distinct && blend_ok ? "ok" : "FAILED");
                        ok = ok && distinct && blend_ok;
                    }

                    const Uint32 start = SDL_GetTicks();
                    u32 frames = 0;
                    for (u32 frame = 0; frame < kFrameCount && g_running; ++frame)
                    {
                        sysUtilCheckCallback();
                        ps3RsxSetClearColor(kClearColour);
                        GEnv.Render->Begin();
                        GEnv.Render->Clear();
                        pipeline.begin_frame(stats.width, stats.height);
                        pipeline.draw(cube, kDirections[5], right, up, colour);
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
                        u32 pixel = 0;
                        const bool read = ps3RsxReadPixel(stats.width / 2, stats.height / 2, pixel);
                        const bool match = read && colour_close(pixel, kExpected[5]);
                        emit("[ps3] final pixel -Z cyan: 0x%08x, expected 0x%08x -> %s\n",
                            pixel, kExpected[5], match ? "ok" : "FAILED");
                        ok = ok && match;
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

    emit("[ps3] rsx sky test finished: %s\n", ok ? "PASS" : "FAILED");
    if (g_log)
        std::fclose(g_log);
    return ok ? 0 : 1;
}
