#include "ps3_mix.h"

#include <cmath>
#include <cstring>

namespace ps3audio
{
bool PcmVoice::configure(const VoiceFormat& format, float gain, float pitch, std::uint32_t output_rate)
{
    m_configured = false;
    m_format = format;
    m_gain = gain;
    m_pitch = pitch;
    m_output_rate = output_rate;
    m_data = nullptr;
    m_frames = 0;
    m_has_block = false;
    m_position = 0.0;
    m_has_previous = false;
    m_previous_left = 0.0f;
    m_previous_right = 0.0f;

    if (!format.valid() || output_rate == 0 || !(pitch > 0.0f) || !std::isfinite(pitch))
        return false;

    m_configured = true;
    return true;
}

void PcmVoice::set_pitch(float pitch)
{
    if (pitch > 0.0f && std::isfinite(pitch))
        m_pitch = pitch;
}

bool PcmVoice::needs_input() const
{
    return !m_has_block || !can_sample(m_position);
}

bool PcmVoice::set_block(const void* data, std::size_t frames)
{
    if (!m_configured || data == nullptr || frames == 0)
        return false;
    if (m_has_block && !needs_input())
        return false;

    if (m_has_block)
    {
        read_frame(m_frames - 1, m_previous_left, m_previous_right);
        m_has_previous = true;
        m_position -= static_cast<double>(m_frames);
    }

    m_data = static_cast<const std::uint8_t*>(data);
    m_frames = frames;
    m_has_block = true;
    return true;
}

float PcmVoice::read_sample(std::size_t frame, std::uint32_t channel) const
{
    const std::size_t index = frame * m_format.channels + channel;
    if (m_format.format == SampleFormat::pcm16_le)
    {
        const std::uint8_t* const p = m_data + index * 2;
        const std::uint16_t raw = static_cast<std::uint16_t>(p[0]) |
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
        const std::int32_t value = (raw & 0x8000u) ? static_cast<std::int32_t>(raw) - 65536
                                                   : static_cast<std::int32_t>(raw);
        return static_cast<float>(value) / 32768.0f;
    }

    float value = 0.0f;
    std::memcpy(&value, m_data + index * sizeof(float), sizeof(float));
    return value;
}

void PcmVoice::read_frame(std::size_t frame, float& left, float& right) const
{
    if (m_format.channels == 1)
    {
        left = read_sample(frame, 0);
        right = left;
    }
    else
    {
        left = read_sample(frame, 0);
        right = read_sample(frame, 1);
    }
}

bool PcmVoice::can_sample(double position) const
{
    if (!m_has_block || m_frames == 0 || position < -1.0)
        return false;
    if (position < 0.0)
        return m_has_previous && m_frames >= 1;

    const double floor_position = std::floor(position);
    if (floor_position < 0.0)
        return m_has_previous && m_frames >= 1;
    if (floor_position + 1.0 >= static_cast<double>(m_frames))
        return false;
    return true;
}

std::size_t PcmVoice::mix(float* output, std::size_t output_frames)
{
    if (!m_configured || output == nullptr || output_frames == 0 || !m_has_block)
        return 0;

    const double step = static_cast<double>(m_format.sample_rate) /
        (static_cast<double>(m_output_rate) * static_cast<double>(m_pitch));
    std::size_t produced = 0;
    while (produced < output_frames)
    {
        if (!can_sample(m_position))
            break;

        const double floor_position = std::floor(m_position);
        const double fraction = m_position - floor_position;
        float a_left = 0.0f;
        float a_right = 0.0f;
        float b_left = 0.0f;
        float b_right = 0.0f;

        if (floor_position < 0.0)
        {
            a_left = m_previous_left;
            a_right = m_previous_right;
            read_frame(0, b_left, b_right);
        }
        else
        {
            const std::size_t index = static_cast<std::size_t>(floor_position);
            read_frame(index, a_left, a_right);
            read_frame(index + 1, b_left, b_right);
        }

        const float factor = static_cast<float>(fraction);
        const float left = (a_left + (b_left - a_left) * factor) * m_gain;
        const float right = (a_right + (b_right - a_right) * factor) * m_gain;
        output[produced * kSinkChannels + 0] += left;
        output[produced * kSinkChannels + 1] += right;
        m_position += step;
        ++produced;
    }
    return produced;
}
} // namespace ps3audio
