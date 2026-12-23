/*
 * PS3 audio output bring-up test (milestone 6, audio split phase 1).
 *
 * Plays a low-amplitude 440 Hz sine for ~3.2 s through PSL1GHT libaudio and logs
 * every library call result plus the event/block count. It does not touch RSX
 * or xrCore.
 *
 * Memory: 2 channels * 256 frames * 8 blocks * 4 bytes = 16 KiB of audio port
 * buffer, plus the notify event queue (main memory, no RSX).
 *
 * Output goes to stdout and /dev_hdd0/tmp/ps3_audio_test.log (with USB/current
 * directory fallbacks). The call sequence follows
 * $PS3DEV/build/PSL1GHT/samples/audio/audiosync/source/main.c.
 */
#include <ppu-types.h>

#include <sys/process.h>

#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <time.h>

#include "ps3_audio.h"

SYS_PROCESS_PARAM(1000, 0x40000)

namespace
{
constexpr u32 kChannels = AUDIO_PORT_2CH;
constexpr u32 kBlocks = AUDIO_BLOCK_8;
constexpr u32 kEventBlocks = 600; // ~3.2 s at 48 kHz, 256 frames per block
constexpr u32 kTimeoutUs = 20 * 1000;
constexpr u32 kMaxTimeouts = 500; // 10 s of consecutive empty event waits
constexpr float kFrequencyHz = 440.0f;
constexpr float kAmplitude = 0.25f;

const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_audio_test.log",
    "/dev_usb000/ps3_audio_test.log",
    "/dev_usb001/ps3_audio_test.log",
    "ps3_audio_test.log",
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

u64 now_ms()
{
    timespec ts = {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<u64>(ts.tv_sec) * 1000ull + static_cast<u64>(ts.tv_nsec) / 1000000ull;
}

bool check_rc(const char* call, s32 rc)
{
    emit("[ps3] audio: %s -> %d (0x%08x)\n", call, (int)rc, (unsigned)(u32)rc);
    return rc == 0;
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] audio test starting\n");
    emit("[ps3] audio: libaudio sink, %u ch, %u blocks, %u frames/block, %u Hz, sine %.0f Hz amp %.2f\n",
        (unsigned)kChannels, (unsigned)kBlocks, (unsigned)ps3audio::kBlockFrames,
        (unsigned)ps3audio::kDefaultSampleRate, (double)kFrequencyHz, (double)kAmplitude);

    ps3audio::Port port;
    bool ok = true;

    ok = check_rc("audioInit", ps3audio::init()) && ok;
    if (!ok)
    {
        emit("[ps3] audio test failed: audioInit\n");
        return 1;
    }

    ok = check_rc("audioPortOpen", ps3audio::open_port(port, kChannels, kBlocks, 1.0f)) && ok;
    if (!ok)
    {
        emit("[ps3] audio test failed: audioPortOpen\n");
        ps3audio::quit();
        return 1;
    }
    emit("[ps3] audio: port %u\n", (unsigned)port.number);

    ok = check_rc("audioGetPortConfig", ps3audio::read_config(port)) && ok;
    if (!ok)
    {
        emit("[ps3] audio test failed: audioGetPortConfig\n");
        ps3audio::close_port(port);
        ps3audio::quit();
        return 1;
    }
    emit("[ps3] audio: config status %u, channels %lu, blocks %lu, portSize %u, dataStart 0x%08x, "
         "readIndex 0x%08x\n",
        (unsigned)port.config.status, (unsigned long)port.config.channelCount,
        (unsigned long)port.config.numBlocks, (unsigned)port.config.portSize,
        (unsigned)port.config.audioDataStart, (unsigned)port.config.readIndex);
    if (port.config.channelCount != kChannels || port.config.numBlocks != kBlocks || port.data == nullptr)
    {
        emit("[ps3] audio test failed: unexpected port config\n");
        ps3audio::close_port(port);
        ps3audio::quit();
        return 1;
    }

    ok = check_rc("audioCreateNotifyEventQueue", ps3audio::create_event_queue(port)) && ok;
    if (ok)
    {
        emit("[ps3] audio: queue %lu, key %lu\n", (unsigned long)port.queue,
            (unsigned long)port.queue_key);
        ok = check_rc("audioSetNotifyEventQueue", ps3audio::attach_event_queue(port)) && ok;
        ok = check_rc("sysEventQueueDrain", ps3audio::drain_events(port)) && ok;
    }
    if (!ok)
    {
        emit("[ps3] audio test failed: notify event queue\n");
        ps3audio::detach_event_queue(port);
        ps3audio::close_port(port);
        ps3audio::destroy_event_queue(port);
        ps3audio::quit();
        return 1;
    }

    const u32 channels = static_cast<u32>(port.config.channelCount);
    const u32 blocks = static_cast<u32>(port.config.numBlocks);
    float phase = 0.0f;
    for (u32 i = 0; i < blocks; ++i)
    {
        float* const block = ps3audio::block_ptr(port, i);
        if (block == nullptr)
        {
            emit("[ps3] audio test failed: null block %u\n", (unsigned)i);
            ps3audio::detach_event_queue(port);
            ps3audio::close_port(port);
            ps3audio::destroy_event_queue(port);
            ps3audio::quit();
            return 1;
        }
        ps3audio::fill_sine(block, ps3audio::kBlockFrames, channels, kFrequencyHz,
            ps3audio::kDefaultSampleRate, kAmplitude, phase);
    }
    port.next_block = 0;
    emit("[ps3] audio: prefilled %u blocks (%lu bytes total, %lu bytes/block)\n", (unsigned)blocks,
        (unsigned long)(blocks * channels * ps3audio::kBlockFrames * sizeof(float)),
        (unsigned long)(channels * ps3audio::kBlockFrames * sizeof(float)));

    ok = check_rc("audioPortStart", ps3audio::start_port(port)) && ok;
    if (!ok)
    {
        emit("[ps3] audio test failed: audioPortStart\n");
        ps3audio::detach_event_queue(port);
        ps3audio::close_port(port);
        ps3audio::destroy_event_queue(port);
        ps3audio::quit();
        return 1;
    }

    const u64 start_ms = now_ms();
    u32 events = 0;
    u32 timeouts = 0;
    while (events < kEventBlocks)
    {
        bool received = false;
        const s32 wait_rc = ps3audio::wait_event(port, kTimeoutUs, received);
        if (wait_rc != 0 || !received)
        {
            ++timeouts;
            if (timeouts >= kMaxTimeouts)
            {
                emit("[ps3] audio: timeout limit reached after %u event blocks (%u empty waits)\n",
                    (unsigned)events, (unsigned)timeouts);
                break;
            }
            continue;
        }

        float* const block = ps3audio::block_ptr(port, port.next_block);
        if (block == nullptr)
        {
            emit("[ps3] audio test failed: null write block %u\n", (unsigned)port.next_block);
            ok = false;
            break;
        }
        ps3audio::fill_sine(block, ps3audio::kBlockFrames, channels, kFrequencyHz,
            ps3audio::kDefaultSampleRate, kAmplitude, phase);
        port.next_block = (port.next_block + 1) % blocks;
        ++events;
        if (events == 1 || events % 100 == 0)
        {
            emit("[ps3] audio: event %u, wrote block %u, %llu ms\n", (unsigned)events,
                (unsigned)((port.next_block + blocks - 1) % blocks),
                (unsigned long long)(now_ms() - start_ms));
        }
    }

    const u64 elapsed_ms = now_ms() - start_ms;
    const double expected_ms = static_cast<double>(events) * ps3audio::kBlockFrames * 1000.0 /
        ps3audio::kDefaultSampleRate;
    emit("[ps3] audio: %u event blocks, %u empty waits, %llu ms elapsed (expected %.0f ms)\n",
        (unsigned)events, (unsigned)timeouts, (unsigned long long)elapsed_ms, expected_ms);

    if (events != kEventBlocks)
    {
        emit("[ps3] audio test failed: got %u of %u event blocks\n", (unsigned)events,
            (unsigned)kEventBlocks);
        ok = false;
    }

    const bool stop_ok = check_rc("audioPortStop", ps3audio::stop_port(port));
    const bool detach_ok = check_rc("audioRemoveNotifyEventQueue", ps3audio::detach_event_queue(port));
    const bool close_ok = check_rc("audioPortClose", ps3audio::close_port(port));
    const bool destroy_ok = check_rc("sysEventQueueDestroy", ps3audio::destroy_event_queue(port));
    const bool quit_ok = check_rc("audioQuit", ps3audio::quit());
    ok = ok && stop_ok && detach_ok && close_ok && destroy_ok && quit_ok;

    emit("[ps3] audio test %s\n", ok ? "passed" : "failed");
    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return ok ? 0 : 1;
}
