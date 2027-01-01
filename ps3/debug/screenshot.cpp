/*
 * Optional PS3 debug screenshots: trigger parsing and a dependency-free PNG
 * writer. See screenshot.h.
 *
 * PNG is written with stored (uncompressed) deflate blocks, so no zlib is
 * needed on the PS3 or the host. The file is ~2.8 MB for a 1280x720 frame.
 */
#include "screenshot.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps3shot
{
namespace
{
void set_error(const char** error, const char* message)
{
    if (error != nullptr)
        *error = message;
}

bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool write_all(std::FILE* file, const void* data, std::size_t size)
{
    if (size == 0)
        return true;
    return std::fwrite(data, 1, size, file) == size;
}

void put_be32(std::uint8_t* out, std::uint32_t value)
{
    out[0] = (std::uint8_t)(value >> 24);
    out[1] = (std::uint8_t)(value >> 16);
    out[2] = (std::uint8_t)(value >> 8);
    out[3] = (std::uint8_t)value;
}

void make_crc_table(std::uint32_t table[256])
{
    for (std::uint32_t n = 0; n < 256; ++n)
    {
        std::uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        table[n] = c;
    }
}

void crc_update(std::uint32_t& crc, const std::uint8_t* data, std::size_t size, const std::uint32_t table[256])
{
    for (std::size_t i = 0; i < size; ++i)
        crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
}

void adler_update(std::uint32_t& a, std::uint32_t& b, const std::uint8_t* data, std::size_t size)
{
    for (std::size_t i = 0; i < size; ++i)
    {
        a += data[i];
        if (a >= 65521u)
            a -= 65521u;
        b += a;
        if (b >= 65521u)
            b -= 65521u;
    }
}

void format_tag(Trigger& trigger)
{
    char number[24];
    std::snprintf(number, sizeof(number), "%g", trigger.value);
    for (char* c = number; *c != '\0'; ++c)
        if (*c == '.')
            *c = '_';

    const char* type = "frame";
    if (trigger.type == TriggerType::time)
        type = "time";
    else if (trigger.type == TriggerType::degree)
        type = "degree";
    std::snprintf(trigger.tag, sizeof(trigger.tag), "%s_%s", type, number);
}

bool write_chunk(std::FILE* file, const char type[4], const std::uint8_t* data, std::uint32_t size,
    const std::uint32_t table[256], const char** error)
{
    std::uint8_t length[4];
    put_be32(length, size);
    if (!write_all(file, length, sizeof(length)) || !write_all(file, type, 4) ||
        !write_all(file, data, size))
    {
        set_error(error, "write failed");
        return false;
    }
    std::uint32_t crc = 0xffffffffu;
    crc_update(crc, reinterpret_cast<const std::uint8_t*>(type), 4, table);
    crc_update(crc, data, size, table);
    crc ^= 0xffffffffu;
    std::uint8_t crc_bytes[4];
    put_be32(crc_bytes, crc);
    if (!write_all(file, crc_bytes, sizeof(crc_bytes)))
    {
        set_error(error, "write failed");
        return false;
    }
    return true;
}
} // namespace

std::size_t parse_triggers(const char* text, Trigger* out, std::size_t max, const char** error)
{
    set_error(error, nullptr);
    if (text == nullptr || out == nullptr || max == 0)
    {
        set_error(error, "empty trigger config");
        return 0;
    }

    std::size_t count = 0;
    const char* p = text;
    while (*p != '\0')
    {
        while (is_space(*p))
            ++p;
        if (*p == '\0')
            break;
        if (*p == ',')
        {
            set_error(error, "empty trigger entry");
            return 0;
        }
        if (count >= max)
        {
            set_error(error, "too many triggers");
            return 0;
        }

        const char* start = p;
        while (*p != '\0' && *p != ',')
            ++p;
        const char* end = p;
        while (end > start && is_space(end[-1]))
            --end;

        const char* colon = start;
        while (colon < end && *colon != ':')
            ++colon;
        if (colon == end)
        {
            set_error(error, "expected type:value");
            return 0;
        }
        const char* type_end = colon;
        while (type_end > start && is_space(type_end[-1]))
            --type_end;
        const std::size_t type_len = (std::size_t)(type_end - start);

        Trigger trigger;
        if (type_len == 5 && std::strncmp(start, "frame", 5) == 0)
            trigger.type = TriggerType::frame;
        else if (type_len == 4 && std::strncmp(start, "time", 4) == 0)
            trigger.type = TriggerType::time;
        else if ((type_len == 6 && std::strncmp(start, "degree", 6) == 0) ||
                 (type_len == 5 && std::strncmp(start, "angle", 5) == 0))
            trigger.type = TriggerType::degree;
        else
        {
            set_error(error, "unknown trigger type");
            return 0;
        }

        const char* value_start = colon + 1;
        while (value_start < end && is_space(*value_start))
            ++value_start;
        if (value_start == end)
        {
            set_error(error, "missing trigger value");
            return 0;
        }
        char* number_end = nullptr;
        const double value = std::strtod(value_start, &number_end);
        if (number_end == value_start)
        {
            set_error(error, "invalid trigger number");
            return 0;
        }
        while (number_end < end && is_space(*number_end))
            ++number_end;
        if (number_end != end)
        {
            set_error(error, "trailing text after trigger value");
            return 0;
        }
        if (!(value >= 0.0) || value > 1.0e9)
        {
            set_error(error, "trigger value out of range");
            return 0;
        }

        trigger.value = value;
        trigger.fired = false;
        format_tag(trigger);
        out[count++] = trigger;

        if (*p == ',')
            ++p;
    }

    if (count == 0)
    {
        set_error(error, "empty trigger config");
        return 0;
    }
    return count;
}

bool check_trigger(Trigger& trigger, std::uint64_t frame, double seconds, double angle_degrees)
{
    if (trigger.fired)
        return false;

    bool hit = false;
    switch (trigger.type)
    {
    case TriggerType::frame:
        hit = static_cast<double>(frame) >= trigger.value;
        break;
    case TriggerType::time:
        hit = seconds >= trigger.value;
        break;
    case TriggerType::degree:
        hit = angle_degrees >= trigger.value;
        break;
    }
    if (hit)
        trigger.fired = true;
    return hit;
}

bool write_png(const char* path, const std::uint32_t* pixels, std::uint32_t width, std::uint32_t height,
    std::uint32_t stride_pixels, std::size_t* bytes_written, const char** error)
{
    set_error(error, nullptr);
    if (path == nullptr || pixels == nullptr)
    {
        set_error(error, "no file or pixel buffer");
        return false;
    }
    if (width == 0 || height == 0 || stride_pixels < width)
    {
        set_error(error, "invalid image dimensions");
        return false;
    }

    const std::uint64_t row_bytes = 1u + static_cast<std::uint64_t>(width) * 3u;
    const std::uint64_t raw_size = row_bytes * static_cast<std::uint64_t>(height);
    if (raw_size > 0xfffffff0ull)
    {
        set_error(error, "image too large for a stored PNG");
        return false;
    }
    const std::uint64_t block_count = (raw_size + 65534u) / 65535u;
    const std::uint64_t idat_size64 = 2u + block_count * 5u + raw_size + 4u;
    if (idat_size64 > 0xffffffffull)
    {
        set_error(error, "PNG IDAT too large");
        return false;
    }
    const std::uint32_t idat_size = static_cast<std::uint32_t>(idat_size64);

    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr)
    {
        set_error(error, "cannot open file");
        return false;
    }

    std::uint32_t crc_table[256];
    make_crc_table(crc_table);

    const std::uint8_t signature[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
    if (!write_all(file, signature, sizeof(signature)))
    {
        set_error(error, "write failed");
        std::fclose(file);
        return false;
    }

    std::uint8_t ihdr[13];
    put_be32(ihdr + 0, width);
    put_be32(ihdr + 4, height);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // colour type: truecolour RGB
    ihdr[10] = 0; // compression: deflate
    ihdr[11] = 0; // filter: adaptive
    ihdr[12] = 0; // interlace: none
    if (!write_chunk(file, "IHDR", ihdr, sizeof(ihdr), crc_table, error))
    {
        std::fclose(file);
        return false;
    }

    std::uint8_t idat_length[4];
    put_be32(idat_length, idat_size);
    if (!write_all(file, idat_length, sizeof(idat_length)) || !write_all(file, "IDAT", 4))
    {
        set_error(error, "write failed");
        std::fclose(file);
        return false;
    }
    std::uint32_t crc = 0xffffffffu;
    crc_update(crc, reinterpret_cast<const std::uint8_t*>("IDAT"), 4, crc_table);

    const std::uint8_t zlib_header[2] = {0x78, 0x01};
    if (!write_all(file, zlib_header, sizeof(zlib_header)))
    {
        set_error(error, "write failed");
        std::fclose(file);
        return false;
    }
    crc_update(crc, zlib_header, sizeof(zlib_header), crc_table);

    std::vector<std::uint8_t> block(65535);
    std::vector<std::uint8_t> row(static_cast<std::size_t>(row_bytes));
    std::uint32_t block_len = 0;
    std::uint64_t flushed = 0;
    std::uint32_t adler_a = 1;
    std::uint32_t adler_b = 0;

    const auto flush_block = [&](bool final) -> bool {
        std::uint8_t header[5];
        header[0] = final ? 1 : 0;
        header[1] = (std::uint8_t)(block_len & 0xffu);
        header[2] = (std::uint8_t)((block_len >> 8) & 0xffu);
        const std::uint32_t nlen = (~block_len) & 0xffffu;
        header[3] = (std::uint8_t)(nlen & 0xffu);
        header[4] = (std::uint8_t)((nlen >> 8) & 0xffu);
        if (!write_all(file, header, sizeof(header)) ||
            !write_all(file, block.data(), block_len))
        {
            set_error(error, "write failed");
            return false;
        }
        crc_update(crc, header, sizeof(header), crc_table);
        crc_update(crc, block.data(), block_len, crc_table);
        flushed += block_len;
        block_len = 0;
        return true;
    };

    for (std::uint32_t y = 0; y < height; ++y)
    {
        row[0] = 0; // filter type: None
        std::uint8_t* dst = row.data() + 1;
        const std::uint32_t* src = pixels + static_cast<std::size_t>(y) * stride_pixels;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint32_t word = src[x];
            dst[0] = (std::uint8_t)((word >> 16) & 0xffu);
            dst[1] = (std::uint8_t)((word >> 8) & 0xffu);
            dst[2] = (std::uint8_t)(word & 0xffu);
            dst += 3;
        }

        std::size_t offset = 0;
        while (offset < row.size())
        {
            const std::size_t take = std::min(row.size() - offset, (std::size_t)(65535u - block_len));
            std::memcpy(block.data() + block_len, row.data() + offset, take);
            adler_update(adler_a, adler_b, row.data() + offset, take);
            block_len += (std::uint32_t)take;
            offset += take;
            if (block_len == 65535u)
            {
                const bool final = (flushed + block_len == raw_size);
                if (!flush_block(final))
                {
                    std::fclose(file);
                    return false;
                }
            }
        }
    }
    if (block_len != 0)
    {
        if (!flush_block(true))
        {
            std::fclose(file);
            return false;
        }
    }

    const std::uint32_t adler = (adler_b << 16) | adler_a;
    std::uint8_t adler_bytes[4];
    put_be32(adler_bytes, adler);
    if (!write_all(file, adler_bytes, sizeof(adler_bytes)))
    {
        set_error(error, "write failed");
        std::fclose(file);
        return false;
    }
    crc_update(crc, adler_bytes, sizeof(adler_bytes), crc_table);
    crc ^= 0xffffffffu;
    std::uint8_t crc_bytes[4];
    put_be32(crc_bytes, crc);
    if (!write_all(file, crc_bytes, sizeof(crc_bytes)))
    {
        set_error(error, "write failed");
        std::fclose(file);
        return false;
    }

    if (!write_chunk(file, "IEND", nullptr, 0, crc_table, error))
    {
        std::fclose(file);
        return false;
    }

    const long position = std::ftell(file);
    if (std::fclose(file) != 0)
    {
        set_error(error, "close failed");
        return false;
    }
    if (bytes_written != nullptr)
        *bytes_written = position >= 0 ? static_cast<std::size_t>(position) : static_cast<std::size_t>(57u + idat_size);
    return true;
}
} // namespace ps3shot
