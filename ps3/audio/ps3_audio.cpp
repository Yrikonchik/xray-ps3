#include "ps3_audio.h"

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
    PcmLayout layout;
    layout.channels = static_cast<u32>(port.config.channelCount);
    layout.block_count = static_cast<u32>(port.config.numBlocks);
    layout.block_frames = kBlockFrames;
    if (port.data == nullptr || !pcm_layout_valid(layout))
        return nullptr;
    return pcm_block_ptr(port.data, layout, index);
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
} // namespace ps3audio
