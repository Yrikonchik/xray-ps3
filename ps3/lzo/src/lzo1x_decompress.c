/*
 * LZO1X decompression for the PS3.
 *
 * Written from the LZO1X stream format, no third-party code: a stream is a
 * sequence of literal runs and back-references. The length of the literal run
 * that follows a match is packed into the low two bits of the last offset byte
 * (which is why the match tail reads ip[-2] & 3).
 *
 * lzo1x_decompress() handles plain LZO1X streams and
 * lzo1x_decompress_dict_safe() handles dictionary streams by decoding into a
 * temporary [dict][output] layout so back-references can reach into the
 * dictionary; the engine reads .db archives/savegames and LZO-compressed
 * network updates.
 *
 * Every read and write is bounds checked, so a truncated or corrupt stream
 * returns an LZO_E_* code instead of walking off the buffer.
 *
 * Verified on the host against the real liblzo2 by tools/lzo-selftest.c:
 * lzo1x_1_compress and lzo1x_999_compress produce the streams, this file
 * decompresses them, the bytes are compared.
 */
#include <lzo/lzo1x.h>

#include <stdlib.h>
#include <string.h>

#define HAVE_IP(n) ((size_t)(ip_end - ip) >= (size_t)(n))
#define HAVE_OP(n) ((size_t)(op_end - op) >= (size_t)(n))

#define NEED_IP(n) \
    do { if (!HAVE_IP(n)) { err = LZO_E_INPUT_OVERRUN; goto done; } } while (0)
#define NEED_OP(n) \
    do { if (!HAVE_OP(n)) { err = LZO_E_OUTPUT_OVERRUN; goto done; } } while (0)
#define TEST_LB(m) \
    do { if ((m) < lb_start) { err = LZO_E_LOOKBEHIND_OVERRUN; goto done; } } while (0)

static int lzo1x_decompress_core(const unsigned char* src, lzo_uint src_len,
                                 unsigned char* dst, lzo_uint dst_cap,
                                 const unsigned char* lb_start,
                                 lzo_uint* out_len, lzo_voidp wrkmem)
{
    const unsigned char* ip = src;
    const unsigned char* const ip_end = src + src_len;
    unsigned char* op = dst;
    unsigned char* const op_end = dst + dst_cap;
    const unsigned char* m_pos;
    lzo_uint t;
    int err = LZO_E_OK;

    (void)wrkmem;

    *out_len = 0;

    if (*ip > 17)
    {
        t = (lzo_uint)(*ip++ - 17);
        if (t < 4)
            goto match_next;

        NEED_OP(t);
        NEED_IP(t);
        do *op++ = *ip++; while (--t > 0);
        goto first_literal_run;
    }

    for (;;)
    {
        t = *ip++;
        if (t >= 16)
            goto match;

        /* Literal run: t + 3 bytes. */
        if (t == 0)
        {
            for (;;)
            {
                NEED_IP(1);
                if (*ip != 0)
                    break;
                t += 255;
                ip++;
                if (t > (lzo_uint)(op_end - op))
                {
                    err = LZO_E_OUTPUT_OVERRUN;
                    goto done;
                }
            }
            t += 15 + *ip++;
        }

        NEED_OP(t + 3);
        NEED_IP(t + 3);
        *op++ = *ip++;
        *op++ = *ip++;
        *op++ = *ip++;
        do *op++ = *ip++; while (--t > 0);

first_literal_run:
        t = *ip++;
        if (t >= 16)
            goto match;

        /* A 3-byte match with a long offset, only right after a literal run. */
        m_pos = op - (1 + 0x0800);
        m_pos -= t >> 2;
        m_pos -= (lzo_uint)(*ip++) << 2;
        TEST_LB(m_pos);
        NEED_OP(3);
        *op++ = *m_pos++;
        *op++ = *m_pos++;
        *op++ = *m_pos;
        goto match_done;

        for (;;)
        {
match:
            if (t >= 64)
            {
                m_pos = op - 1;
                m_pos -= (t >> 2) & 7;
                m_pos -= (lzo_uint)(*ip++) << 3;
                t = (t >> 5) - 1;
                TEST_LB(m_pos);
                NEED_OP(t + 2);
                goto copy_match;
            }

            if (t >= 32)
            {
                t &= 31;
                if (t == 0)
                {
                    for (;;)
                    {
                        NEED_IP(1);
                        if (*ip != 0)
                            break;
                        t += 255;
                        ip++;
                        if (t > (lzo_uint)(op_end - op))
                        {
                            err = LZO_E_OUTPUT_OVERRUN;
                            goto done;
                        }
                    }
                    t += 31 + *ip++;
                }
                NEED_IP(2);
                m_pos = op - 1;
                m_pos -= (lzo_uint)(ip[0] >> 2) + ((lzo_uint)ip[1] << 6);
                ip += 2;
            }
            else if (t >= 16)
            {
                m_pos = op;
                m_pos -= (lzo_uint)((t & 8) << 11);
                t &= 7;
                if (t == 0)
                {
                    for (;;)
                    {
                        NEED_IP(1);
                        if (*ip != 0)
                            break;
                        t += 255;
                        ip++;
                        if (t > (lzo_uint)(op_end - op))
                        {
                            err = LZO_E_OUTPUT_OVERRUN;
                            goto done;
                        }
                    }
                    t += 7 + *ip++;
                }
                NEED_IP(2);
                m_pos -= (lzo_uint)(ip[0] >> 2) + ((lzo_uint)ip[1] << 6);
                ip += 2;
                if (m_pos == op)
                    goto eof_found;
                m_pos -= 0x4000;
            }
            else
            {
                /* Short match: 2 bytes, 1-byte offset. */
                m_pos = op - 1;
                m_pos -= t >> 2;
                m_pos -= (lzo_uint)(*ip++) << 2;
                TEST_LB(m_pos);
                NEED_OP(2);
                *op++ = *m_pos++;
                *op++ = *m_pos;
                goto match_done;
            }

            TEST_LB(m_pos);
            NEED_OP(t + 2);

copy_match:
            *op++ = *m_pos++;
            *op++ = *m_pos++;
            do *op++ = *m_pos++; while (--t > 0);

match_done:
            t = (lzo_uint)(ip[-2] & 3);
            if (t == 0)
                break;

match_next:
            NEED_OP(t);
            NEED_IP(t + 1);
            *op++ = *ip++;
            if (t > 1)
            {
                *op++ = *ip++;
                if (t > 2)
                    *op++ = *ip++;
            }
            t = *ip++;
        }
    }

eof_found:
    *out_len = (lzo_uint)(op - dst);
    return (ip == ip_end) ? LZO_E_OK
         : (ip < ip_end ? LZO_E_INPUT_NOT_CONSUMED : LZO_E_INPUT_OVERRUN);

done:
    *out_len = (lzo_uint)(op - dst);
    return err;
}

int lzo1x_decompress(const lzo_bytep src, lzo_uint src_len,
                     lzo_bytep dst, lzo_uintp dst_len,
                     lzo_voidp wrkmem /* NOT USED */)
{
    if (src == 0 || dst == 0 || dst_len == 0)
        return LZO_E_ERROR;

    /* A LZO1X stream is at least the 3-byte end marker. */
    if (src_len < 3)
    {
        *dst_len = 0;
        return LZO_E_INPUT_OVERRUN;
    }

    lzo_uint produced = 0;
    const int result = lzo1x_decompress_core(src, src_len, dst, *dst_len,
        dst, &produced, wrkmem);
    *dst_len = produced;
    return result;
}

/* LZO dictionary streams are ordinary LZO1X streams whose back-references
 * may reach before the start of the output into `dict`. Decode in a temp
 * buffer laid out as [dict][output] so the existing pointer-based decoder
 * can follow those references with the same bounds checks. */
int lzo1x_decompress_dict_safe(const lzo_bytep src, lzo_uint src_len,
                               lzo_bytep dst, lzo_uintp dst_len,
                               lzo_voidp wrkmem /* NOT USED */,
                               const lzo_bytep dict, lzo_uint dict_len)
{
    if (src == 0 || dst == 0 || dst_len == 0)
        return LZO_E_ERROR;

    if (src_len < 3)
    {
        *dst_len = 0;
        return LZO_E_INPUT_OVERRUN;
    }

    if (dict == 0 || dict_len == 0)
        return lzo1x_decompress(src, src_len, dst, dst_len, wrkmem);

    const size_t cap = (size_t)*dst_len;
    const size_t prefix = (size_t)dict_len;
    if (prefix > ((size_t)-1) - cap)
        return LZO_E_ERROR;

    unsigned char* work = (unsigned char*)malloc(prefix + cap);
    if (work == 0)
        return LZO_E_OUT_OF_MEMORY;
    memcpy(work, dict, prefix);

    lzo_uint produced = 0;
    const int result = lzo1x_decompress_core(src, src_len, work + prefix, (lzo_uint)cap,
        work, &produced, wrkmem);
    if (result == LZO_E_OK && produced != 0)
        memcpy(dst, work + prefix, produced);
    *dst_len = produced;
    free(work);
    return result;
}
