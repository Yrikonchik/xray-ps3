/*
 * Minimal PS3 audio sink over PSL1GHT's libaudio (milestone 6).
 *
 * API reference: $PS3DEV/ppu/include/audio/audio.h and
 * $PS3DEV/ppu/include/sys/event_queue.h. The call sequence mirrors
 * $PS3DEV/build/PSL1GHT/samples/audio/audiosync/source/main.c:
 *   audioInit -> audioPortOpen -> audioGetPortConfig ->
 *   audioCreateNotifyEventQueue -> audioSetNotifyEventQueue ->
 *   sysEventQueueDrain -> audioPortStart ->
 *   [sysEventQueueReceive -> fill the next block]* ->
 *   audioPortStop -> audioRemoveNotifyEventQueue -> audioPortClose ->
 *   sysEventQueueDestroy -> audioQuit
 *
 * libaudio takes interleaved 32-bit float PCM in blocks of AUDIO_BLOCK_SAMPLES
 * (256) frames. The SDL_psl1ght audio backend uses 48 kHz
 * ($PS3DEV/build/ps3libraries/build/sdl_psl1ght/src/audio/psl1ght/SDL_psl1ghtaudio.c).
 *
 * The module is deliberately free of xrCore. On the PS3 the block size in bytes
 * is channelCount * 256 * sizeof(float): 2 KiB per stereo block, 16 KiB for
 * the 8-block port used by the bring-up test.
 */

#ifndef PS3_AUDIO_H
#define PS3_AUDIO_H

#include <ppu-types.h>

#include <audio/audio.h>
#include <sys/event_queue.h>

#include "ps3_pcm.h"

namespace ps3audio
{
constexpr u32 kBlockFrames = AUDIO_BLOCK_SAMPLES;
constexpr u32 kDefaultSampleRate = 48000;

static_assert(kBlockFrames == kPcmBlockFrames, "libaudio block size changed; update ps3_pcm.h");

struct Port
{
    u32 number = 0;
    audioPortConfig config = {};
    sys_event_queue_t queue = 0;
    sys_ipc_key_t queue_key = 0;
    u32 next_block = 0;
    float* data = nullptr;
};

// One-to-one wrappers around the libaudio lifecycle; every function returns the
// library result code (0 on success) so callers can log each step.
s32 init();
s32 open_port(Port& port, u32 channels, u32 blocks, float level);
s32 read_config(Port& port);
s32 create_event_queue(Port& port);
s32 attach_event_queue(const Port& port);
s32 drain_events(const Port& port);
s32 start_port(const Port& port);
s32 wait_event(const Port& port, u32 timeout_us, bool& received);
float* block_ptr(const Port& port, u32 index);
s32 stop_port(const Port& port);
s32 detach_event_queue(const Port& port);
s32 close_port(const Port& port);
s32 destroy_event_queue(const Port& port);
s32 quit();
} // namespace ps3audio

#endif // PS3_AUDIO_H
