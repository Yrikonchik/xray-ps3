/*
 * PS3 link test for xrCore.
 *
 * Purpose: prove that the xrCore static library built for the PS3 links into a
 * real PSL1GHT executable - i.e. that the platform stubs (SDL2, LZO, pthread,
 * mmap emulation) supply every symbol xrCore needs at link time. It is not a
 * milestone 2 boot test yet: it only runs printf and GetTicks(), and does not
 * touch the filesystem or the .db archives.
 *
 * Note: "Common/Platform.hpp" has to come first - xr_types.h tests
 * XR_PLATFORM_* macros that Platform.hpp defines.
 *
 * Build target: ps3_xrcore_link_test (added by ps3/ps3-platform.cmake).
 */
#include "Common/Platform.hpp"

#include <cstdio>

#include "xrCore.h"     // XRCORE_API and friends
#include "_math.h"       // GetTicks()
#include "xrstring.h"    // xr_string

int main()
{
    xr_string text = "xrCore";
    text += " on PS3";
    text += " (link test)";

    const u32 ticks = CPU::GetTicks();

    std::printf("[ps3] %s\n", text.c_str());
    std::printf("[ps3] SDL_GetTicks() through xrCore: %u ms\n", ticks);
    std::printf("[ps3] link test finished\n");
    return 0;
}
