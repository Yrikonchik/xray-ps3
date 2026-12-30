/*
 * level.snd_static parser (milestone 6: level audio).
 *
 * xrGame's CLevelSoundManager reads l01_escape's static positional sounds from
 * `level.snd_static` (src/xrGame/level_sounds.cpp, SStaticSound::Load):
 *
 *   - the file is a sequence of top-level chunks;
 *   - each top-level chunk body contains a chunk id 0 whose payload is one
 *     sound record:
 *       stringZ  wav_name (e.g. "ambient\...")
 *       float3   position
 *       float    volume
 *       float    frequency
 *       u32 x 6  active_time.x/y, play_time.x/y, pause_time.x/y
 *
 * Everything on disk is little-endian and the PS3 PPU is big-endian, so every
 * field is assembled from bytes rather than reinterpreted. The module is
 * xrCore-free so tools/geom-selftest.cpp and the fuzz harnesses can check it
 * on the host.
 */

#ifndef PS3GEOM_LEVEL_SOUNDS_H
#define PS3GEOM_LEVEL_SOUNDS_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps3geom
{
struct StaticSound
{
    std::string name;
    float position[3] = {};
    float volume = 1.0f;
    float frequency = 1.0f;
    std::uint32_t active_time[2] = {};
    std::uint32_t play_time[2] = {};
    std::uint32_t pause_time[2] = {};
};

// Parses all static sound records. Returns false and sets `error` on a
// truncated/oversized chunk or malformed record; `out` is cleared on failure.
bool parse_level_sounds(const void* data, std::size_t size, std::vector<StaticSound>& out,
    std::string& error);
} // namespace ps3geom

#endif // PS3GEOM_LEVEL_SOUNDS_H
