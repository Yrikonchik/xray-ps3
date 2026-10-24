#include "rsx_texture.h"

namespace ps3tex
{
RsxFormat rsx_format(Format format)
{
    switch (format)
    {
    case format_dxt1: return RsxFormat::dxt1;
    case format_dxt3: return RsxFormat::dxt23;
    case format_dxt5: return RsxFormat::dxt45;
    case format_a8r8g8b8: return RsxFormat::a8r8g8b8;
    case format_x8r8g8b8: return RsxFormat::d8r8g8b8;
    case format_r5g6b5: return RsxFormat::r5g6b5;
    case format_a1r5g5b5: return RsxFormat::a1r5g5b5;
    case format_a8b8g8r8:
    case format_x8b8g8r8:
    case format_unknown:
    case format_count:
        break;
    }
    return RsxFormat::none;
}

const char* rsx_format_name(RsxFormat format)
{
    switch (format)
    {
    case RsxFormat::dxt1: return "DXT1";
    case RsxFormat::dxt23: return "DXT23";
    case RsxFormat::dxt45: return "DXT45";
    case RsxFormat::a8r8g8b8: return "A8R8G8B8";
    case RsxFormat::d8r8g8b8: return "D8R8G8B8";
    case RsxFormat::r5g6b5: return "R5G6B5";
    case RsxFormat::a1r5g5b5: return "A1R5G5B5";
    case RsxFormat::none: break;
    }
    return "none";
}

std::uint32_t rsx_swap_unit(Format format)
{
    switch (format)
    {
    case format_dxt1: /* the DDS block is the RSX block: nothing to reverse */
    case format_dxt3:
    case format_dxt5:
        return 0;
    case format_a8r8g8b8:
    case format_x8r8g8b8:
        return 4;
    case format_r5g6b5:
    case format_a1r5g5b5:
        return 2;
    case format_a8b8g8r8: // no matching RSX format: needs a channel swizzle
    case format_x8b8g8r8:
    case format_unknown:
    case format_count:
        break;
    }
    return 0;
}

std::size_t swap_payload(void* data, std::size_t size, std::uint32_t unit)
{
    if (!data || unit == 0)
        return 0;

    const std::size_t groups = size / unit;
    std::uint8_t* bytes = static_cast<std::uint8_t*>(data);

    for (std::size_t g = 0; g < groups; ++g)
    {
        std::uint8_t* group = bytes + g * unit;
        for (std::uint32_t i = 0; i < unit / 2; ++i)
        {
            const std::uint8_t tmp = group[i];
            group[i] = group[unit - 1 - i];
            group[unit - 1 - i] = tmp;
        }
    }

    return groups * unit;
}

} // namespace ps3tex
