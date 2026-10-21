/*
 * PS3 link test for xrCore.
 *
 * Purpose: prove that the xrCore static library built for the PS3 links into a
 * real PSL1GHT executable and runs - the platform stubs (SDL2, LZO, pthread,
 * mmap emulation) supply every symbol, static initialisers run, and the
 * pthread-backed std::thread/std::mutex shims actually start a thread.
 *
 * It does not touch the filesystem beyond its own log file, and does not open
 * the .db archives.
 *
 * Output: every line goes to stdout (PS3 TTY / RPCS3 log) *and* to the first
 * writable file of kLogCandidates, because reading the TTY of a retail console
 * running HEN is awkward - with a file manager the result can just be copied.
 *
 * Note: "Common/Platform.hpp" has to come first - xr_types.h tests
 * XR_PLATFORM_* macros that Platform.hpp defines.
 *
 * Build target: ps3_xrcore_link_test (added by ps3/ps3-platform.cmake).
 */
#include "Common/Platform.hpp"

#include <cstdarg>
#include <cstdio>

#include <mutex>
#include <thread>

#include "xrCore.h"     // XRCORE_API and friends
#include "_math.h"      // CPU::GetTicks()
#include "xrstring.h"   // xr_string

namespace
{
/* On hardware the console is a retail SuperSlim with HEN, so /dev_hdd0/tmp is
 * the reliable place; the USB stick is a fallback. */
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_xrcore_link_test.log",
    "/dev_usb000/ps3_xrcore_link_test.log",
    "/dev_usb001/ps3_xrcore_link_test.log",
    "ps3_xrcore_link_test.log",
};

std::FILE* g_log = nullptr;
std::mutex g_mutex;
int g_counter = 0;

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
} // namespace

int main()
{
    open_log();

    xr_string text = "xrCore";
    text += " on PS3";
    text += " (link test)";

    emit("[ps3] %s\n", text.c_str());
    emit("[ps3] SDL_GetTicks() through xrCore: %u ms\n", CPU::GetTicks());

    /* Exercise the pthread-backed std::thread/std::mutex shims: if these are
     * wrong the console usually hangs or crashes right here. */
    const u32 before = CPU::GetTicks();
    std::thread worker([]
    {
        std::lock_guard<std::mutex> guard(g_mutex);
        g_counter = 42;
    });
    worker.join();
    const u32 elapsed = CPU::GetTicks() - before;

    emit("[ps3] std::thread ran, counter=%d, join took %u ms\n", g_counter, elapsed);
    /* %zu is NOT supported by the ppu newlib printf (it prints the literal
     * "zu"), so size_t is printed as unsigned long - LP64 on this target. */
    emit("[ps3] thread id (hash): %lu\n",
        static_cast<unsigned long>(std::hash<std::thread::id>{}(std::this_thread::get_id())));

    emit("[ps3] link test finished\n");

    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return 0;
}
