/*
 * DDS header reader for the PS3 port.
 *
 * The level's textures live in gamedata's .db archives as .dds and .tga. A DDS
 * file starts with the 4-byte magic "DDS " and a 124-byte header, all
 * little-endian; the PPU is big-endian, so nothing here casts the file onto a
 * struct - every field is assembled from bytes, the same rule as ps3/geom.
 *
 * What this module answers is the question the texture budget depends on: which
 * pixel format the game's textures are in. The RSX samples DXT1/DXT3/DXT5
 * natively (GCM_TEXTURE_FORMAT_DXT1/_DXT23/_DXT45, rsx/gcm_sys.h:262-266 - there
 * is no "COMPRESSED_DXT1"), so if the archives are DXT there is no PPU decode
 * step and no uncompressed copy in memory at all - the compressed bytes go
 * straight to RSX memory.
 *
 * Deliberately free of xrCore and PSL1GHT so tools/dds-selftest.cpp can build
 * it with the host compiler and check it against synthetic headers.
 */

#ifndef PS3TEX_DDS_H
#define PS3TEX_DDS_H

#include <cstddef>
#include <cstdint>

namespace ps3tex
{
// Upper bounds accepted by parse_header() and the layout helpers. Callers that
// build a Header themselves are checked against the same limits, so every
// size/offset computation below stays inside 32-bit RSX offsets (largest cube
// map: 8192x8192 RGBA, 16 levels, 6 faces = ~3.22 GB < 4 GiB).
constexpr std::uint32_t kMaxDimension = 8192;
constexpr std::uint32_t kMaxMipCount = 16;

enum Format : std::uint8_t
{
    format_unknown = 0,
    format_dxt1, // BC1, 8 bytes per 4x4 block
    format_dxt3, // BC2, 16
    format_dxt5, // BC3, 16
    format_a8r8g8b8,
    format_x8r8g8b8,
    format_a8b8g8r8,
    format_x8b8g8r8,
    format_r5g6b5,
    format_a1r5g5b5,
    format_count
};

// One parsed header. Sizes are computed from the dimensions rather than taken
// from dwPitchOrLinearSize, which archivers write inconsistently for mipmapped
// surfaces.
struct Header
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mip_count = 1; // 1 when DDSD_MIPMAPCOUNT is not set
    std::uint32_t flags = 0;
    std::uint32_t fourcc = 0;      // as stored: 'D','X','T','1' read little-endian
    std::uint32_t pitch = 0;       // dwPitchOrLinearSize, for logging only
    std::uint32_t data_offset = 0; // first byte of pixel data (128)
    std::uint32_t caps = 0;        // dwCaps, for logging / validation
    std::uint32_t caps2 = 0;       // dwCaps2: DDSCAPS2_CUBEMAP and the face bits
    std::uint32_t face_count = 1;  // 1 for a 2D texture, 6 for a cube map
    bool cubemap = false;
    Format format = format_unknown;
};

// Bytes per 4x4 block for a DXT format, 0 otherwise.
std::uint32_t bytes_per_block(Format format);

bool is_compressed(Format format);

const char* format_name(Format format);

// Bytes of one face's mip level 0, and of every face's whole chain including
// level 0. For a compressed format this is the block count times the block
// size; for an uncompressed one it is width * height * bytes per pixel per
// level. A cube map has six faces (1,536 KiB for a 512x512 DXT1 sky), so
// mip_chain_bytes() is six times one face's chain; level0_bytes() stays per
// face, which is what the alpha-coverage check wants.
std::uint64_t level0_bytes(const Header& header);

std::uint64_t mip_chain_bytes(const Header& header);

// Validates and parses. On failure returns false and points `error` at a static
// reason string; `header` is left untouched. A file whose pixel format this
// module does not know is a failure (`format_unknown`).
bool parse_header(const std::uint8_t* data, std::size_t size, Header& header, const char** error);

// How much of a level's alpha is a cut-out. The demo needs this to decide
// whether a material is alpha-tested: a leaf card is mostly transparent texels,
// a bark or wall texture has none. Counts the texels whose alpha is below 0.5
// (`transparent`) and those in between (`partial`), for one level given as its
// tightly packed .dds payload - DXT1's 3-colour mode, DXT3's 4-bit alpha,
// DXT5's interpolated alpha, A8R8G8B8's alpha byte and A1R5G5B5's bit. Formats
// without alpha count as opaque. Returns false when the payload is too short.
struct AlphaCoverage
{
    std::uint32_t texels = 0;
    std::uint32_t transparent = 0; // alpha < 0.5
    std::uint32_t partial = 0;     // 0 < alpha < 1, i.e. a gradient
};
bool alpha_coverage(const Header& header, const std::uint8_t* level0, std::size_t size, AlphaCoverage& out);

} // namespace ps3tex

#endif // PS3TEX_DDS_H
