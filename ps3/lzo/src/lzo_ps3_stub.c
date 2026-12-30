/*
 * PS3 LZO support:
 *   - lzo1x_decompress.c: lzo1x_decompress() and lzo1x_decompress_dict_safe();
 *   - lzo1x_compress.c: lzo1x_1_compress(), lzo1x_999_compress() and
 *     lzo1x_999_compress_dict() (valid standard LZO1X streams).
 * Only the init entry point remains here (real LZO's lzo_init() checks ABI
 * sizes; the PS3 header defines it as ps3_lzo_init_stub()).
 */
#include <lzo/lzo1x.h>

int ps3_lzo_init_stub(void)
{
    /* PS3-STUB: reports success so xrCore's one-time init does not abort. */
    return LZO_E_OK;
}
