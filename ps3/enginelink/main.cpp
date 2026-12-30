/*
 * PS3 link smoke test for xrEngine.
 *
 * Purpose: prove that the full xrEngine + xrScriptEngine static libraries link
 * into a PSL1GHT executable with the PS3 platform stub set (SDL2, LZO, Lua C
 * API stub, luabind, xrLuaFix, ImGui core, Theora/Ogg/Vorbis portlibs) and
 * that a couple of real engine objects run. The build target uses
 * --whole-archive so every engine object is resolved, not just the ones the
 * smoke program happens to reference.
 *
 * Output: stdout (PS3 TTY / RPCS3 log) and the first writable log candidate.
 *
 * Build target: ps3_engine_link_test (added by ps3/ps3-platform.cmake).
 */
#include "stdafx.h"
#include "perlin.h"

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
}

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_engine_link_test.log",
    "/dev_usb000/ps3_engine_link_test.log",
    "/dev_usb001/ps3_engine_link_test.log",
    "ps3_engine_link_test.log",
};

std::FILE* g_log = nullptr;

void emit(const char* format, ...)
{
    char buffer[512];

    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    std::printf("%s", buffer);
    std::fflush(stdout);

    if (g_log != nullptr)
    {
        std::fputs(buffer, g_log);
        std::fflush(g_log);
    }
}

void open_log()
{
    for (const char* path : kLogCandidates)
    {
        g_log = std::fopen(path, "w");
        if (g_log != nullptr)
        {
            emit("[ps3] log file: %s\n", path);
            return;
        }
    }
}

bool finite_in_range(float value, float limit)
{
    return std::isfinite(value) && value >= -limit && value <= limit;
}
} // namespace

int main()
{
    open_log();

    emit("[ps3] xrEngine link test\n");

    /* Real xrEngine object code (perlin.cpp) compiled for the PPU. */
    CPerlinNoise1D noise1(1234);
    const float value1 = noise1.Get(0.5f);

    CPerlinNoise2D noise2(1234);
    const float value2 = noise2.Get(0.5f, 0.25f);

    CPerlinNoise3D noise3(1234);
    const float value3 = noise3.Get(0.5f, 0.25f, 0.75f);

    const bool noiseOk = finite_in_range(value1, 2.0f) && finite_in_range(value2, 4.0f) &&
                         finite_in_range(value3, 6.0f);
    emit("[ps3] perlin 1D=%.4f 2D=%.4f 3D=%.4f -> %s\n",
        value1, value2, value3, noiseOk ? "ok" : "FAILED");

    /* Engine event dispatcher: the global CEngine must have constructed and
     * an empty event queue must be safe to pump. */
    Engine.OnFrame();
    emit("[ps3] Engine.OnFrame() ok\n");

    /* PS3-STUB Lua C API: state creation and stack bookkeeping are safe, and
     * loading a chunk fails cleanly with LUA_ERRSYNTAX (no interpreter yet). */
    lua_State* L = luaL_newstate();
    bool luaOk = L != nullptr;
    if (L != nullptr)
    {
        lua_pushstring(L, "ps3");
        lua_gettop(L);
        const int loaded = luaL_loadstring(L, "return 1");
        luaOk = luaOk && lua_gettop(L) >= 1 && loaded == LUA_ERRSYNTAX;
        lua_close(L);
    }
    emit("[ps3] lua stub -> %s\n", luaOk ? "ok" : "FAILED");

    emit("[ps3] engine link test finished: %s\n", (noiseOk && luaOk) ? "PASS" : "FAIL");

    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return (noiseOk && luaOk) ? 0 : 1;
}
