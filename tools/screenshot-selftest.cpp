/*
 * Host self-test for ps3/debug/screenshot.cpp (trigger parser + PNG writer).
 *
 * Build and run on the PC:
 *   g++ -std=c++17 -O2 -Wall -Wextra -I ps3/debug \
 *       tools/screenshot-selftest.cpp ps3/debug/screenshot.cpp \
 *       -o /tmp/screenshot-selftest
 *   /tmp/screenshot-selftest
 */
#include "screenshot.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
int g_failures = 0;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

std::uint32_t read_be32(const std::uint8_t* p)
{
    return (std::uint32_t)p[0] << 24 | (std::uint32_t)p[1] << 16 | (std::uint32_t)p[2] << 8 | (std::uint32_t)p[3];
}

std::uint32_t crc32_bytes(const std::uint8_t* data, std::size_t size)
{
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1) ? (0xedb88320u ^ (crc >> 1)) : (crc >> 1);
    }
    return crc ^ 0xffffffffu;
}

bool read_file(const char* path, std::vector<std::uint8_t>& out)
{
    std::FILE* file = std::fopen(path, "rb");
    if (file == nullptr)
        return false;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size < 0)
    {
        std::fclose(file);
        return false;
    }
    out.resize((std::size_t)size);
    const bool ok = size == 0 || std::fread(out.data(), 1, out.size(), file) == out.size();
    std::fclose(file);
    return ok;
}

void test_triggers()
{
    ps3shot::Trigger triggers[ps3shot::kMaxTriggers];
    const char* error = nullptr;
    const std::size_t count = ps3shot::parse_triggers("frame:30, time:12.5, degree:90", triggers,
        ps3shot::kMaxTriggers, &error);
    check(count == 3, "parse three triggers");
    if (count == 3)
    {
        check(triggers[0].type == ps3shot::TriggerType::frame && triggers[0].value == 30.0,
            "frame trigger fields");
        check(triggers[1].type == ps3shot::TriggerType::time && triggers[1].value == 12.5,
            "time trigger fields");
        check(triggers[2].type == ps3shot::TriggerType::degree && triggers[2].value == 90.0,
            "degree trigger fields");
        check(std::strcmp(triggers[0].tag, "frame_30") == 0, "frame tag");
        check(std::strcmp(triggers[1].tag, "time_12_5") == 0, "time tag");
        check(std::strcmp(triggers[2].tag, "degree_90") == 0, "degree tag");

        check(!ps3shot::check_trigger(triggers[0], 29, 0.0, 0.0), "frame trigger not early");
        check(ps3shot::check_trigger(triggers[0], 30, 0.0, 0.0), "frame trigger fires");
        check(!ps3shot::check_trigger(triggers[0], 31, 0.0, 0.0), "frame trigger fires once");
        check(!ps3shot::check_trigger(triggers[1], 0, 12.49, 0.0), "time trigger not early");
        check(ps3shot::check_trigger(triggers[1], 0, 12.5, 0.0), "time trigger fires");
        check(!ps3shot::check_trigger(triggers[2], 0, 0.0, 89.9), "degree trigger not early");
        check(ps3shot::check_trigger(triggers[2], 0, 0.0, 90.0), "degree trigger fires");
    }

    const char* invalid[] = {"", "frame", "frame:", "bogus:1", "frame:-1", "frame:1x", ",frame:1"};
    for (const char* text : invalid)
    {
        error = nullptr;
        check(ps3shot::parse_triggers(text, triggers, ps3shot::kMaxTriggers, &error) == 0 && error != nullptr,
            "reject invalid trigger config");
    }

    error = nullptr;
    check(ps3shot::parse_triggers("frame:1,frame:2,frame:3,frame:4,frame:5,frame:6,frame:7,frame:8,frame:9",
              triggers, ps3shot::kMaxTriggers, &error) == 0 && error != nullptr,
        "reject too many triggers");
}

void test_png()
{
    const std::uint32_t image[3][4] = {
        {0xff112233, 0xff445566, 0xff778899, 0xffaabbcc},
        {0xff010203, 0xff040506, 0xff070809, 0xff0a0b0c},
        {0xffffffff, 0xff000000, 0xff123456, 0xffabcdef},
    };
    const char* path = "/tmp/ps3-screenshot-selftest.png";
    std::size_t written = 0;
    const char* error = nullptr;
    check(ps3shot::write_png(path, &image[0][0], 4, 3, 4, &written, &error), "write PNG");

    std::vector<std::uint8_t> bytes;
    check(read_file(path, bytes), "read PNG back");
    check(bytes.size() == written, "reported size matches file");
    std::remove(path);

    const std::uint8_t signature[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
    check(bytes.size() > 8 && std::memcmp(bytes.data(), signature, 8) == 0, "PNG signature");

    std::size_t pos = 8;
    bool have_ihdr = false;
    bool have_iend = false;
    bool have_idat = false;
    std::uint32_t width = 0, height = 0, bit_depth = 0, colour_type = 0;
    std::vector<std::uint8_t> idat;
    while (pos + 12 <= bytes.size())
    {
        const std::uint32_t length = read_be32(bytes.data() + pos);
        if (pos + 12 + length > bytes.size())
        {
            check(false, "PNG chunk stays in file");
            break;
        }
        const std::uint8_t* type = bytes.data() + pos + 4;
        const std::uint8_t* data = bytes.data() + pos + 8;
        const std::uint32_t expected_crc = read_be32(data + length);
        std::vector<std::uint8_t> crc_input(4 + length);
        std::memcpy(crc_input.data(), type, 4);
        if (length != 0)
            std::memcpy(crc_input.data() + 4, data, length);
        check(crc32_bytes(crc_input.data(), crc_input.size()) == expected_crc, "PNG chunk CRC");
        if (std::memcmp(type, "IHDR", 4) == 0)
        {
            have_ihdr = true;
            width = read_be32(data);
            height = read_be32(data + 4);
            bit_depth = data[8];
            colour_type = data[9];
        }
        else if (std::memcmp(type, "IDAT", 4) == 0)
        {
            have_idat = true;
            idat.insert(idat.end(), data, data + length);
        }
        else if (std::memcmp(type, "IEND", 4) == 0)
            have_iend = true;
        pos += 12 + length;
    }
    check(have_ihdr && have_idat && have_iend, "PNG has IHDR, IDAT, IEND");
    check(width == 4 && height == 3 && bit_depth == 8 && colour_type == 2, "PNG IHDR fields");

    std::vector<std::uint8_t> raw;
    if (idat.size() >= 6)
    {
        check(idat[0] == 0x78 && idat[1] == 0x01, "zlib header");
        const std::size_t payload_end = idat.size() - 4;
        std::size_t ip = 2;
        bool done = false;
        while (ip + 5 <= payload_end)
        {
            const bool final = (idat[ip] & 1u) != 0;
            const std::uint32_t len = (std::uint32_t)idat[ip + 1] | (std::uint32_t)idat[ip + 2] << 8;
            const std::uint32_t nlen = (std::uint32_t)idat[ip + 3] | (std::uint32_t)idat[ip + 4] << 8;
            check(nlen == ((~len) & 0xffffu), "deflate stored block length complement");
            ip += 5;
            if (ip + len > payload_end)
            {
                check(false, "deflate block stays in IDAT");
                break;
            }
            raw.insert(raw.end(), idat.begin() + (long)ip, idat.begin() + (long)(ip + len));
            ip += len;
            if (final)
            {
                done = true;
                break;
            }
        }
        check(done, "deflate final block");
        check(ip == payload_end, "deflate consumed all IDAT payload");
        const std::uint32_t expected_adler = (std::uint32_t)idat[payload_end] << 24 |
            (std::uint32_t)idat[payload_end + 1] << 16 | (std::uint32_t)idat[payload_end + 2] << 8 |
            idat[payload_end + 3];
        std::uint32_t a = 1, b = 0;
        for (std::uint8_t value : raw)
        {
            a = (a + value) % 65521u;
            b = (b + a) % 65521u;
        }
        check(expected_adler == ((b << 16) | a), "zlib Adler-32");
    }

    std::vector<std::uint8_t> expected;
    for (int y = 0; y < 3; ++y)
    {
        expected.push_back(0);
        for (int x = 0; x < 4; ++x)
        {
            const std::uint32_t word = image[y][x];
            expected.push_back((std::uint8_t)((word >> 16) & 0xffu));
            expected.push_back((std::uint8_t)((word >> 8) & 0xffu));
            expected.push_back((std::uint8_t)(word & 0xffu));
        }
    }
    check(raw == expected, "PNG pixels match RGB input");
}
} // namespace

int main()
{
    test_triggers();
    test_png();
    if (g_failures == 0)
        std::printf("screenshot selftest: all checks passed\n");
    else
        std::printf("screenshot selftest: %d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
