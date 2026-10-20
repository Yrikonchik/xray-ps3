#pragma once
#include <climits>
#include <cstddef>

// Compile-time platform checks. If any of these fire, the toolchain port is wrong.
static_assert(__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__, "PPU must be big-endian");
static_assert(sizeof(void*) == 8, "PPU pointers are 64-bit");
static_assert(sizeof(long) == 8, "PPU LP64");
static_assert(sizeof(wchar_t) == 4, "PPU wchar_t is 4 bytes");
static_assert(CHAR_BIT == 8, "8-bit bytes");

struct SmokePoint
{
    int x = 0;
    int y = 0;
    int sum() const { return x + y; }
};

int smoke_sum(int a, int b);
