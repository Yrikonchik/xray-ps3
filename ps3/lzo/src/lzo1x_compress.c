/*
 * LZO1X-1 compression for the PS3.
 *
 * Written from the LZO1X stream format (the same description
 * lzo1x_decompress.c was written from), no third-party code. The engine needs
 * it to write savegames: they are stored with rtc_compress() ->
 * lzo1x_1_compress(), and until now that entry point returned
 * LZO_E_NOT_YET_IMPLEMENTED on this target.
 *
 * Only the instructions this file emits are described here; the decoder
 * accepts more (2-byte matches, the 16-bit-offset long match that is only
 * legal right after a literal run, dictionary variants).
 *
 *   literal run before the first match ("initial"):
 *     1..238 bytes : one byte (17 + len), then the bytes.
 *     longer       : 0x00, then N zero bytes, then one non-zero byte,
 *                    where len = 255*N + 18 + last  (last in 1..255).
 *     A stream must not begin with a match instruction, so the compressor
 *     never matches at offset 0 - the first byte is always a literal.
 *
 *   literal run after a match: the count 1..3 lives in the low two bits of
 *   the match's *second* byte (the instruction for M2/M3, the first offset
 *   byte for M4), which are zero in the offset encoding. For 4+ bytes those
 *   bits are 0 and the run is emitted with the same encoding the decoder's
 *   top-level loop reads: len-3 in one byte for 4..18 bytes, otherwise
 *   0x00, N zero bytes, last byte, with len = 255*N + 18 + last.
 *
 *   M3 (3..8 bytes, offset 1..2048):
 *     byte0 = ((len-1) << 5) | (((off-1) & 7) << 2) | lit
 *     byte1 = (off-1) >> 3
 *
 *   M4 (3..33 bytes short form, longer with the extended length, offset
 *   1..16384):
 *     byte0 = 0x20 | (len-2)        (0 when the length is extended)
 *     [len > 33: 0x00, N zero bytes, last byte, len = 255*N + 33 + last]
 *     byte1 = (((off-1) & 63) << 2) | lit
 *     byte2 = (off-1) >> 6
 *
 *   end of stream: 0x11 0x00 0x00 (the decoder turns this into "m_pos == op").
 *
 * Matching is a single-slot hash table over 3-byte sequences (16384 entries,
 * 64 KiB of the caller's work memory), greedy, window 16 KiB - the largest
 * offset the plain M4 form can express. That is deliberately simpler than the
 * real LZO1X-1 (which uses two candidates per bucket and can reach 48 KiB via
 * the long match); the ratio is a little worse, the stream is fully standard.
 * A null work memory falls back to a literals-only stream, which is valid and
 * still fits the rtc_csize() bound (n + n/255 + 4 <= n + n/64 + 19).
 *
 * lzo1x_999_compress() and lzo1x_999_compress_dict() share this encoder: the
 * output is a standard dictionary-independent LZO1X stream (the dictionary
 * argument is accepted for API compatibility but not referenced), so any
 * LZO1X decoder - including the dictionary-safe path with or without the same
 * dictionary - can read it.
 *
 * Verified on the host against real liblzo2 by tools/lzo-selftest.c: this file
 * compresses, liblzo2's lzo1x_decompress_safe decompresses, and the bytes are
 * compared - both directions, plus truncated and too-small-buffer cases.
 */
#include <lzo/lzo1x.h>

#include <string.h>

#define LZO1X_HASH_BITS   14
#define LZO1X_HASH_SIZE   (1u << LZO1X_HASH_BITS)
#define LZO1X_HASH_NONE   0xFFFFFFFFu
#define LZO1X_MAX_OFFSET  16384u  /* plain M4 form: 14-bit offset */
#define LZO1X_M3_MAX_OFF 2048u    /* M3 form: 11-bit offset */
#define LZO1X_MIN_MATCH   3u

/* The end-of-stream marker, as the decoder's "m_pos == op" test expects. */
#define LZO1X_EOF_MARKER  0x11

typedef struct
{
    unsigned char* op;
    unsigned char* op_end;
    unsigned char* base;
    int err;
} lzo_out;

static void out_byte(lzo_out* o, unsigned value)
{
    if (o->op >= o->op_end)
    {
        o->err = LZO_E_OUTPUT_OVERRUN;
        return;
    }
    *o->op++ = (unsigned char)value;
}

static void out_bytes(lzo_out* o, const unsigned char* p, size_t n)
{
    if ((size_t)(o->op_end - o->op) < n)
    {
        o->err = LZO_E_OUTPUT_OVERRUN;
        return;
    }
    memcpy(o->op, p, n);
    o->op += n;
}

/* Run of `len` bytes in the form the decoder's top-level loop reads
 * (len >= 4; len-3 must be 1..15 or use the extended form). */
static void out_run(lzo_out* o, size_t len)
{
    const size_t code = len - 3;
    if (code <= 15)
    {
        out_byte(o, (unsigned)code);
        return;
    }

    /* len = 255*zeros + 18 + last, last in 1..255 */
    size_t q = len - 18;
    size_t zeros = (q - 1) / 255;
    const unsigned last = (unsigned)(q - zeros * 255);

    out_byte(o, 0);
    while (zeros-- > 0)
        out_byte(o, 0);
    out_byte(o, last);
}

/* Literal run before the first match: the decoder recognises it from the
 * first byte alone (17 + len, or the extended form), so no low-bit trick. */
static void out_initial_run(lzo_out* o, size_t len)
{
    if (len == 0)
        return;

    if (len <= 238)
    {
        out_byte(o, (unsigned)(17 + len));
        return;
    }

    /* Same extended form as out_run(), len >= 19. */
    size_t q = len - 18;
    size_t zeros = (q - 1) / 255;
    const unsigned last = (unsigned)(q - zeros * 255);

    out_byte(o, 0);
    while (zeros-- > 0)
        out_byte(o, 0);
    out_byte(o, last);
}

/* Emit a match and return the output offset of the byte whose low two bits
 * carry the following literal-run length, or 0 when nothing was written. */
static size_t out_match(lzo_out* o, unsigned off, size_t len)
{
    size_t lit_pos;

    if (len <= 8 && off <= LZO1X_M3_MAX_OFF)
    {
        lit_pos = (size_t)(o->op - o->base);
        out_byte(o, (unsigned)((len - 1) << 5) | (((off - 1) & 7) << 2));
        out_byte(o, (unsigned)((off - 1) >> 3));
        return lit_pos;
    }

    out_byte(o, 32u | (len <= 33 ? (unsigned)(len - 2) : 0u));
    if (len > 33)
    {
        /* len = 255*zeros + 33 + last, last in 1..255 */
        size_t q = len - 33;
        size_t zeros = (q - 1) / 255;
        const unsigned last = (unsigned)(q - zeros * 255);

        while (zeros-- > 0)
            out_byte(o, 0);
        out_byte(o, last);
    }

    lit_pos = (size_t)(o->op - o->base);
    out_byte(o, (unsigned)(((off - 1) & 63) << 2));
    out_byte(o, (unsigned)((off - 1) >> 6));
    return lit_pos;
}

static unsigned lzo_hash3(const unsigned char* p)
{
    const unsigned v = (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16);
    return (v * 2654435761u) >> (32 - LZO1X_HASH_BITS);
}

int lzo1x_1_compress(const lzo_bytep src, lzo_uint src_len,
                     lzo_bytep dst, lzo_uintp dst_len,
                     lzo_voidp wrkmem)
{
    lzo_out o;
    const size_t n = src_len;
    size_t ip;
    size_t lit_start = 0;
    size_t lit_patch = 0;
    int have_match = 0;
    unsigned* const dict = (unsigned*)wrkmem;

    if (src == 0 || dst == 0 || dst_len == 0)
        return LZO_E_INVALID_ARGUMENT;

    o.op = dst;
    o.op_end = dst + *dst_len;
    o.base = dst;
    o.err = LZO_E_OK;

    if (n == 0)
    {
        out_byte(&o, LZO1X_EOF_MARKER);
        out_byte(&o, 0);
        out_byte(&o, 0);
        *dst_len = (lzo_uint)(o.op - dst);
        return o.err;
    }

    if (dict != 0)
        memset(dict, 0xFF, LZO1X_HASH_SIZE * sizeof(unsigned));

    /* Start at 1: a match instruction at offset 0 would be read as an
     * initial literal run (the format has no other way to tell them apart). */
    for (ip = 1; dict != 0 && ip + LZO1X_MIN_MATCH <= n && o.err == LZO_E_OK;)
    {
        const unsigned h = lzo_hash3(src + ip);
        const unsigned cand = dict[h];

        dict[h] = (unsigned)ip;

        if (cand != LZO1X_HASH_NONE)
        {
            const size_t off = ip - cand;
            if (off >= 1 && off <= LZO1X_MAX_OFFSET)
            {
                /* A hash hit is only a candidate: collisions are normal. */
                size_t len = 0;
                while (ip + len < n && src[cand + len] == src[ip + len])
                    ++len;

                if (len >= LZO1X_MIN_MATCH)
                {
                    const size_t run = ip - lit_start;
                    if (!have_match)
                    {
                        out_initial_run(&o, run);
                        out_bytes(&o, src + lit_start, run);
                    }
                    else
                    {
                        const size_t lit = run <= 3 ? run : 0;
                        if (run > 3)
                            out_run(&o, run);
                        out_bytes(&o, src + lit_start, run);
                        if (o.err == LZO_E_OK)
                            dst[lit_patch] |= (unsigned char)lit;
                    }

                    lit_patch = out_match(&o, (unsigned)off, len);
                    have_match = 1;
                    ip += len;
                    lit_start = ip;
                    continue;
                }
            }
        }
        ++ip;
    }

    if (o.err == LZO_E_OK)
    {
        const size_t run = n - lit_start;
        if (!have_match)
        {
            out_initial_run(&o, run);
            out_bytes(&o, src + lit_start, run);
        }
        else
        {
            const size_t lit = run <= 3 ? run : 0;
            if (run > 3)
                out_run(&o, run);
            out_bytes(&o, src + lit_start, run);
            if (o.err == LZO_E_OK)
                dst[lit_patch] |= (unsigned char)lit;
        }
    }

    if (o.err == LZO_E_OK)
    {
        out_byte(&o, LZO1X_EOF_MARKER);
        out_byte(&o, 0);
        out_byte(&o, 0);
    }

    *dst_len = (lzo_uint)(o.op - dst);
    return o.err;
}


int lzo1x_999_compress(const lzo_bytep src, lzo_uint src_len,
                       lzo_bytep dst, lzo_uintp dst_len,
                       lzo_voidp wrkmem)
{
    return lzo1x_1_compress(src, src_len, dst, dst_len, wrkmem);
}

int lzo1x_999_compress_dict(const lzo_bytep src, lzo_uint src_len,
                            lzo_bytep dst, lzo_uintp dst_len,
                            lzo_voidp wrkmem,
                            const lzo_bytep dict, lzo_uint dict_len)
{
    (void)dict;
    (void)dict_len;
    return lzo1x_1_compress(src, src_len, dst, dst_len, wrkmem);
}
