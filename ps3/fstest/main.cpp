/*
 * PS3 filesystem bring-up test (milestone 4a).
 *
 * Purpose: prove that xrCore's CLocatorAPI works on the PS3 against a real
 * directory - xrCore::Initialize() -> CLocatorAPI::_initialize() ->
 * setup_fs_path()/setup_fs_ltx(), the fsgame.ltx parse, the recursive scan
 * (glob on POSIX) and r_open()/w_open()/file_list_open() on top of it.
 *
 * It builds its own tree, so nothing has to be copied to the console:
 *   /dev_hdd0/tmp/xrtest/fsgame.ltx             (copy of openxray/res/fsgame.ltx)
 *   /dev_hdd0/tmp/xrtest/gamedata/hello.txt
 *   /dev_hdd0/tmp/xrtest/_appdata_/logs/        (the engine's own log)
 *
 * The test also probes the console before touching xrCore: cwd,
 * SDL_GetBasePath(), stat() of /app_home and /dev_hdd0, write access and
 * short directory listings. That output decides the permanent layout, because
 * setup_fs_path() defaults $fs_root$ to XR_PS3_APP_HOME ("/app_home").
 *
 * Everything is logged before it is attempted, so if the console hangs or
 * crashes the last line still says where. Output goes to stdout and to the
 * first writable of kLogCandidates.
 *
 * Note: "Common/Platform.hpp" has to come first - xr_types.h tests
 * XR_PLATFORM_* macros that Platform.hpp defines.
 *
 * Build target: ps3_fs_test (added by ps3/ps3-platform.cmake).
 */
#include "Common/Platform.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include "xrCore.h"
#include "LocatorAPI.h"
#include "FS.h"
#include "Compression/rt_compressor.h"
#include "ps3_memory_info.h"

/* Defined in xrCore/log.cpp, but upstream never declared it in a header. */
extern pcstr log_name();

namespace
{
/* Same reasoning as the link test: /dev_hdd0/tmp is the reliable writable
 * place on a retail console with HEN, the USB stick is a fallback. */
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_fstest.log",
    "/dev_usb000/ps3_fstest.log",
    "/dev_usb001/ps3_fstest.log",
    "ps3_fstest.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kGameDataDir = "/dev_hdd0/tmp/xrtest/gamedata";
const char* const kAppDataDir = "/dev_hdd0/tmp/xrtest/_appdata_";
const char* const kLogsDir = "/dev_hdd0/tmp/xrtest/_appdata_/logs";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kHelloName = "hello.txt";
const char* const kHelloText = "hello from xrCore on the PS3\n";
const char* const kWrittenName = "written.txt";
const char* const kWrittenText = "written through xrCore\n";

/* Verbatim copy of openxray/res/fsgame.ltx: the locator needs a real one and
 * the test must not depend on anything outside the executable. */
const char* const kFsGameLtx = R"(;abbreviation           = recurs|notif|  root|                  add|        ext|            description
$app_data_root$         = true|  false| $fs_root$|            _appdata_\
$arch_dir$              = false| false| $fs_root$
$game_arch_mp$          = false| false| $fs_root$|            mp\
$arch_dir_levels$       = false| false| $fs_root$|            levels\
$arch_dir_resources$    = false| false| $fs_root$|            resources\
$arch_dir_localization$ = false| false| $fs_root$|            localization\
$arch_dir_patches$      = false| true|  $fs_root$|            patches\
$game_data$             = false| true|  $fs_root$|            gamedata\
$game_ai$               = true|  false| $game_data$|          ai\
$game_spawn$            = true|  false| $game_data$|          spawns\
$game_levels$           = true|  false| $game_data$|          levels\
$game_meshes$           = true|  true|  $game_data$|          meshes\|       *.ogf;*.omf|   Game Object files
$game_anims$            = true|  true|  $game_data$|          anims\|        *.anm;*.anms|  Animation files
$game_dm$               = true|  true|  $game_data$|          meshes\|       *.dm|          Detail Model files
$game_shaders$          = true|  true|  $game_data$|          shaders\
$game_sounds$           = true|  true|  $game_data$|          sounds\
$game_textures$         = true|  true|  $game_data$|          textures\
$game_config$           = true|  false| $game_data$|          configs\
$game_weathers$         = true|  false| $game_config$|        environment\weathers
$game_weather_effects$  = true|  false| $game_config$|        environment\weather_effects
$textures$              = true|  true|  $game_data$|          textures\
$level$                 = false| false| $game_levels$
$game_scripts$          = true|  false| $game_data$|          scripts\|      *.script|      Game script files
$logs$                  = true|  false| $app_data_root$|      logs\
$screenshots$           = true|  false| $app_data_root$|      screenshots\
$game_saves$            = true|  false| $app_data_root$|      savedgames\
$downloads$             = false| false| $app_data_root$
)";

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

/* Prints LV2 user memory (syscall 352 through ps3GetUserMemorySize). Also
 * proves on hardware that the struct layout assumed there is the right one:
 * total must be a plausible console value (~200 MiB), not 0 or garbage. */
void report_memory(const char* when)
{
    size_t total = 0;
    size_t available = 0;
    if (ps3GetUserMemorySize(&total, &available) != 0)
    {
        emit("[ps3] user memory (%s): query failed\n", when);
        return;
    }

    const unsigned long mib = 1024ul * 1024ul;
    emit("[ps3] user memory (%s): total %lu MiB, available %lu MiB, used %lu MiB\n",
        when, (unsigned long)(total / mib), (unsigned long)(available / mib),
        (unsigned long)((total - available) / mib));
}

bool ensure_dir(const char* path)
{
    if (mkdir(path, 0777) == 0)
        return true;
    return errno == EEXIST;
}

bool write_text_file(const char* path, const char* text)
{
    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr)
        return false;

    const size_t length = std::strlen(text);
    const bool ok = std::fwrite(text, 1, length, file) == length;
    std::fclose(file);
    return ok;
}

void probe_path(const char* path)
{
    struct stat info;
    if (stat(path, &info) != 0)
    {
        emit("[ps3] stat(%s): missing (errno %d)\n", path, errno);
        return;
    }

    emit("[ps3] stat(%s): %s, %ld bytes\n", path,
        S_ISDIR(info.st_mode) ? "dir" : "file", static_cast<long>(info.st_size));
}

void list_dir(const char* path, int max_entries)
{
    DIR* directory = opendir(path);
    if (directory == nullptr)
    {
        emit("[ps3] opendir(%s): failed (errno %d)\n", path, errno);
        return;
    }

    emit("[ps3] opendir(%s):", path);
    int count = 0;
    while (const dirent* entry = readdir(directory))
    {
        if (++count > max_entries)
        {
            emit(" ...");
            break;
        }
        emit(" %s", entry->d_name);
    }
    emit("\n");

    closedir(directory);
}

/* Internal xrCore paths use '\\' as the delimiter (FSMacros.hpp _DELIMITER);
 * the POSIX syscalls need '/'. */
void to_posix_path(pcstr source, pstr destination, size_t size)
{
    size_t i = 0;
    for (; source[i] != 0 && (i + 1) < size; ++i)
        destination[i] = source[i] == '\\' ? '/' : source[i];
    destination[i] = 0;
}

bool read_back(pcstr initial, pcstr name, const char* expected)
{
    IReader* reader = FS.r_open(initial, name);
    if (reader == nullptr)
    {
        emit("[ps3] r_open(%s, %s): FAILED\n", initial, name);
        return false;
    }

    char text[128] = { 0 };
    const size_t length = reader->length();
    const size_t to_copy = length < sizeof(text) - 1 ? length : sizeof(text) - 1;
    reader->r(text, to_copy);
    FS.r_close(reader);

    const size_t expected_length = std::strlen(expected);
    const bool same = length == expected_length && std::memcmp(text, expected, length) == 0;
    emit("[ps3] r_open(%s, %s): %lu bytes, content %s\n", initial, name,
        static_cast<unsigned long>(length), same ? "matches" : "DIFFERS");
    return same;
}

void list_alias(pcstr alias)
{
    xr_vector<pstr>* entries = FS.file_list_open(alias, FS_ListFiles);
    if (entries == nullptr)
    {
        emit("[ps3] file_list_open(%s): FAILED\n", alias);
        return;
    }

    emit("[ps3] file_list_open(%s): %lu entries", alias, static_cast<unsigned long>(entries->size()));
    int shown = 0;
    for (pstr name : *entries)
    {
        if (++shown > 24)
        {
            emit(" ...");
            break;
        }
        emit(" %s", name);
    }
    emit("\n");
    FS.file_list_close(entries);
}

/* Read one file back through the locator. When the archives are parsed, the
 * list under $game_data$ contains the archive's own entries, so this proves
 * the container, its file table and the LZO/LzHuf decompression all work. A
 * .ltx is preferred because configs are small - file_from_archive maps a
 * window around the entry and the PS3 mmap stub refuses anything above
 * 32 MiB. */
void read_one_from_alias(pcstr alias)
{
    xr_vector<pstr>* entries = FS.file_list_open(alias, FS_ListFiles);
    if (entries == nullptr)
    {
        emit("[ps3] archive read(%s): file_list_open FAILED\n", alias);
        return;
    }

    pcstr chosen = nullptr;
    for (pstr name : *entries)
    {
        const size_t length = xr_strlen(name);
        if (length > 4 && 0 == xr_stricmp(name + length - 4, ".ltx"))
        {
            chosen = name;
            break;
        }
    }
    if (chosen == nullptr && !entries->empty())
        chosen = (*entries)[0];

    if (chosen == nullptr)
    {
        emit("[ps3] archive read(%s): nothing to read\n", alias);
        FS.file_list_close(entries);
        return;
    }

    IReader* reader = FS.r_open(alias, chosen);
    if (reader == nullptr)
    {
        emit("[ps3] archive read(%s, %s): r_open FAILED\n", alias, chosen);
    }
    else
    {
        char head[32] = { 0 };
        const size_t length = reader->length();
        const size_t to_copy = length < sizeof(head) ? length : sizeof(head);
        reader->r(head, to_copy);

        emit("[ps3] archive read(%s, %s): %lu bytes, first bytes:", alias, chosen,
            static_cast<unsigned long>(length));
        for (size_t i = 0; i < to_copy; ++i)
        {
            const unsigned char c = static_cast<unsigned char>(head[i]);
            if (c >= 32 && c < 127)
                emit("%c", c);
            else
                emit("\\x%02x", c);
        }
        emit("\n");
        FS.r_close(reader);
    }

    FS.file_list_close(entries);
}

/* Sizes of the level files, straight from the archive file table (nothing is
 * decompressed). This is the input for the milestone-5 / demo memory budget:
 * level.geom is the visual geometry, level is the header (sectors, portals,
 * object table) and level.geomx/level.cform etc. are the rest of the level. */
void report_level_sizes()
{
    const char* const masks[] = { "*level.geom", "*level" };

    for (const char* mask : masks)
    {
        FS_FileSet files;
        FS.file_list(files, "$game_levels$", FS_ListFiles, mask);

        unsigned long total = 0;
        unsigned long biggest = 0;
        for (const FS_File& f : files)
        {
            const unsigned long size = static_cast<unsigned long>(f.size);
            total += size;
            if (size > biggest)
                biggest = size;
        }

        emit("[ps3] levels %s: %lu files, %lu bytes total, biggest %lu\n", mask,
            static_cast<unsigned long>(files.size()), total, biggest);

        int shown = 0;
        for (const FS_File& f : files)
        {
            if (++shown > 40)
            {
                emit(" ...");
                break;
            }
            emit(" %s=%ld", f.name.c_str(), f.size);
        }
        emit("\n");
    }
}

/* Savegame writing goes through rtc_compress()/rtc_decompress(), which is
 * lzo1x_1_compress()/lzo1x_decompress() with the engine's buffer sizing. The
 * PS3 compressor is verified against real liblzo2 on the host by
 * tools/lzo-selftest.c; this checks the same code on the real PPU, including
 * the lazily allocated work memory. */
void report_compression()
{
    char src[4096];
    for (size_t i = 0; i < sizeof src; ++i)
        src[i] = static_cast<char>("savegame"[i % 8]);

    const u32 cap = rtc_csize(static_cast<u32>(sizeof src));
    xr_vector<char> packed(cap);
    xr_vector<char> unpacked(sizeof src);

    const size_t packed_len = rtc_compress(packed.data(), cap, src, sizeof src);
    const size_t back_len = rtc_decompress(unpacked.data(), unpacked.size(), packed.data(), packed_len);
    const bool same = back_len == sizeof src && std::memcmp(unpacked.data(), src, sizeof src) == 0;

    emit("[ps3] lzo round trip: %lu -> %lu bytes (capacity %lu), %s\n",
        static_cast<unsigned long>(sizeof src), static_cast<unsigned long>(packed_len),
        static_cast<unsigned long>(cap), same ? "matches" : "DIFFERS");
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] fs test starting\n");

    /* --- what the console looks like ------------------------------------ */
    char cwd[512] = { 0 };
    if (getcwd(cwd, sizeof cwd) != nullptr)
        emit("[ps3] cwd: %s\n", cwd);
    else
        emit("[ps3] getcwd failed (errno %d)\n", errno);

    char* base_path = SDL_GetBasePath();
    emit("[ps3] SDL_GetBasePath: %s\n", base_path != nullptr ? base_path : "(null)");
    SDL_free(base_path);

    probe_path("/app_home");
    probe_path("/dev_hdd0");
    probe_path("/dev_bdvd");
    emit("[ps3] access(/dev_hdd0, W_OK): %d (0 = writable)\n", access("/dev_hdd0", W_OK));
    list_dir("/app_home", 16);
    list_dir("/dev_hdd0", 16);

    /* /app_home listed the .pkg files on the first run, not the application's
     * USRDIR, so find out what the loader actually mounts there. */
    probe_path("/app_home/USRDIR");
    probe_path("/app_home/USRDIR/EBOOT.BIN");
    probe_path("/app_home/EBOOT.BIN");
    probe_path("/dev_hdd0/game");
    list_dir("/dev_hdd0/game", 8);
    list_dir("/dev_hdd0/packages", 8);

    /* Whatever the user copied here (game archives) shows up in the scan
     * below; list it first so the log says what was there. */
    list_dir(kRoot, 24);

    /* --- test tree ------------------------------------------------------- */
    const bool dirs_ok = ensure_dir(kRoot) && ensure_dir(kGameDataDir) &&
        ensure_dir(kAppDataDir) && ensure_dir(kLogsDir);
    emit("[ps3] test tree under %s: %s\n", kRoot, dirs_ok ? "ok" : "FAILED");

    const bool ltx_ok = write_text_file(kFsLtx, kFsGameLtx);
    const bool hello_ok = write_text_file("/dev_hdd0/tmp/xrtest/gamedata/hello.txt", kHelloText);
    emit("[ps3] wrote fsgame.ltx: %s, gamedata/%s: %s\n", ltx_ok ? "ok" : "FAILED",
        kHelloName, hello_ok ? "ok" : "FAILED");

    if (!dirs_ok || !ltx_ok || !hello_ok)
    {
        emit("[ps3] fs test ABORTED before xrCore\n");
        if (g_log != nullptr)
            std::fclose(g_log);
        return 1;
    }

    /* --- xrCore bring-up ------------------------------------------------- */
    report_memory("before init");
    emit("[ps3] Core.Initialize(%s)\n", kCmdLine);
    Core.Initialize("xrFS test", kCmdLine, true, kFsLtx, false);
    emit("[ps3] Core.Initialize returned\n");
    report_memory("after init");

    FS_Path* root = FS.get_path("$fs_root$");
    emit("[ps3] $fs_root$ = %s\n", root != nullptr ? root->m_Path : "(missing)");

    /* --- reads through the locator --------------------------------------- */
    read_back("$game_data$", kHelloName, kHelloText);

    /* --- writes through the locator -------------------------------------- */
    IWriter* writer = FS.w_open("$app_data_root$", kWrittenName);
    if (writer == nullptr)
    {
        emit("[ps3] w_open($app_data_root$, %s): FAILED\n", kWrittenName);
    }
    else
    {
        writer->w_printf("%s", kWrittenText);
        FS.w_close(writer);
        emit("[ps3] w_open/w_close($app_data_root$, %s): ok\n", kWrittenName);
        read_back("$app_data_root$", kWrittenName, kWrittenText);
    }

    /* --- directory listing through the locator --------------------------- */
    list_alias("$game_data$");
    /* Everything the scan registered at the root, archives included: this is
     * where the user's gamedata.db* files must show up. */
    list_alias("$fs_root$");
    /* And one file read back out of the archive, if the archives parsed. */
    read_one_from_alias("$game_data$");
    /* Level file sizes, for the milestone-5 / demo memory budget. */
    report_level_sizes();
    /* Compression: the savegame path (lzo1x_1_compress on the real PPU). */
    report_compression();

    /* --- the engine's own log file --------------------------------------- */
    pcstr engine_log = log_name();
    if (engine_log != nullptr && engine_log[0] != 0)
    {
        string_path posix_log;
        to_posix_path(engine_log, posix_log, sizeof posix_log);
        emit("[ps3] engine log: %s\n", posix_log);
        probe_path(posix_log);
    }

    /* --- teardown -------------------------------------------------------- */
    emit("[ps3] Core._destroy()\n");
    Core._destroy();
    emit("[ps3] Core._destroy returned\n");

    emit("[ps3] fs test finished\n");

    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return 0;
}
