/*
 * PS3 xrSound playback test (milestone 6, audio phase 5).
 *
 * Brings up the real xrSound library with the PS3 libaudio backend, writes a
 * synthetic 1.5 s 440 Hz mono 44.1 kHz Ogg Vorbis tone (embedded, not game
 * data) into the test tree, loads it through xrCore's locator and plays it
 * once as a 2D sound while pumping update/render at ~60 Hz. This exercises
 * xrCore + FS + Ogg/Vorbis decode + xrSound emitter/target + PcmMixer +
 * libaudio end to end.
 *
 * Test tree:
 *   /dev_hdd0/tmp/xrtest/soundtest.ltx
 *   /dev_hdd0/tmp/xrtest/gamedata/sounds/test/tone.ogg
 * Output: stdout + /dev_hdd0/tmp/ps3_sound_test.log.
 */
#include "Common/Platform.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include "xrCore.h"
#include "FS.h"
#include "Include/xrAPI/xrAPI.h"
#include "xrSound/Sound.h"
#include "ps3_memory_info.h"

#include "test_tone_ogg.h"

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_sound_test.log",
    "/dev_usb000/ps3_sound_test.log",
    "/dev_usb001/ps3_sound_test.log",
    "ps3_sound_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kSoundsDir = "/dev_hdd0/tmp/xrtest/gamedata/sounds";
const char* const kToneDir = "/dev_hdd0/tmp/xrtest/gamedata/sounds/test";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/soundtest.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/soundtest.ltx";
const char* const kTonePath = "/dev_hdd0/tmp/xrtest/gamedata/sounds/test/tone.ogg";
const char* const kToneName = "test\\tone";

const char* const kFsGameLtx = R"($app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_levels$           = true|  false| $game_data$|          levels\
$level$                 = false| false| $game_levels$
$game_sounds$           = true|  true|  $game_data$|          sounds\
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

bool write_binary_file(const char* path, const unsigned char* data, size_t size)
{
    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr)
        return false;
    const bool ok = std::fwrite(data, 1, size, file) == size;
    std::fclose(file);
    return ok;
}

void report_memory(const char* when)
{
    size_t total = 0;
    size_t available = 0;
    if (ps3GetUserMemorySize(&total, &available) != 0)
    {
        emit("[ps3] user memory (%s): query failed\n", when);
        return;
    }
    const unsigned long mib = 1024ul * 1024ul;
    emit("[ps3] user memory (%s): total %lu MiB, available %lu MiB, used %lu MiB\n",
        when, (unsigned long)(total / mib), (unsigned long)(available / mib),
        (unsigned long)((total - available) / mib));
}

u64 now_ms()
{
    return SDL_GetTicks();
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] sound test starting\n");

    const bool dirs_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) && ensure_dir(kSoundsDir) &&
        ensure_dir(kToneDir) && ensure_dir(kAppDataDir) && ensure_dir(kLogsDir);
    const bool ltx_ok = write_text_file(kFsLtx, kFsGameLtx);
    const bool tone_ok = write_binary_file(kTonePath, kTestToneOgg, kTestToneOggSize);
    emit("[ps3] test tree: dirs %s, fsgame %s, tone %s (%lu bytes)\n",
        dirs_ok ? "ok" : "FAILED", ltx_ok ? "ok" : "FAILED", tone_ok ? "ok" : "FAILED",
        (unsigned long)kTestToneOggSize);
    if (!dirs_ok || !ltx_ok || !tone_ok)
    {
        emit("[ps3] sound test ABORTED before xrCore\n");
        if (g_log != nullptr)
            std::fclose(g_log);
        return 1;
    }

    report_memory("before init");
    emit("[ps3] Core.Initialize(%s)\n", kCmdLine);
    Core.Initialize("xrSound test", kCmdLine, true, kFsLtx, false);
    emit("[ps3] Core.Initialize returned\n");
    report_memory("after init");

    emit("[ps3] sound: CreateDevicesList\n");
    CSoundManager sound;
    sound.CreateDevicesList();
    emit("[ps3] sound: Create\n");
    sound.Create();
    emit("[ps3] sound: enabled %d\n", sound.IsSoundEnabled() ? 1 : 0);
    if (!sound.IsSoundEnabled() || GEnv.Sound == nullptr)
    {
        emit("[ps3] sound test FAILED: sound manager not enabled\n");
        sound.Destroy();
        Core._destroy();
        if (g_log != nullptr)
            std::fclose(g_log);
        return 1;
    }

    ISoundScene* scene = GEnv.Sound->create_scene();
    DefaultSoundScene = scene;
    emit("[ps3] sound: scene %p\n", (void*)scene);

    ref_sound tone;
    const bool created = tone.create(kToneName, st_Effect, 0);
    emit("[ps3] sound: create '%s' -> %d, length %.3f s, handle %p\n", kToneName, created ? 1 : 0,
        (double)tone.get_length_sec(), (void*)tone._handle());
    if (!created)
    {
        emit("[ps3] sound test FAILED: create source\n");
        DefaultSoundScene = nullptr;
        GEnv.Sound->destroy_scene(scene);
        sound.Destroy();
        Core._destroy();
        if (g_log != nullptr)
            std::fclose(g_log);
        return 1;
    }

    DefaultSoundScene->play(tone, nullptr, sm_2D);
    emit("[ps3] sound: play (sm_2D) -> feedback %p\n", (void*)tone._feedback());
    const bool started = tone._feedback() != nullptr;

    const u64 start = now_ms();
    u64 previous_tick = start;
    u32 frames = 0;
    u32 max_gap_ms = 0;
    u32 gaps_over_30 = 0;
    u32 gaps_over_40 = 0;
    bool emitter_finished = false;
    Fvector listener_pos;
    Fvector listener_dir;
    Fvector listener_up;
    Fvector listener_right;
    listener_pos.set(0.0f, 0.0f, 0.0f);
    listener_dir.set(0.0f, 0.0f, 1.0f);
    listener_up.set(0.0f, 1.0f, 0.0f);
    listener_right.set(1.0f, 0.0f, 0.0f);
    while (started && now_ms() - start < 3000)
    {
        const u64 tick = now_ms();
        if (frames != 0)
        {
            const u32 gap = (u32)(tick - previous_tick);
            if (gap > max_gap_ms)
                max_gap_ms = gap;
            if (gap > 30)
                ++gaps_over_30;
            if (gap > 40)
                ++gaps_over_40;
        }
        previous_tick = tick;
        GEnv.Sound->update(listener_pos, listener_dir, listener_up, listener_right);
        GEnv.Sound->render();
        ++frames;
        if (frames > 2 && tone._feedback() == nullptr)
        {
            emitter_finished = true;
            break;
        }
        usleep(16 * 1000);
    }
    const u32 elapsed = (u32)(now_ms() - start);
    emit("[ps3] sound: pumped %u frames in %u ms; max gap %u ms, >30 ms %u, >40 ms %u; emitter %s%s\n",
        (unsigned)frames, (unsigned)elapsed, (unsigned)max_gap_ms, (unsigned)gaps_over_30,
        (unsigned)gaps_over_40, tone._feedback() ? "still-active" : "finished",
        emitter_finished ? "" : " (timeout/not started)");

    DefaultSoundScene->stop_emitters();
    tone.destroy();
    DefaultSoundScene = nullptr;
    GEnv.Sound->destroy_scene(scene);
    report_memory("before sound destroy");
    sound.Destroy();
    emit("[ps3] Core._destroy()\n");
    Core._destroy();

    const bool ok = started && emitter_finished;
    emit("[ps3] sound test %s\n", ok ? "passed" : "failed");
    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return ok ? 0 : 1;
}
