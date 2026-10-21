/*
 * PS3-STUB: LZO entry points for the PS3. Decompression is real
 * (lzo1x_decompress.c); everything that *produces* a stream still fails with
 * LZO_E_NOT_YET_IMPLEMENTED, because the engine only compresses on the PC
 * (utils/xrCompress).
 *
 * Porting the real LZO 2.10 compressors (pure C, no assembly needed) is the
 * remaining work if the PS3 ever has to write an archive; see
 * docs/ps3/STATUS.md, milestone 4.
 */
#include <lzo/lzo1x.h>

int ps3_lzo_init_stub(void)
{
    /* PS3-STUB: reports success so xrCore's one-time init does not abort. */
    return LZO_E_OK;
}

int lzo1x_1_compress(const lzo_bytep src, lzo_uint src_len,
                     lzo_bytep dst, lzo_uintp dst_len,
                     lzo_voidp wrkmem)
{
    (void)src;
    (void)src_len;
    (void)dst;
    (void)wrkmem;

    if (dst_len)
        *dst_len = 0;
    return LZO_E_NOT_YET_IMPLEMENTED;
}

int lzo1x_999_compress(const lzo_bytep src, lzo_uint src_len,
                       lzo_bytep dst, lzo_uintp dst_len,
                       lzo_voidp wrkmem)
{
    (void)src;
    (void)src_len;
    (void)dst;
    (void)wrkmem;

    if (dst_len)
        *dst_len = 0;
    return LZO_E_NOT_YET_IMPLEMENTED;
}

int lzo1x_999_compress_dict(const lzo_bytep src, lzo_uint src_len,
                            lzo_bytep dst, lzo_uintp dst_len,
                            lzo_voidp wrkmem,
                            const lzo_bytep dict, lzo_uint dict_len)
{
    (void)src;
    (void)src_len;
    (void)dst;
    (void)wrkmem;
    (void)dict;
    (void)dict_len;

    if (dst_len)
        *dst_len = 0;
    return LZO_E_NOT_YET_IMPLEMENTED;
}

int lzo1x_decompress_dict_safe(const lzo_bytep src, lzo_uint src_len,
                               lzo_bytep dst, lzo_uintp dst_len,
                               lzo_voidp wrkmem,
                               const lzo_bytep dict, lzo_uint dict_len)
{
    (void)src;
    (void)src_len;
    (void)dst;
    (void)wrkmem;
    (void)dict;
    (void)dict_len;

    if (dst_len)
        *dst_len = 0;
    return LZO_E_NOT_YET_IMPLEMENTED;
}
