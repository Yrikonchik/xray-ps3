#include "endian_swap.h"

#include <cstddef>
#include <cstring>

namespace ps3geom
{
namespace
{
/* D3D9 allows up to MAXD3DDECLLENGTH (64) declaration entries for one stream;
 * the level files use five. Keeping the whole maximum here costs 768 bytes of
 * stack in a conversion that runs a few dozen times per level. */
constexpr std::size_t kMaxSwapElements = 64;

struct SwapElement
{
    std::uint32_t offset = 0;
    std::uint32_t unit = 0;
    std::uint32_t count = 0;
};

inline void swap_unit(std::uint8_t* at, std::uint32_t unit)
{
    if (unit == 4)
    {
        std::uint32_t value = 0;
        std::memcpy(&value, at, sizeof(value));
        value = __builtin_bswap32(value);
        std::memcpy(at, &value, sizeof(value));
    }
    else
    {
        std::uint16_t value = 0;
        std::memcpy(&value, at, sizeof(value));
        value = __builtin_bswap16(value);
        std::memcpy(at, &value, sizeof(value));
    }
}
} // namespace

bool vertex_element_units(VertexType type, std::uint32_t& unit_bytes, std::uint32_t& unit_count)
{
    switch (type)
    {
    case VertexType::Float1: unit_bytes = 4; unit_count = 1; return true;
    case VertexType::Float2: unit_bytes = 4; unit_count = 2; return true;
    case VertexType::Float3: unit_bytes = 4; unit_count = 3; return true;
    case VertexType::Float4: unit_bytes = 4; unit_count = 4; return true;
    case VertexType::D3DColor: unit_bytes = 4; unit_count = 1; return true;
    case VertexType::UByte4: unit_bytes = 4; unit_count = 1; return true;
    case VertexType::Short2: unit_bytes = 2; unit_count = 2; return true;
    case VertexType::Short4: unit_bytes = 2; unit_count = 4; return true;
    case VertexType::UByte4N: unit_bytes = 4; unit_count = 1; return true;
    case VertexType::Short2N: unit_bytes = 2; unit_count = 2; return true;
    case VertexType::Short4N: unit_bytes = 2; unit_count = 4; return true;
    case VertexType::UShort2N: unit_bytes = 2; unit_count = 2; return true;
    case VertexType::UShort4N: unit_bytes = 2; unit_count = 4; return true;
    case VertexType::UDec3: unit_bytes = 4; unit_count = 1; return true;
    case VertexType::Dec3N: unit_bytes = 4; unit_count = 1; return true;
    case VertexType::Float16_2: unit_bytes = 2; unit_count = 2; return true;
    case VertexType::Float16_4: unit_bytes = 2; unit_count = 4; return true;
    case VertexType::Count: break;
    }
    return false;
}

bool swap_vertex_payload(void* data, std::uint32_t vertex_count, std::uint32_t stride,
    const std::vector<DeclElement>& decl, std::uint16_t stream)
{
    if (data == nullptr || stride == 0)
        return false;

    SwapElement elements[kMaxSwapElements];
    std::size_t element_count = 0;
    for (const DeclElement& element : decl)
    {
        if (element.stream != stream)
            continue;
        if (element_count == kMaxSwapElements)
            return false;

        SwapElement& swap = elements[element_count];
        if (!vertex_element_units(element.type, swap.unit, swap.count))
            return false;
        swap.offset = element.offset;
        if (std::uint64_t(swap.offset) + std::uint64_t(swap.unit) * swap.count > stride)
            return false;
        ++element_count;
    }

    if (element_count == 0 || vertex_count == 0)
        return true;

    std::uint8_t* bytes = static_cast<std::uint8_t*>(data);
    for (std::uint32_t vertex = 0; vertex < vertex_count; ++vertex)
    {
        std::uint8_t* base = bytes + std::size_t(vertex) * stride;
        for (std::size_t i = 0; i < element_count; ++i)
        {
            std::uint8_t* at = base + elements[i].offset;
            for (std::uint32_t unit = 0; unit < elements[i].count; ++unit, at += elements[i].unit)
                swap_unit(at, elements[i].unit);
        }
    }
    return true;
}

void swap_index_payload(void* data, std::uint32_t index_count)
{
    if (data == nullptr)
        return;

    std::uint8_t* bytes = static_cast<std::uint8_t*>(data);
    for (std::uint32_t i = 0; i < index_count; ++i)
        swap_unit(bytes + std::size_t(i) * 2, 2);
}
} // namespace ps3geom
