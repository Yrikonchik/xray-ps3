/*
 * Host-side self-test for ps3/lzo/src/lzo1x_decompress.c and
 * ps3/lzo/src/lzo1x_compress.c.
 *
 * Both files are written from the LZO1X stream format, so they have to be
 * checked against the real thing, in both directions:
 *   - liblzo2 compresses (lzo1x_1_compress, lzo1x_999_compress), our
 *     decompressor decompresses, the bytes are compared;
 *   - our compressor compresses, liblzo2's lzo1x_decompress_safe decompresses,
 *     the bytes are compared (also with a null work memory, which is the
 *     literals-only fallback).
 * It also feeds truncated streams and too-small output buffers, which must
 * fail with an error code rather than write out of bounds (run it under
 * -fsanitize=address to prove that).
 *
 * Build (liblzo2.so.2 is present on the host, no -devel package needed; the
 * reference prototypes are declared by hand because the host lib uses
 * unsigned long for lzo_uint while our PS3 header uses unsigned int). The
 * PS3 source files are compiled separately with their public entry points
 * renamed to ps3_* so they do not collide with liblzo2's symbols:
 *
 *   cc -O2 -Wall -Wextra -Ips3/lzo/include \
 *      -Dlzo1x_decompress=ps3_lzo1x_decompress \
 *      -Dlzo1x_decompress_dict_safe=ps3_lzo1x_decompress_dict_safe \
 *      -c ps3/lzo/src/lzo1x_decompress.c -o /tmp/lzo-decompress.o
 *   cc -O2 -Wall -Wextra -Ips3/lzo/include \
 *      -Dlzo1x_1_compress=ps3_lzo1x_1_compress \
 *      -Dlzo1x_999_compress=ps3_lzo1x_999_compress \
 *      -Dlzo1x_999_compress_dict=ps3_lzo1x_999_compress_dict \
 *      -c ps3/lzo/src/lzo1x_compress.c -o /tmp/lzo-compress.o
 *   cc -O2 -Wall -Wextra tools/lzo-selftest.c /tmp/lzo-decompress.o \
 *      /tmp/lzo-compress.o -Wl,-l:liblzo2.so.2 -o /tmp/opencode/lzo-selftest
 *   /tmp/opencode/lzo-selftest
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Our implementations (PS3 header types: lzo_uint is unsigned int). Declared
 * by hand instead of including the PS3 header, whose compress prototypes use
 * unsigned int and would clash with the host liblzo2 ones below. */
extern int ps3_lzo1x_decompress(const unsigned char* src, unsigned int src_len,
                                unsigned char* dst, unsigned int* dst_len, void* wrkmem);
extern int ps3_lzo1x_1_compress(const unsigned char* src, unsigned int src_len,
                                unsigned char* dst, unsigned int* dst_len, void* wrkmem);
extern int ps3_lzo1x_999_compress(const unsigned char* src, unsigned int src_len,
                                  unsigned char* dst, unsigned int* dst_len, void* wrkmem);
extern int ps3_lzo1x_999_compress_dict(const unsigned char* src, unsigned int src_len,
                                       unsigned char* dst, unsigned int* dst_len, void* wrkmem,
                                       const unsigned char* dict, unsigned int dict_len);
extern int ps3_lzo1x_decompress_dict_safe(const unsigned char* src, unsigned int src_len,
                                          unsigned char* dst, unsigned int* dst_len, void* wrkmem,
                                          const unsigned char* dict, unsigned int dict_len);

/* Reference implementation (host liblzo2, LP64 types). */
extern int lzo1x_1_compress(const unsigned char* src, unsigned long src_len,
                            unsigned char* dst, unsigned long* dst_len, void* wrkmem);
extern int lzo1x_999_compress(const unsigned char* src, unsigned long src_len,
                              unsigned char* dst, unsigned long* dst_len, void* wrkmem);
extern int lzo1x_999_compress_dict(const unsigned char* src, unsigned long src_len,
                                   unsigned char* dst, unsigned long* dst_len, void* wrkmem,
                                   const unsigned char* dict, unsigned long dict_len);
extern int lzo1x_decompress_safe(const unsigned char* src, unsigned long src_len,
                                 unsigned char* dst, unsigned long* dst_len, void* wrkmem);
extern int lzo1x_decompress_dict_safe(const unsigned char* src, unsigned long src_len,
                                      unsigned char* dst, unsigned long* dst_len, void* wrkmem,
                                      const unsigned char* dict, unsigned long dict_len);

#define LZO_E_OK 0

/* Same names/types as the PS3 side, so the test body reads like the engine's
 * call site. */
typedef unsigned int lzo_uint;
#define lzo1x_decompress ps3_lzo1x_decompress

static unsigned long g_rng = 0x9e3779b97f4a7c15UL;

static unsigned long rng_next(void)
{
    g_rng = g_rng * 6364136223846793005UL + 1442695040888963407UL;
    return g_rng >> 33;
}

static void fill_zeros(unsigned char* p, size_t n)
{
    memset(p, 0, n);
}

static void fill_random(unsigned char* p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        p[i] = (unsigned char)rng_next();
}

static void fill_repeat(unsigned char* p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        p[i] = (unsigned char)"ABCD"[i % 4];
}

static void fill_text(unsigned char* p, size_t n)
{
    static const char text[] = "the quick brown fox jumps over the lazy dog. ";
    for (size_t i = 0; i < n; ++i)
        p[i] = (unsigned char)text[i % (sizeof(text) - 1)];
}

/* Random bytes with runs and with repeats of earlier data at short distances,
 * which is what exercises the 1-byte, 2-byte and 3-byte offset encodings. */
static void fill_mixed(unsigned char* p, size_t n)
{
    size_t i = 0;
    while (i < n)
    {
        const unsigned long r = rng_next() % 100;
        if (r < 40 && i > 0)
        {
            const size_t max_dist = i < 400 ? i : 400;
            const size_t dist = 1 + (size_t)(rng_next() % max_dist);
            size_t len = 1 + (size_t)(rng_next() % 60);
            while (len-- != 0 && i < n)
                p[i] = p[i - dist], ++i;
        }
        else if (r < 70)
        {
            size_t len = 1 + (size_t)(rng_next() % 20);
            while (len-- != 0 && i < n)
                p[i++] = (unsigned char)rng_next();
        }
        else
        {
            size_t len = 1 + (size_t)(rng_next() % 300);
            const unsigned char c = (unsigned char)rng_next();
            while (len-- != 0 && i < n)
                p[i++] = c;
        }
    }
}

static int g_failures;
static int g_cases;

static void fail(const char* what, const char* pattern, size_t size, const char* detail)
{
    ++g_failures;
    printf("FAIL %-28s pattern=%-7s size=%-8lu %s\n", what, pattern,
        (unsigned long)size, detail);
}

/* Compress with the reference, decompress with ours, compare. */
static void roundtrip(const char* pattern, const unsigned char* data, size_t size,
                      void* wrkmem, int use_999)
{
    const size_t cap = size + size / 16 + 64 + 3;
    unsigned char* compressed = (unsigned char*)malloc(cap);
    unsigned char* out = (unsigned char*)malloc(size);
    if (!compressed || !out)
    {
        printf("FAIL out of memory\n");
        ++g_failures;
        free(compressed);
        free(out);
        return;
    }

    unsigned long clen = (unsigned long)cap;
    const int rc = use_999
        ? lzo1x_999_compress(data, (unsigned long)size, compressed, &clen, wrkmem)
        : lzo1x_1_compress(data, (unsigned long)size, compressed, &clen, wrkmem);
    if (rc != LZO_E_OK)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "compressor returned %d", rc);
        fail("compress", pattern, size, detail);
        free(compressed);
        free(out);
        return;
    }

    lzo_uint out_len = (lzo_uint)size;
    const int r = lzo1x_decompress(compressed, (lzo_uint)clen, out, &out_len, NULL);
    ++g_cases;
    if (r != LZO_E_OK)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "decompress returned %d", r);
        fail("decompress", pattern, size, detail);
    }
    else if (out_len != size)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "produced %lu of %lu bytes",
            (unsigned long)out_len, (unsigned long)size);
        fail("length", pattern, size, detail);
    }
    else if (memcmp(out, data, size) != 0)
    {
        fail("content", pattern, size, "bytes differ");
    }

    /* A stream cut short must fail, not run off the buffers. */
    if (clen > 4)
    {
        static const size_t cuts[] = { 1, 2, 3 };
        for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); ++i)
        {
            const lzo_uint cut = (lzo_uint)cuts[i];
            if (cut >= clen)
                continue;
            lzo_uint bad_len = (lzo_uint)size;
            const int bad = lzo1x_decompress(compressed, cut, out, &bad_len, NULL);
            if (bad == LZO_E_OK)
                fail("truncated accepted", pattern, size, "returned LZO_E_OK");
        }

        /* A too-small output buffer must fail too. */
        if (size > 8)
        {
            unsigned char* small = (unsigned char*)malloc(size / 2);
            lzo_uint small_len = (lzo_uint)(size / 2);
            const int bad = lzo1x_decompress(compressed, (lzo_uint)clen, small, &small_len, NULL);
            if (bad == LZO_E_OK)
                fail("small buffer accepted", pattern, size, "returned LZO_E_OK");
            free(small);
        }
    }

    free(compressed);
    free(out);
}

/* Compress with ours, decompress with the reference (and with ours), compare.
 * Returns the compressed size, or 0 when the case failed before producing one. */
static unsigned int roundtrip_ours(const char* pattern, const unsigned char* data, size_t size,
                                   void* wrkmem, int use_999)
{
    const size_t cap = size + size / 16 + 64 + 3;
    const size_t guard = 32;
    unsigned char* compressed = (unsigned char*)malloc(cap + guard);
    unsigned char* out = (unsigned char*)malloc(size);
    if (!compressed || !out)
    {
        printf("FAIL out of memory\n");
        ++g_failures;
        free(compressed);
        free(out);
        return 0;
    }
    memset(compressed + cap, 0xA5, guard);

    unsigned int clen = (unsigned int)cap;
    const int rc = use_999
        ? ps3_lzo1x_999_compress(data, (unsigned int)size, compressed, &clen, wrkmem)
        : ps3_lzo1x_1_compress(data, (unsigned int)size, compressed, &clen, wrkmem);
    ++g_cases;
    if (rc != LZO_E_OK)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "our compressor returned %d", rc);
        fail("ours: compress", pattern, size, detail);
        free(compressed);
        free(out);
        return 0;
    }

    /* The engine sizes its buffers with rtc_csize(): n + n/64 + 16 + 3. */
    if (clen > size + size / 64 + 16 + 3)
        fail("ours: too big", pattern, size, "exceeds the rtc_csize() bound");

    /* ASan is not installed on every host, so keep a canary after the buffer:
     * a compressor that writes past *dst_len is caught here either way. */
    for (size_t i = 0; i < guard; ++i)
    {
        if (compressed[cap + i] != 0xA5)
        {
            fail("ours: overflow", pattern, size, "wrote past the output buffer");
            break;
        }
    }

    for (int pass = 0; pass < 2; ++pass)
    {
        const char* who = pass == 0 ? "ref" : "ours";
        int r;
        unsigned long produced;

        if (pass == 0)
        {
            unsigned long ref_len = (unsigned long)size;
            r = lzo1x_decompress_safe(compressed, (unsigned long)clen, out, &ref_len, NULL);
            produced = ref_len;
        }
        else
        {
            unsigned int our_len = (unsigned int)size;
            r = lzo1x_decompress(compressed, clen, out, &our_len, NULL);
            produced = our_len;
        }

        if (r != LZO_E_OK)
        {
            char detail[64];
            snprintf(detail, sizeof detail, "%s decompressor returned %d", who, r);
            fail("ours: decompress", pattern, size, detail);
        }
        else if (produced != size)
        {
            char detail[64];
            snprintf(detail, sizeof detail, "%s produced %lu of %lu bytes", who,
                produced, (unsigned long)size);
            fail("ours: length", pattern, size, detail);
        }
        else if (memcmp(out, data, size) != 0)
        {
            fail("ours: content", pattern, size, "bytes differ");
        }
    }

    free(compressed);
    free(out);
    return clen;
}

/* Compressible patterns must actually shrink - a compressor that emitted only
 * literals would pass every round trip above. */
static void check_ratio(const char* pattern, size_t size, unsigned int compressed)
{
    if (size < 4096 || compressed == 0)
        return;

    ++g_cases;
    if (compressed >= size / 4)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "%lu of %lu bytes", (unsigned long)compressed,
            (unsigned long)size);
        fail("ours: ratio", pattern, size, detail);
    }
}


/* Dictionary streams: liblzo2 compresses with a dictionary (which may create
 * back-references before dst), our dictionary-safe decoder must decode it.
 * Also ours compresses with the dict API and both decoders must accept the
 * self-contained stream. */
static void dict_roundtrip(const unsigned char* data, size_t size,
                           const unsigned char* dict, size_t dict_len, void* wrkmem)
{
    const size_t cap = size + size / 16 + 64 + 3;
    unsigned char* compressed = (unsigned char*)malloc(cap);
    unsigned char* out = (unsigned char*)malloc(size);
    if (!compressed || !out)
    {
        printf("FAIL out of memory\n");
        ++g_failures;
        free(compressed);
        free(out);
        return;
    }

    unsigned long clen = (unsigned long)cap;
    int rc = lzo1x_999_compress_dict(data, (unsigned long)size, compressed, &clen,
        wrkmem, dict, (unsigned long)dict_len);
    ++g_cases;
    if (rc != LZO_E_OK)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "reference dict compress returned %d", rc);
        fail("dict: ref compress", "dict", size, detail);
        free(compressed);
        free(out);
        return;
    }

    lzo_uint out_len = (lzo_uint)size;
    int r = ps3_lzo1x_decompress_dict_safe(compressed, (lzo_uint)clen, out, &out_len,
        NULL, dict, (lzo_uint)dict_len);
    ++g_cases;
    if (r != LZO_E_OK || out_len != size || memcmp(out, data, size) != 0)
    {
        char detail[96];
        snprintf(detail, sizeof detail, "rc=%d len=%lu/%lu", r, (unsigned long)out_len,
            (unsigned long)size);
        fail("dict: ours decompress ref", "dict", size, detail);
    }

    unsigned int olen = (unsigned int)cap;
    rc = ps3_lzo1x_999_compress_dict(data, (unsigned int)size, compressed, &olen,
        wrkmem, dict, (unsigned int)dict_len);
    ++g_cases;
    if (rc != LZO_E_OK)
    {
        char detail[64];
        snprintf(detail, sizeof detail, "our dict compress returned %d", rc);
        fail("dict: our compress", "dict", size, detail);
        free(compressed);
        free(out);
        return;
    }

    /* Our stream is dictionary-independent: both reference decoders accept it. */
    unsigned long ref_len = (unsigned long)size;
    r = lzo1x_decompress_safe(compressed, (unsigned long)olen, out, &ref_len, NULL);
    ++g_cases;
    if (r != LZO_E_OK || ref_len != size || memcmp(out, data, size) != 0)
        fail("dict: ref plain decompress ours", "dict", size, "mismatch");

    ref_len = (unsigned long)size;
    r = lzo1x_decompress_dict_safe(compressed, (unsigned long)olen, out, &ref_len,
        NULL, dict, (unsigned long)dict_len);
    ++g_cases;
    if (r != LZO_E_OK || ref_len != size || memcmp(out, data, size) != 0)
        fail("dict: ref dict decompress ours", "dict", size, "mismatch");

    out_len = (lzo_uint)size;
    r = ps3_lzo1x_decompress_dict_safe(compressed, olen, out, &out_len, NULL,
        dict, (lzo_uint)dict_len);
    ++g_cases;
    if (r != LZO_E_OK || out_len != size || memcmp(out, data, size) != 0)
        fail("dict: ours dict decompress ours", "dict", size, "mismatch");

    free(compressed);
    free(out);
}

int main(void)
{
    static const size_t sizes[] =
    {
        1, 2, 3, 4, 5, 15, 16, 17, 18, 31, 32, 33, 63, 64, 65,
        255, 256, 257, 1000, 4096, 65535, 65536, 65537, 100000,
        1u << 20,
    };

    void* wrkmem = malloc(1u << 20);
    if (!wrkmem)
    {
        printf("FAIL cannot allocate work memory\n");
        return 1;
    }

    /* The empty stream: just the end marker. */
    {
        static const unsigned char eof_marker[3] = { 0x11, 0x00, 0x00 };
        unsigned char out[1];
        lzo_uint out_len = 0;
        const int r = lzo1x_decompress(eof_marker, 3, out, &out_len, NULL);
        ++g_cases;
        if (r != LZO_E_OK || out_len != 0)
            fail("empty stream", "eof", 0, "did not decode to 0 bytes");
    }

    for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s)
    {
        const size_t size = sizes[s];
        unsigned char* data = (unsigned char*)malloc(size);
        if (!data)
        {
            printf("FAIL cannot allocate %lu bytes\n", (unsigned long)size);
            free(wrkmem);
            return 1;
        }

        /* Reference -> ours. */
        fill_zeros(data, size);
        roundtrip("zeros", data, size, wrkmem, 0);
        roundtrip("zeros", data, size, wrkmem, 1);

        fill_random(data, size);
        roundtrip("random", data, size, wrkmem, 0);
        if (size <= (1u << 20))
            roundtrip("random", data, size, wrkmem, 1);

        fill_repeat(data, size);
        roundtrip("repeat", data, size, wrkmem, 0);
        if (size <= (1u << 20))
            roundtrip("repeat", data, size, wrkmem, 1);

        fill_text(data, size);
        roundtrip("text", data, size, wrkmem, 0);
        if (size <= (1u << 20))
            roundtrip("text", data, size, wrkmem, 1);

        fill_mixed(data, size);
        roundtrip("mixed", data, size, wrkmem, 0);
        if (size <= (1u << 20))
            roundtrip("mixed", data, size, wrkmem, 1);

        /* Ours -> reference (and ours). Twice: with work memory and with the
         * literals-only fallback the engine hits when it passes NULL. */
        fill_zeros(data, size);
        check_ratio("zeros", size, roundtrip_ours("zeros", data, size, wrkmem, 0));
        roundtrip_ours("zeros", data, size, wrkmem, 1);
        roundtrip_ours("zeros", data, size, NULL, 0);

        fill_random(data, size);
        roundtrip_ours("random", data, size, wrkmem, 0);
        roundtrip_ours("random", data, size, wrkmem, 1);
        roundtrip_ours("random", data, size, NULL, 0);

        fill_repeat(data, size);
        check_ratio("repeat", size, roundtrip_ours("repeat", data, size, wrkmem, 0));
        roundtrip_ours("repeat", data, size, wrkmem, 1);
        roundtrip_ours("repeat", data, size, NULL, 0);

        fill_text(data, size);
        check_ratio("text", size, roundtrip_ours("text", data, size, wrkmem, 0));
        roundtrip_ours("text", data, size, wrkmem, 1);
        roundtrip_ours("text", data, size, NULL, 0);

        fill_mixed(data, size);
        roundtrip_ours("mixed", data, size, wrkmem, 0);
        roundtrip_ours("mixed", data, size, wrkmem, 1);
        roundtrip_ours("mixed", data, size, NULL, 0);

        free(data);
    }

    /* Dictionary round trips: data starts/ends with slices of the dictionary
     * so liblzo2 can emit dictionary back-references. */
    {
        unsigned char dict[4096];
        unsigned char dict_data[4096];
        fill_text(dict, sizeof dict);
        for (size_t i = 0; i < sizeof dict_data; ++i)
            dict_data[i] = dict[i % sizeof dict];
        dict_roundtrip(dict_data, sizeof dict_data, dict, sizeof dict, wrkmem);
        dict_roundtrip(dict + 128, 2000, dict, sizeof dict, wrkmem);
        fill_mixed(dict_data, sizeof dict_data);
        dict_roundtrip(dict_data, sizeof dict_data, dict, sizeof dict, wrkmem);
    }

    free(wrkmem);

    printf("%s: %d round trips, %d failures\n", g_failures ? "FAILED" : "OK", g_cases, g_failures);
    return g_failures ? 1 : 0;
}
