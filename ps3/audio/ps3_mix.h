/*
 * Host-testable PCM voice mixer for the PS3 audio backend.
 *
 * The hardware sink is fixed at 48 kHz stereo 32-bit float blocks while
 * xrSound sources can be mono/stereo, 16-bit/float and at other sample rates.
 * PcmVoice converts and resamples one streaming source into the sink format:
 *
 *   - PCM16 sources are interleaved and little-endian (libvorbisfile's
 *     ov_read(..., bigendianp=0, word=2, sgned=1) layout), decoded byte by byte
 *     so it behaves the same on the big-endian PPU and the host.
 *   - Float32 sources are interleaved native floats (ov_read_float on the
 *     running platform).
 *   - Resampling is linear interpolation; pitch > 1 plays faster. State carries
 *     across source blocks, including the last sample of the previous block.
 *
 * No PSL1GHT/xrCore dependencies here.
 */

#ifndef PS3_MIX_H
#define PS3_MIX_H

#include <cstddef>
#include <cstdint>

namespace ps3audio
{
enum class SampleFormat : std::uint8_t
{
    pcm16_le = 0,
    float32
};

struct VoiceFormat
{
    SampleFormat format = SampleFormat::float32;
    std::uint16_t channels = 2; // mono or stereo
    std::uint32_t sample_rate = 48000;

    bool valid() const { return (channels == 1 || channels == 2) && sample_rate > 0; }
};

constexpr std::uint32_t kSinkChannels = 2;
constexpr std::uint32_t kSinkSampleRate = 48000;

class PcmVoice
{
public:
    PcmVoice() = default;

    // Configure the stream; resets the resampler and drops any current block.
    // Returns false for an unsupported format/rate/pitch.
    bool configure(const VoiceFormat& format, float gain = 1.0f, float pitch = 1.0f,
        std::uint32_t output_rate = kSinkSampleRate);

    bool configured() const { return m_configured; }
    void set_gain(float gain) { m_gain = gain; }
    void set_pitch(float pitch);
    float pitch() const { return m_pitch; }
    float gain() const { return m_gain; }

    // Feed the next contiguous source block. The block stays caller-owned and
    // must remain valid until set_block() has returned: the old block's last
    // frame is read during set_block() to bridge interpolation into the new
    // block, so do not overwrite the old buffer before this call. Returns false
    // if the current block still has usable frames or the stream is not
    // configured.
    bool set_block(const void* data, std::size_t frames);

    // True when the current block is missing or cannot produce the next sample
    // (the caller should feed the next block or finish the voice).
    bool needs_input() const;

    // Mix up to `output_frames` stereo frames into `output` (which may already
    // contain other voices) and advance the source cursor. Returns the number
    // of output frames produced; fewer than requested means input is needed.
    std::size_t mix(float* output, std::size_t output_frames);

private:
    float read_sample(std::size_t frame, std::uint32_t channel) const;
    void read_frame(std::size_t frame, float& left, float& right) const;
    bool can_sample(double position) const;

    bool m_configured = false;
    VoiceFormat m_format = {};
    float m_gain = 1.0f;
    float m_pitch = 1.0f;
    std::uint32_t m_output_rate = kSinkSampleRate;

    const std::uint8_t* m_data = nullptr;
    std::size_t m_frames = 0;
    bool m_has_block = false;
    double m_position = 0.0; // source frame position in the current block

    bool m_has_previous = false;
    float m_previous_left = 0.0f;
    float m_previous_right = 0.0f;
};
} // namespace ps3audio

#endif // PS3_MIX_H
