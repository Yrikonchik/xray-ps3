/*
 * Host-testable PCM block layout and writer contract for the PS3 audio sink.
 *
 * This file deliberately has no PSL1GHT/xrCore dependencies: the same code is
 * compiled into the PS3 ps3audio library and into tools/audio-selftest.cpp.
 * It mirrors libaudio's fixed-size block model: interleaved 32-bit float PCM,
 * 256 frames per block, a caller-owned buffer of N blocks consumed in order
 * 0..N-1 with wraparound.
 *
 * PS3 reference: $PS3DEV/ppu/include/audio/audio.h (AUDIO_BLOCK_SAMPLES = 256;
 * block x address = audioDataStart + x * channels * 256 * sizeof(float)).
 */

#ifndef PS3_PCM_H
#define PS3_PCM_H

#include <cstddef>
#include <cstdint>

namespace ps3audio
{
constexpr std::uint32_t kPcmBlockFrames = 256;

struct PcmLayout
{
    std::uint32_t channels = 0;
    std::uint32_t block_count = 0;
    std::uint32_t block_frames = kPcmBlockFrames;
};

// A valid layout has at least one channel and one block, and must use the
// libaudio block size. (Hardware ports additionally restrict channels to 2 or
// 8 and blocks to 8/16/32; the sink validates those through libaudio.)
bool pcm_layout_valid(const PcmLayout& layout);

// Sizes in interleaved float samples and bytes. Return 0 for an invalid layout.
std::size_t pcm_block_samples(const PcmLayout& layout);
std::size_t pcm_block_bytes(const PcmLayout& layout);
std::size_t pcm_buffer_bytes(const PcmLayout& layout);
std::size_t pcm_block_offset_samples(const PcmLayout& layout, std::uint32_t index);

// Pointer to block `index`, or nullptr for an invalid layout / out-of-range
// index. The returned pointer is the caller's buffer offset, not a new copy.
float* pcm_block_ptr(float* data, const PcmLayout& layout, std::uint32_t index);

void fill_silence(float* block, std::uint32_t frames, std::uint32_t channels);
void scale_block(float* block, std::uint32_t frames, std::uint32_t channels, float gain);

// Fill `frames` interleaved frames with a mono sine copied to every channel.
// `phase` is in radians and is advanced across blocks to keep the waveform
// continuous.
void fill_sine(float* block, std::uint32_t frames, std::uint32_t channels, float frequency_hz,
    float sample_rate_hz, float amplitude, float& phase);

// Returns true when the block was filled; false means the source starved and
// the ring writes silence instead (counted as an underrun block).
using PcmBlockFiller = bool (*)(float* block, const PcmLayout& layout, void* user);

// Models the libaudio block ring/writer: the hardware consumes blocks in order
// and emits an event when one is free; write_next() writes the next block in
// that order and wraps. stop() makes further writes fail without touching the
// buffer or counters; reset() returns to block 0 with clean counters.
class PcmRing
{
public:
    PcmRing(float* data, PcmLayout layout);

    bool valid() const;
    const PcmLayout& layout() const { return m_layout; }
    float* data() const { return m_data; }

    float* block(std::uint32_t index) const;

    void reset();
    bool start();
    void stop();
    bool running() const { return m_running; }

    std::uint32_t next_write_block() const { return m_next_block; }
    std::uint32_t written_blocks() const { return m_written_blocks; }
    std::uint32_t underrun_blocks() const { return m_underrun_blocks; }

    // Writes one block and advances the ring. Returns nullptr when invalid or
    // stopped. A null/false filler writes silence and increments underruns.
    float* write_next(PcmBlockFiller filler, void* user);

private:
    float* m_data = nullptr;
    PcmLayout m_layout = {};
    std::uint32_t m_next_block = 0;
    std::uint32_t m_written_blocks = 0;
    std::uint32_t m_underrun_blocks = 0;
    bool m_running = false;
};
} // namespace ps3audio

#endif // PS3_PCM_H
