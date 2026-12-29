/*
 * Shared option/seed handling for the host mutation fuzz harnesses
 * (tools/geom-fuzz.cpp and tools/tex-fuzz.cpp).
 *
 * By default each run picks a fresh 64-bit seed from std::random_device, the
 * high-resolution clock, wall time and CI identifiers (when present), prints it
 * at startup and completion, and uses it to initialize the PRNG. A failing run
 * is therefore reproducible with `--seed N` (decimal or 0x-prefixed hex) or
 * explicitly re-randomized with `--seed=random`.
 */

#ifndef XRAY_PS3_FUZZ_OPTIONS_H
#define XRAY_PS3_FUZZ_OPTIONS_H

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>
#include <string>

#include <sys/stat.h>

namespace fuzzopts
{
struct Options
{
    std::uint32_t iterations = 20000;
    std::uint64_t seed = 0;
    std::string dump_corpus;
};

inline std::uint64_t mix64(std::uint64_t value)
{
    value += 0x9E3779B97F4A7C15ull;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
    return value ^ (value >> 31);
}

inline std::uint64_t hash_text(const char* text)
{
    std::uint64_t hash = 0xCBF29CE484222325ull;
    for (; text != nullptr && *text != '\0'; ++text)
    {
        hash ^= static_cast<std::uint8_t>(*text);
        hash *= 0x100000001B3ull;
    }
    return hash;
}

inline std::uint64_t fresh_seed()
{
    std::uint64_t seed = 0;
    try
    {
        std::random_device device;
        seed ^= mix64((static_cast<std::uint64_t>(device()) << 32) ^ device());
    }
    catch (...)
    {
    }
    seed ^= mix64(static_cast<std::uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    seed ^= mix64(static_cast<std::uint64_t>(std::time(nullptr)));

    /* Hash CI run identifiers so two runs with the same clock/random_device
     * entropy in a sandbox still get different inputs. */
    static const char* const kCiVariables[] = {
        "GITHUB_RUN_ID", "GITHUB_RUN_ATTEMPT", "CI", "BUILDKITE_BUILD_ID", "GITLAB_CI",
    };
    for (const char* name : kCiVariables)
    {
        const char* const value = std::getenv(name);
        if (value != nullptr)
            seed ^= mix64(hash_text(name) ^ mix64(hash_text(value)));
    }

    return seed == 0 ? 0x243F6A8885A308D3ull : seed;
}

/* xorshift64 must not start from zero; derive the state from the user seed so
 * every logged seed (including 0) has a deterministic, non-degenerate stream. */
inline std::uint64_t prng_state_from_seed(std::uint64_t seed)
{
    std::uint64_t state = mix64(seed);
    return state == 0 ? 0x9E3779B97F4A7C15ull : state;
}

inline bool parse_unsigned(const char* text, std::uint64_t& out)
{
    if (text == nullptr || *text == '\0' || *text == '-' || *text == ' ' || *text == '\t')
        return false;
    errno = 0;
    char* end = nullptr;
    const int base = text[0] == '0' && (text[1] == 'x' || text[1] == 'X') ? 16 : 10;
    const unsigned long long value = std::strtoull(text, &end, base);
    if (errno != 0 || end == text || *end != '\0')
        return false;
    out = static_cast<std::uint64_t>(value);
    return true;
}

inline void print_usage(const char* tool)
{
    std::fprintf(stderr,
        "usage: %s [--iterations N] [--seed N|--seed random] [--dump-corpus DIR]\n", tool);
}

inline void print_seed(const char* tool, const Options& options, const char* suffix)
{
    std::printf("%s fuzz: seed %llu, %u iterations%s\n", tool,
        static_cast<unsigned long long>(options.seed), static_cast<unsigned int>(options.iterations),
        suffix);
    std::fflush(stdout);
}

inline bool parse_options(int argc, char** argv, const char* tool, Options& options)
{
    bool seed_given = false;
    for (int i = 1; i < argc; ++i)
    {
        const char* const arg = argv[i];
        const char* value = nullptr;
        bool is_seed = false;
        bool is_iterations = false;
        bool is_dump_corpus = false;

        if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0)
        {
            print_usage(tool);
            return false;
        }
        else if (std::strcmp(arg, "--seed") == 0 && i + 1 < argc)
        {
            value = argv[++i];
            is_seed = true;
        }
        else if (std::strncmp(arg, "--seed=", 7) == 0)
        {
            value = arg + 7;
            is_seed = true;
        }
        else if (std::strcmp(arg, "--iterations") == 0 && i + 1 < argc)
        {
            value = argv[++i];
            is_iterations = true;
        }
        else if (std::strncmp(arg, "--iterations=", 13) == 0)
        {
            value = arg + 13;
            is_iterations = true;
        }
        else if (std::strcmp(arg, "--dump-corpus") == 0 && i + 1 < argc)
        {
            value = argv[++i];
            is_dump_corpus = true;
        }
        else if (std::strncmp(arg, "--dump-corpus=", 14) == 0)
        {
            value = arg + 14;
            is_dump_corpus = true;
        }

        if (value == nullptr)
        {
            print_usage(tool);
            return false;
        }
        if (is_seed)
        {
            if (std::strcmp(value, "random") == 0)
            {
                options.seed = fresh_seed();
            }
            else if (!parse_unsigned(value, options.seed))
            {
                std::fprintf(stderr, "%s: invalid --seed value '%s'\n", tool, value);
                return false;
            }
            seed_given = true;
        }
        else if (is_iterations)
        {
            std::uint64_t parsed = 0;
            if (!parse_unsigned(value, parsed) || parsed > UINT32_MAX)
            {
                std::fprintf(stderr, "%s: invalid --iterations value '%s'\n", tool, value);
                return false;
            }
            options.iterations = static_cast<std::uint32_t>(parsed);
        }
        else if (is_dump_corpus)
        {
            if (*value == '\0')
            {
                std::fprintf(stderr, "%s: empty --dump-corpus directory\n", tool);
                return false;
            }
            options.dump_corpus = value;
        }
    }

    if (!seed_given)
        options.seed = fresh_seed();
    return true;
}

inline bool ensure_directory(const char* path)
{
    if (mkdir(path, 0777) == 0)
        return true;
    return errno == EEXIST;
}

inline bool write_file(const std::string& path, const void* data, std::size_t size)
{
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr)
        return false;
    const bool ok = size == 0 || std::fwrite(data, 1, size, file) == size;
    std::fclose(file);
    return ok;
}
} // namespace fuzzopts

#endif // XRAY_PS3_FUZZ_OPTIONS_H
