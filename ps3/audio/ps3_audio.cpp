#include "ps3_audio.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ps3audio
{
s32 init()
{
    return audioInit();
}

s32 open_port(Port& port, u32 channels, u32 blocks, float level)
{
    audioPortParam params = {};
    params.numChannels = channels;
    params.numBlocks = blocks;
    params.attrib = AUDIO_PORT_INITLEVEL;
    params.level = level;
    return audioPortOpen(&params, &port.number);
}

s32 read_config(Port& port)
{
    const s32 result = audioGetPortConfig(port.number, &port.config);
    if (result == 0)
    {
        port.data = reinterpret_cast<float*>(static_cast<std::uintptr_t>(port.config.audioDataStart));
        port.next_block = 0;
    }
    return result;
}

s32 create_event_queue(Port& port)
{
    return audioCreateNotifyEventQueue(&port.queue, &port.queue_key);
}

s32 attach_event_queue(const Port& port)
{
    return audioSetNotifyEventQueue(port.queue_key);
}

s32 drain_events(const Port& port)
{
    return sysEventQueueDrain(port.queue);
}

s32 start_port(const Port& port)
{
    return audioPortStart(port.number);
}

s32 wait_event(const Port& port, u32 timeout_us, bool& received)
{
    sys_event_t event = {};
    const s32 result = sysEventQueueReceive(port.queue, &event, timeout_us);
    received = result == 0;
    return result;
}

float* block_ptr(const Port& port, u32 index)
{
    if (port.data == nullptr || port.config.channelCount == 0 || port.config.numBlocks == 0)
        return nullptr;
    if (index >= port.config.numBlocks)
        return nullptr;
    return port.data + static_cast<std::size_t>(index) * port.config.channelCount * kBlockFrames;
}

s32 stop_port(const Port& port)
{
    return audioPortStop(port.number);
}

s32 detach_event_queue(const Port& port)
{
    return audioRemoveNotifyEventQueue(port.queue_key);
}

s32 close_port(const Port& port)
{
    return audioPortClose(port.number);
}

s32 destroy_event_queue(const Port& port)
{
    return sysEventQueueDestroy(port.queue, 0);
}

s32 quit()
{
    return audioQuit();
}

void fill_sine(float* block, u32 frames, u32 channels, float frequency_hz, float sample_rate_hz,
    float amplitude, float& phase)
{
    if (block == nullptr || channels == 0 || sample_rate_hz <= 0.0f)
        return;
    constexpr float kTwoPi = 2.0f * 3.14159265f;
    const float step = kTwoPi * frequency_hz / sample_rate_hz;
    for (u32 frame = 0; frame < frames; ++frame)
    {
        const float value = std::sin(phase) * amplitude;
        for (u32 channel = 0; channel < channels; ++channel)
            block[frame * channels + channel] = value;
        phase += step;
        if (phase >= kTwoPi)
            phase -= kTwoPi;
    }
}
} // namespace ps3audio
