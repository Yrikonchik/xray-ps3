/*
 * PS3 audio mixer bring-up test (milestone 6, audio phase 3b).
 *
 * Exercises the host-tested mixer contract (ps3_pcm + ps3_mix) on real
 * libaudio hardware: a 24 kHz mono PCM16 little-endian source stream is
 * resampled to the 48 kHz stereo sink by PcmVoice, written through PcmRing,
 * and played as a quiet 440 Hz tone for ~3.2 s. Logs every libaudio result,
 * source block count, event count, underruns and wall-clock timing.
 *
 * Memory: 16 KiB audio port buffer + 512-frame source block + 256-frame output
 * block, all in main memory; no RSX.
 */
#include <ppu-types.h>

#include <sys/process.h>

#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <time.h>

#include "ps3_audio.h"
#include "ps3_mix.h"
#include "ps3_pcm.h"

SYS_PROCESS_PARAM(1000, 0x40000)

namespace
{
constexpr u32 kChannels = AUDIO_PORT_2CH;
constexpr u32 kBlocks = AUDIO_BLOCK_8;
constexpr u32 kEventBlocks = 600; // ~3.2 s at 48 kHz, 256 frames per block
constexpr u32 kTimeoutUs = 20 * 1000;
constexpr u32 kMaxTimeouts = 500;
constexpr u32 kSourceFrames = 512; // 21.3 ms at 24 kHz
constexpr u32 kSourceRate = 24000;
constexpr float kFrequencyHz = 440.0f;
constexpr float kSourceAmplitude = 0.5f;
constexpr float kGain = 0.5f;
constexpr u32 kOutputRate = 48000;

const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_audio_mix_test.log",
    "/dev_usb000/ps3_audio_mix_test.log",
    "/dev_usb001/ps3_audio_mix_test.log",
    "ps3_audio_mix_test.log",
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
    emit("[ps3] audio mix: %s -> %d (0x%08x)\n", call, (int)rc, (unsigned)(u32)rc);
    return rc == 0;
}

void pack_pcm16_le(const float* source, u32 frames, std::uint8_t* destination)
{
    for (u32 i = 0; i < frames; ++i)
    {
        float value = source[i];
        if (value > 1.0f)
            value = 1.0f;
        if (value < -1.0f)
            value = -1.0f;
        const std::int32_t sample = static_cast<std::int32_t>(
            value * 32767.0f + (value >= 0.0f ? 0.5f : -0.5f));
        const std::uint16_t raw = static_cast<std::uint16_t>(sample & 0xFFFF);
        destination[i * 2 + 0] = static_cast<std::uint8_t>(raw & 0xFF);
        destination[i * 2 + 1] = static_cast<std::uint8_t>(raw >> 8);
    }
}

struct MixContext
{
    ps3audio::PcmVoice* voice = nullptr;
    float source_float[kSourceFrames] = {};
    // Two blocks: PcmVoice reads the last frame of the old block in set_block()
    // to carry interpolation into the new block, so the old buffer must not be
    // overwritten before set_block() returns.
    std::uint8_t source_pcm[2][kSourceFrames * 2] = {};
    u32 source_buffer = 0;
    float phase = 0.0f;
    u32 source_blocks_fed = 0;
};

bool mix_filler(float* block, const ps3audio::PcmLayout& layout, void* user)
{
    MixContext& context = *static_cast<MixContext*>(user);
    if (layout.channels != ps3audio::kSinkChannels || layout.block_frames != ps3audio::kPcmBlockFrames)
        return false;

    ps3audio::fill_silence(block, layout.block_frames, layout.channels);
    u32 produced = 0;
    while (produced < layout.block_frames)
    {
        if (context.voice->needs_input())
        {
            const u32 next_buffer = context.source_buffer ^ 1u;
            ps3audio::fill_sine(context.source_float, kSourceFrames, 1, kFrequencyHz, kSourceRate,
                kSourceAmplitude, context.phase);
            pack_pcm16_le(context.source_float, kSourceFrames, context.source_pcm[next_buffer]);
            if (!context.voice->set_block(context.source_pcm[next_buffer], kSourceFrames))
                return false;
            context.source_buffer = next_buffer;
            ++context.source_blocks_fed;
        }
        const std::size_t mixed = context.voice->mix(block + produced * ps3audio::kSinkChannels,
            layout.block_frames - produced);
        if (mixed == 0)
            return false;
        produced += static_cast<u32>(mixed);
    }
    return true;
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] audio mix test starting\n");
    emit("[ps3] audio mix: libaudio 2ch/8 blocks, 24 kHz mono PCM16 LE -> 48 kHz stereo, "
         "sine %.0f Hz, source amp %.2f, gain %.2f\n",
        (double)kFrequencyHz, (double)kSourceAmplitude, (double)kGain);

    ps3audio::Port port;
    bool ok = true;
    ok = check_rc("audioInit", ps3audio::init()) && ok;
    if (!ok)
    {
        emit("[ps3] audio mix test failed: audioInit\n");
        return 1;
    }
    ok = check_rc("audioPortOpen", ps3audio::open_port(port, kChannels, kBlocks, 1.0f)) && ok;
    if (ok)
        ok = check_rc("audioGetPortConfig", ps3audio::read_config(port)) && ok;
    if (!ok)
    {
        emit("[ps3] audio mix test failed: port setup\n");
        ps3audio::close_port(port);
        ps3audio::quit();
        return 1;
    }
    emit("[ps3] audio mix: port %u, channels %lu, blocks %lu, portSize %u\n", (unsigned)port.number,
        (unsigned long)port.config.channelCount, (unsigned long)port.config.numBlocks,
        (unsigned)port.config.portSize);

    ok = check_rc("audioCreateNotifyEventQueue", ps3audio::create_event_queue(port)) && ok;
    if (ok)
        ok = check_rc("audioSetNotifyEventQueue", ps3audio::attach_event_queue(port)) && ok;
    if (ok)
        ok = check_rc("sysEventQueueDrain", ps3audio::drain_events(port)) && ok;
    if (!ok)
    {
        emit("[ps3] audio mix test failed: event queue setup\n");
        ps3audio::detach_event_queue(port);
        ps3audio::close_port(port);
        ps3audio::destroy_event_queue(port);
        ps3audio::quit();
        return 1;
    }

    ps3audio::PcmLayout layout;
    layout.channels = static_cast<u32>(port.config.channelCount);
    layout.block_count = static_cast<u32>(port.config.numBlocks);
    layout.block_frames = ps3audio::kPcmBlockFrames;
    ps3audio::PcmRing ring(port.data, layout);
    ps3audio::PcmVoice voice;
    MixContext context;
    context.voice = &voice;

    if (!ring.valid() || !ring.start() ||
        !voice.configure({ps3audio::SampleFormat::pcm16_le, 1, kSourceRate}, kGain, 1.0f,
            kOutputRate))
    {
        emit("[ps3] audio mix test failed: ring/voice setup\n");
        ps3audio::detach_event_queue(port);
        ps3audio::close_port(port);
        ps3audio::destroy_event_queue(port);
        ps3audio::quit();
        return 1;
    }
    if (port.data == nullptr || layout.channels != 2 || layout.block_count != 8)
    {
        emit("[ps3] audio mix test failed: unexpected port layout\n");
        ps3audio::detach_event_queue(port);
        ps3audio::close_port(port);
        ps3audio::destroy_event_queue(port);
        ps3audio::quit();
        return 1;
    }

    for (u32 i = 0; i < layout.block_count; ++i)
    {
        if (ring.write_next(mix_filler, &context) == nullptr)
        {
            emit("[ps3] audio mix test failed: prefill block %u\n", (unsigned)i);
            ps3audio::detach_event_queue(port);
            ps3audio::close_port(port);
            ps3audio::destroy_event_queue(port);
            ps3audio::quit();
            return 1;
        }
    }
    emit("[ps3] audio mix: prefilled %u output blocks (%u source frames fed)\n",
        (unsigned)layout.block_count, (unsigned)context.source_blocks_fed);

    ok = check_rc("audioPortStart", ps3audio::start_port(port)) && ok;
    if (!ok)
    {
        emit("[ps3] audio mix test failed: audioPortStart\n");
        ps3audio::detach_event_queue(port);
        ps3audio::close_port(port);
        ps3audio::destroy_event_queue(port);
        ps3audio::quit();
        return 1;
    }

    const u64 start_ms = now_ms();
    u32 events = 0;
    u32 timeouts = 0;
    u32 write_failures = 0;
    while (events < kEventBlocks)
    {
        bool received = false;
        if (ps3audio::wait_event(port, kTimeoutUs, received) != 0 || !received)
        {
            ++timeouts;
            if (timeouts >= kMaxTimeouts)
            {
                emit("[ps3] audio mix: timeout limit reached after %u blocks (%u empty waits)\n",
                    (unsigned)events, (unsigned)timeouts);
                break;
            }
            continue;
        }

        if (ring.write_next(mix_filler, &context) == nullptr)
            ++write_failures;
        ++events;
        if (events == 1 || events % 100 == 0)
        {
            emit("[ps3] audio mix: event %u, wrote block %u, %llu ms\n", (unsigned)events,
                (unsigned)((ring.next_write_block() + layout.block_count - 1) % layout.block_count),
                (unsigned long long)(now_ms() - start_ms));
        }
    }

    const u64 elapsed_ms = now_ms() - start_ms;
    const double expected_ms = static_cast<double>(events) * layout.block_frames * 1000.0 /
        kOutputRate;
    emit("[ps3] audio mix: %u event blocks, %u empty waits, %u write failures, %u underruns, "
         "%u source blocks fed, %llu ms elapsed (expected %.0f ms)\n",
        (unsigned)events, (unsigned)timeouts, (unsigned)write_failures,
        (unsigned)ring.underrun_blocks(), (unsigned)context.source_blocks_fed,
        (unsigned long long)elapsed_ms, expected_ms);

    if (events != kEventBlocks || write_failures != 0 || ring.underrun_blocks() != 0)
    {
        emit("[ps3] audio mix test failed: event/underrun count\n");
        ok = false;
    }

    const bool stop_ok = check_rc("audioPortStop", ps3audio::stop_port(port));
    const bool detach_ok = check_rc("audioRemoveNotifyEventQueue", ps3audio::detach_event_queue(port));
    const bool close_ok = check_rc("audioPortClose", ps3audio::close_port(port));
    const bool destroy_ok = check_rc("sysEventQueueDestroy", ps3audio::destroy_event_queue(port));
    const bool quit_ok = check_rc("audioQuit", ps3audio::quit());
    ok = ok && stop_ok && detach_ok && close_ok && destroy_ok && quit_ok;

    emit("[ps3] audio mix test %s\n", ok ? "passed" : "failed");
    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return ok ? 0 : 1;
}
