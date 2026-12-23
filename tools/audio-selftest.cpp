/*
 * Host self-test for the PS3 audio PCM block contract (ps3/audio/ps3_pcm.cpp).
 *
 * No PS3 hardware or PSL1GHT headers are needed. Build and run:
 *   g++ -std=c++17 -O2 -Wall -Wextra -I ps3/audio \
 *       tools/audio-selftest.cpp ps3/audio/ps3_pcm.cpp \
 *       -o /tmp/audio-selftest
 *   /tmp/audio-selftest
 */

#include "../ps3/audio/ps3_mix.h"
#include "../ps3/audio/ps3_pcm.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace ps3audio;

namespace
{
int g_failures = 0;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

bool near(float a, float b, float tolerance = 1.0e-6f)
{
    return std::fabs(a - b) <= tolerance;
}

struct FillerState
{
    int calls = 0;
    bool succeed = true;
    float value = 0.0f;
};

bool test_filler(float* block, const PcmLayout& layout, void* user)
{
    FillerState* const state = static_cast<FillerState*>(user);
    ++state->calls;
    if (state->succeed)
    {
        const std::size_t count = static_cast<std::size_t>(layout.channels) * layout.block_frames;
        for (std::size_t i = 0; i < count; ++i)
            block[i] = state->value + static_cast<float>(i);
    }
    return state->succeed;
}

void test_layout()
{
    std::printf("layout\n");
    const PcmLayout stereo8 = {2, 8, kPcmBlockFrames};
    check(pcm_layout_valid(stereo8), "2ch/8-block/256-frame layout is valid");
    check(pcm_block_samples(stereo8) == 512, "a stereo block holds 512 interleaved floats");
    check(pcm_block_bytes(stereo8) == 2048, "a stereo block is 2,048 bytes");
    check(pcm_buffer_bytes(stereo8) == 16384, "an 8-block stereo port is 16,384 bytes");
    check(pcm_block_offset_samples(stereo8, 0) == 0, "block 0 starts at sample 0");
    check(pcm_block_offset_samples(stereo8, 7) == 7u * 512u, "block 7 offset is 7 * 512 samples");
    check(pcm_block_offset_samples(stereo8, 8) == 0, "an out-of-range block offset returns 0");

    const PcmLayout eight = {8, 16, kPcmBlockFrames};
    check(pcm_block_bytes(eight) == 8192, "an 8ch block is 8,192 bytes");
    check(pcm_buffer_bytes(eight) == 131072, "16 x 8ch blocks are 128 KiB");

    PcmLayout bad = stereo8;
    bad.channels = 0;
    check(!pcm_layout_valid(bad) && pcm_block_bytes(bad) == 0 && pcm_buffer_bytes(bad) == 0,
        "zero channels is invalid and yields zero sizes");
    bad = stereo8;
    bad.block_count = 0;
    check(!pcm_layout_valid(bad), "zero blocks is invalid");
    bad = stereo8;
    bad.block_frames = 128;
    check(!pcm_layout_valid(bad), "a non-256 block size is rejected");

    float storage[4] = {};
    check(pcm_block_ptr(nullptr, stereo8, 0) == nullptr, "a null buffer has no block pointer");
    check(pcm_block_ptr(storage, stereo8, 0) == storage, "block 0 is the buffer base");
    check(pcm_block_ptr(storage, stereo8, 8) == nullptr, "out-of-range block index returns null");
}

void test_fill_sine()
{
    std::printf("sine\n");
    std::vector<float> block(2 * kPcmBlockFrames, -1.0f);
    float phase = 0.0f;
    const float frequency = 440.0f;
    const float rate = 48000.0f;
    const float amplitude = 0.25f;
    fill_sine(block.data(), kPcmBlockFrames, 2, frequency, rate, amplitude, phase);

    const float step = 2.0f * 3.14159265f * frequency / rate;
    bool samples_ok = true;
    for (std::uint32_t frame = 0; frame < kPcmBlockFrames; ++frame)
    {
        const float expected = std::sin(step * frame) * amplitude;
        if (!near(block[frame * 2 + 0], expected, 1.0e-4f) ||
            !near(block[frame * 2 + 1], expected, 1.0e-4f))
            samples_ok = false;
    }
    check(samples_ok, "every frame is interleaved L/R with the same mono sine");
    check(near(block[0], 0.0f), "phase 0 starts at zero");
    check(near(phase, std::fmod(step * kPcmBlockFrames, 2.0f * 3.14159265f), 1.0e-4f),
        "the phase advances exactly one block worth of samples");

    std::vector<float> next(2 * kPcmBlockFrames, 0.0f);
    fill_sine(next.data(), kPcmBlockFrames, 2, frequency, rate, amplitude, phase);
    check(near(next[0], std::sin(step * kPcmBlockFrames) * amplitude, 1.0e-4f),
        "the next block continues the waveform without a phase jump");

    std::vector<float> quiet(2 * kPcmBlockFrames, 0.0f);
    phase = 0.0f;
    fill_sine(quiet.data(), kPcmBlockFrames, 2, frequency, rate, amplitude * 0.5f, phase);
    bool scaled_ok = true;
    for (std::size_t i = 0; i < quiet.size(); ++i)
        if (!near(quiet[i], block[i] * 0.5f))
            scaled_ok = false;
    check(scaled_ok, "halving the amplitude halves every sample");

    for (std::size_t i = 0; i < block.size(); ++i)
        block[i] = static_cast<float>(i % 5) - 2.0f;
    scale_block(block.data(), kPcmBlockFrames, 2, 0.25f);
    check(near(block[0], -0.5f) && near(block[1], -0.25f) && near(block[2], 0.0f) &&
            near(block[3], 0.25f) && near(block[4], 0.5f),
        "scale_block scales every interleaved sample in place");

    std::vector<float> silent(2 * kPcmBlockFrames, 7.0f);
    fill_silence(silent.data(), kPcmBlockFrames, 2);
    bool silent_ok = true;
    for (float value : silent)
        if (value != 0.0f)
            silent_ok = false;
    check(silent_ok, "fill_silence zeroes the whole block");
}

void test_ring()
{
    std::printf("ring\n");
    const PcmLayout layout = {2, 2, kPcmBlockFrames};
    std::vector<float> storage(pcm_block_samples(layout) * layout.block_count, -99.0f);
    PcmRing ring(storage.data(), layout);
    check(ring.valid(), "a valid ring is accepted");
    check(ring.block(0) == storage.data(), "ring block 0 is the buffer base");
    check(ring.block(1) == storage.data() + pcm_block_samples(layout), "ring block 1 advances one block");
    check(ring.block(2) == nullptr, "ring rejects an out-of-range block");

    // Writing before start fails without touching counters or storage.
    FillerState state;
    state.value = 1.0f;
    check(ring.write_next(test_filler, &state) == nullptr && state.calls == 0 &&
            ring.written_blocks() == 0 && ring.next_write_block() == 0 && near(storage[0], -99.0f),
        "a stopped ring refuses writes");

    check(ring.start() && ring.running(), "start() marks the ring running");
    float* const first = ring.write_next(test_filler, &state);
    check(first == storage.data() && state.calls == 1 && ring.written_blocks() == 1 &&
            ring.next_write_block() == 1 && near(storage[0], 1.0f) && near(storage[1], 2.0f),
        "the first write fills block 0 and advances to block 1");
    float* const second = ring.write_next(test_filler, &state);
    check(second == storage.data() + pcm_block_samples(layout) && ring.written_blocks() == 2 &&
            ring.next_write_block() == 0,
        "the second write fills block 1 and wraps to block 0");
    float* const third = ring.write_next(test_filler, &state);
    check(third == storage.data() && ring.written_blocks() == 3 && ring.next_write_block() == 1,
        "the third write wraps to block 0");

    // Underrun: a false/null filler writes silence but still advances the ring.
    state.value = 42.0f;
    state.succeed = false;
    float* const starved = ring.write_next(test_filler, &state);
    bool zeroed = true;
    for (std::size_t i = 0; i < pcm_block_samples(layout); ++i)
        if (starved == nullptr || starved[i] != 0.0f)
            zeroed = false;
    check(starved != nullptr && zeroed && ring.underrun_blocks() == 1 &&
            ring.written_blocks() == 4 && ring.next_write_block() == 0,
        "a failed filler writes silence and counts an underrun");
    state.succeed = true;
    float* const null_fill = ring.write_next(nullptr, nullptr);
    check(null_fill != nullptr && ring.underrun_blocks() == 2 && ring.written_blocks() == 5,
        "a null filler is also an underrun and writes silence");

    // stop() freezes writes; reset() clears counters but keeps the buffer.
    ring.stop();
    const std::uint32_t next_before = ring.next_write_block();
    const std::uint32_t written_before = ring.written_blocks();
    const float before = storage[0];
    check(!ring.running() && ring.write_next(test_filler, &state) == nullptr &&
            ring.next_write_block() == next_before && ring.written_blocks() == written_before &&
            storage[0] == before && state.calls == 4,
        "stop() refuses writes and leaves the ring untouched");
    ring.reset();
    check(!ring.running() && ring.next_write_block() == 0 && ring.written_blocks() == 0 &&
            ring.underrun_blocks() == 0 && storage[0] == before,
        "reset() clears counters/state without clearing the buffer");
    check(ring.start() && ring.write_next(test_filler, &state) == storage.data(),
        "a reset ring can start again at block 0");

    check(!PcmRing(nullptr, layout).valid(), "a null buffer ring is invalid");
    check(!PcmRing(storage.data(), {2, 1, 128}).valid(), "an invalid layout ring is invalid");
}
void test_mix()
{
    std::printf("mix\n");

    PcmVoice invalid;
    check(!invalid.configure({SampleFormat::float32, 3, 48000}),
        "a 3-channel voice is rejected");
    check(!invalid.configure({SampleFormat::float32, 2, 0}),
        "a zero source rate is rejected");
    check(!invalid.configure({SampleFormat::float32, 2, 48000}, 1.0f, 0.0f),
        "a non-positive pitch is rejected");
    const float dummy[] = {0.0f, 0.0f};
    check(!invalid.set_block(dummy, 1), "an unconfigured voice rejects a block");

    const float stereo[] = {0.25f, -0.5f, 0.75f, 0.5f, 1.0f, 0.0f};
    PcmVoice voice;
    check(voice.configure({SampleFormat::float32, 2, 48000}, 0.5f, 1.0f, 48000),
        "a float32 stereo 48 kHz voice configures");
    check(voice.needs_input(), "a new voice needs its first block");
    check(voice.set_block(stereo, 3), "the first stereo block is accepted");
    check(!voice.needs_input(), "a block with more than one frame has usable samples");
    check(!voice.set_block(stereo, 3), "a second block is refused while the first has data");

    float out[8] = {};
    check(voice.mix(out, 4) == 2 && near(out[0], 0.125f) && near(out[1], -0.25f) &&
            near(out[2], 0.375f) && near(out[3], 0.25f),
        "stereo channels stay separate and gain scales the mixed output");
    check(voice.needs_input(), "a 3-frame block stops before the last frame needs interpolation");

    const float stereo2[] = {1.5f, 0.25f, 2.0f, 0.5f};
    check(voice.set_block(stereo2, 2), "the next block is accepted after exhaustion");
    float out2[8] = {};
    check(voice.mix(out2, 4) == 2 && near(out2[0], 0.5f) && near(out2[1], 0.0f) &&
            near(out2[2], 0.75f) && near(out2[3], 0.125f),
        "the previous block's last sample bridges interpolation into the next block");

    // PCM16 little-endian mono at 24 kHz -> 48 kHz: 4 input frames produce
    // positions 0, 0.5, 1, 1.5, 2, 2.5 before position 3 needs the next frame.
    const std::vector<std::uint8_t> pcm = {
        0x00, 0x00, // 0
        0x00, 0x40, // +0.5
        0x00, 0xC0, // -0.5
        0xFF, 0x7F  // +32767/32768
    };
    PcmVoice mono;
    check(mono.configure({SampleFormat::pcm16_le, 1, 24000}, 1.0f, 1.0f, 48000),
        "a 16-bit little-endian mono 24 kHz voice configures");
    check(mono.set_block(pcm.data(), 4), "the PCM16 block is accepted");
    float mono_out[16] = {};
    const std::size_t mono_frames = mono.mix(mono_out, 8);
    check(mono_frames == 6, "24 kHz -> 48 kHz produces six frames from four input frames");
    check(near(mono_out[0], 0.0f) && near(mono_out[2], 0.25f) && near(mono_out[4], 0.5f) &&
            near(mono_out[6], 0.0f) && near(mono_out[8], -0.5f) &&
            near(mono_out[10], 0.25f, 2.0e-3f),
        "PCM16 linear interpolation follows the expected ramp");
    bool mono_ok = true;
    for (std::size_t i = 0; i < mono_frames; ++i)
        if (!near(mono_out[i * 2], mono_out[i * 2 + 1]))
            mono_ok = false;
    check(mono_ok, "mono PCM feeds both output channels identically");

    const float ramp[] = {0.0f, 0.0f, 1.0f, 1.0f};
    PcmVoice pitched;
    check(pitched.configure({SampleFormat::float32, 2, 48000}, 1.0f, 2.0f, 48000),
        "a 2x-pitch voice configures");
    check(pitched.set_block(ramp, 2), "the ramp block is accepted");
    float pitch_out[8] = {};
    check(pitched.mix(pitch_out, 4) == 2 && near(pitch_out[0], 0.0f) &&
            near(pitch_out[2], 0.5f),
        "pitch 2 halves the source step and interpolates halfway between frames");
    pitched.set_pitch(-1.0f);
    check(near(pitched.pitch(), 2.0f), "an invalid set_pitch is ignored");

    float accumulated[2] = {10.0f, -10.0f};
    PcmVoice adder;
    check(adder.configure({SampleFormat::float32, 2, 48000}, 1.0f, 1.0f, 48000),
        "a flat voice configures");
    const float flat[] = {0.5f, -0.5f, 0.5f, -0.5f};
    check(adder.set_block(flat, 2), "the flat block is accepted");
    check(adder.mix(accumulated, 1) == 1 && near(accumulated[0], 10.5f) &&
            near(accumulated[1], -10.5f),
        "mixing adds into existing output instead of overwriting it");
    check(adder.mix(nullptr, 1) == 0, "mixing into a null output produces nothing");
}
} // namespace

int main()
{
    test_layout();
    test_fill_sine();
    test_ring();
    test_mix();
    std::printf(g_failures == 0 ? "-- all checks passed --\n" : "-- %d FAILURES --\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
