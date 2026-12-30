#include "level_sounds.h"

#include <cstring>

namespace ps3geom
{
namespace
{
std::uint32_t read_le32(const std::uint8_t* at)
{
    return static_cast<std::uint32_t>(at[0]) | (static_cast<std::uint32_t>(at[1]) << 8) |
        (static_cast<std::uint32_t>(at[2]) << 16) | (static_cast<std::uint32_t>(at[3]) << 24);
}

float read_float(const std::uint8_t* at)
{
    const std::uint32_t bits = read_le32(at);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool parse_record(const std::uint8_t* payload, std::size_t size, StaticSound& sound, std::string& error)
{
    std::size_t pos = 0;
    while (pos < size && payload[pos] != 0)
        ++pos;
    if (pos == 0 || pos >= size)
    {
        error = "level.snd_static: missing or empty sound name";
        return false;
    }
    sound = StaticSound();
    sound.name.assign(reinterpret_cast<const char*>(payload), pos);
    ++pos; // NUL terminator

    constexpr std::size_t kRecordFloatsAndTimes = 3 * 4 + 4 + 4 + 6 * 4;
    if (size - pos < kRecordFloatsAndTimes)
    {
        error = "level.snd_static: truncated sound record";
        return false;
    }

    for (int axis = 0; axis < 3; ++axis)
    {
        sound.position[axis] = read_float(payload + pos);
        pos += 4;
    }
    sound.volume = read_float(payload + pos);
    pos += 4;
    sound.frequency = read_float(payload + pos);
    pos += 4;
    for (int i = 0; i < 2; ++i)
    {
        sound.active_time[i] = read_le32(payload + pos);
        pos += 4;
    }
    for (int i = 0; i < 2; ++i)
    {
        sound.play_time[i] = read_le32(payload + pos);
        pos += 4;
    }
    for (int i = 0; i < 2; ++i)
    {
        sound.pause_time[i] = read_le32(payload + pos);
        pos += 4;
    }
    return true;
}
} // namespace

bool parse_level_sounds(const void* data, std::size_t size, std::vector<StaticSound>& out,
    std::string& error)
{
    out.clear();
    error.clear();
    if (data == nullptr || size == 0)
    {
        error = "level.snd_static: empty file";
        return false;
    }

    const std::uint8_t* const bytes = static_cast<const std::uint8_t*>(data);
    std::size_t offset = 0;
    while (offset < size)
    {
        if (size - offset < 8)
        {
            error = "level.snd_static: truncated outer chunk header";
            out.clear();
            return false;
        }
        const std::uint32_t outer_id = read_le32(bytes + offset);
        const std::uint32_t outer_size = read_le32(bytes + offset + 4);
        (void)outer_id;
        offset += 8;
        if (outer_size > size - offset)
        {
            error = "level.snd_static: outer chunk extends past end of file";
            out.clear();
            return false;
        }

        const std::uint8_t* const body = bytes + offset;
        const std::size_t body_size = outer_size;
        offset += outer_size;

        /* Match SStaticSound::Load(): find chunk 0 inside the outer chunk and
         * read the record from its payload. If the body carries a bare record
         * (no inner chunk wrapper), parse it directly as a fallback. */
        const std::uint8_t* payload = nullptr;
        std::size_t payload_size = 0;
        std::size_t inner = 0;
        while (inner + 8 <= body_size)
        {
            const std::uint32_t inner_id = read_le32(body + inner);
            const std::uint32_t inner_size = read_le32(body + inner + 4);
            inner += 8;
            if (inner_size > body_size - inner)
                break;
            if (inner_id == 0)
            {
                payload = body + inner;
                payload_size = inner_size;
                break;
            }
            inner += inner_size;
        }

        StaticSound sound;
        if (payload != nullptr)
        {
            if (!parse_record(payload, payload_size, sound, error))
            {
                out.clear();
                return false;
            }
        }
        else if (!parse_record(body, body_size, sound, error))
        {
            out.clear();
            return false;
        }
        out.push_back(std::move(sound));
    }

    if (out.empty())
    {
        error = "level.snd_static: no sounds";
        return false;
    }
    return true;
}
} // namespace ps3geom
