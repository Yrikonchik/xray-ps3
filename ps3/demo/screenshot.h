/*
 * Optional debug screenshots for the PS3 demo (step 51).
 *
 * The demo normally builds without any screenshot code. When configured with
 * -DXRAY_PS3_SCREENSHOTS=ON, it can save its current X8R8G8B8 framebuffer as an
 * uncompressed RGB PNG next to its log file on the PS3.
 *
 * This module is free of PSL1GHT and Cg so the same encoder and trigger parser
 * can be built and checked on the host (tools/screenshot-selftest.cpp).
 */
#ifndef PS3_DEMO_SCREENSHOT_H
#define PS3_DEMO_SCREENSHOT_H

#include <cstddef>
#include <cstdint>

namespace ps3shot
{
constexpr std::size_t kMaxTriggers = 8;
constexpr std::size_t kTagBytes = 32;

enum class TriggerType : std::uint8_t
{
    frame = 0,
    time,
    degree
};

struct Trigger
{
    TriggerType type = TriggerType::frame;
    double value = 0.0;
    bool fired = false;
    char tag[kTagBytes] = {};
};

// Parses a comma-separated list of "frame:N", "time:seconds", and
// "degree:degrees" triggers. Returns the number parsed, or 0 on error.
std::size_t parse_triggers(const char* text, Trigger* out, std::size_t max, const char** error);

// True once when the trigger condition is met; marks the trigger fired.
bool check_trigger(Trigger& trigger, std::uint64_t frame, double seconds, double angle_degrees);

// Writes 32-bit X8R8G8B8 pixels (native word 0xAARRGGBB, as the PS3
// framebuffer readback sees them) as an uncompressed RGB PNG.
bool write_png(const char* path, const std::uint32_t* pixels, std::uint32_t width, std::uint32_t height,
    std::uint32_t stride_pixels, std::size_t* bytes_written, const char** error);
} // namespace ps3shot

#endif // PS3_DEMO_SCREENSHOT_H
