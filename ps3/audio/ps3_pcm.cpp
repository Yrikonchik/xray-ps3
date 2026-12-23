#include "ps3_pcm.h"

#include <cmath>

namespace ps3audio
{
bool pcm_layout_valid(const PcmLayout& layout)
{
    return layout.channels > 0 && layout.block_count > 0 && layout.block_frames == kPcmBlockFrames;
}

std::size_t pcm_block_samples(const PcmLayout& layout)
{
    if (!pcm_layout_valid(layout))
        return 0;
    return static_cast<std::size_t>(layout.channels) * layout.block_frames;
}

std::size_t pcm_block_bytes(const PcmLayout& layout)
{
    return pcm_block_samples(layout) * sizeof(float);
}

std::size_t pcm_buffer_bytes(const PcmLayout& layout)
{
    if (!pcm_layout_valid(layout))
        return 0;
    return pcm_block_bytes(layout) * layout.block_count;
}

std::size_t pcm_block_offset_samples(const PcmLayout& layout, std::uint32_t index)
{
    if (!pcm_layout_valid(layout) || index >= layout.block_count)
        return 0;
    return static_cast<std::size_t>(index) * pcm_block_samples(layout);
}

float* pcm_block_ptr(float* data, const PcmLayout& layout, std::uint32_t index)
{
    if (data == nullptr || !pcm_layout_valid(layout) || index >= layout.block_count)
        return nullptr;
    return data + pcm_block_offset_samples(layout, index);
}

void fill_silence(float* block, std::uint32_t frames, std::uint32_t channels)
{
    if (block == nullptr || channels == 0)
        return;
    const std::size_t count = static_cast<std::size_t>(frames) * channels;
    for (std::size_t i = 0; i < count; ++i)
        block[i] = 0.0f;
}

void scale_block(float* block, std::uint32_t frames, std::uint32_t channels, float gain)
{
    if (block == nullptr || channels == 0)
        return;
    const std::size_t count = static_cast<std::size_t>(frames) * channels;
    for (std::size_t i = 0; i < count; ++i)
        block[i] *= gain;
}

void fill_sine(float* block, std::uint32_t frames, std::uint32_t channels, float frequency_hz,
    float sample_rate_hz, float amplitude, float& phase)
{
    if (block == nullptr || channels == 0 || sample_rate_hz <= 0.0f)
        return;
    constexpr float kTwoPi = 2.0f * 3.14159265f;
    const float step = kTwoPi * frequency_hz / sample_rate_hz;
    for (std::uint32_t frame = 0; frame < frames; ++frame)
    {
        const float value = std::sin(phase) * amplitude;
        for (std::uint32_t channel = 0; channel < channels; ++channel)
            block[static_cast<std::size_t>(frame) * channels + channel] = value;
        phase += step;
        if (phase >= kTwoPi)
            phase -= kTwoPi;
    }
}

PcmRing::PcmRing(float* data, PcmLayout layout)
    : m_data(data), m_layout(layout)
{
    if (!pcm_layout_valid(m_layout))
        m_data = nullptr;
}

bool PcmRing::valid() const
{
    return m_data != nullptr && pcm_layout_valid(m_layout);
}

float* PcmRing::block(std::uint32_t index) const
{
    if (!valid())
        return nullptr;
    return pcm_block_ptr(m_data, m_layout, index);
}

void PcmRing::reset()
{
    m_next_block = 0;
    m_written_blocks = 0;
    m_underrun_blocks = 0;
    m_running = false;
}

bool PcmRing::start()
{
    if (!valid())
        return false;
    m_running = true;
    return true;
}

void PcmRing::stop()
{
    m_running = false;
}

float* PcmRing::write_next(PcmBlockFiller filler, void* user)
{
    if (!valid() || !m_running)
        return nullptr;
    float* const destination = block(m_next_block);
    if (destination == nullptr)
        return nullptr;
    const bool filled = filler != nullptr && filler(destination, m_layout, user);
    if (!filled)
    {
        fill_silence(destination, m_layout.block_frames, m_layout.channels);
        ++m_underrun_blocks;
    }
    m_next_block = (m_next_block + 1) % m_layout.block_count;
    ++m_written_blocks;
    return destination;
}
} // namespace ps3audio
