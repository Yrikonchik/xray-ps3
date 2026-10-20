/*
 * PS3-STUB: subset of the LZO 2.10 public API (lzo/lzo1x.h + lzoconf.h) that
 * src/xrCore/Compression/lzo_compressor.cpp uses.
 *
 * Names, prototypes and error codes are copied from the real LZO 2.10 headers
 * so this file can be deleted without touching xrCore once LZO is ported to
 * the PPU. Until then every entry point fails with
 * LZO_E_NOT_YET_IMPLEMENTED, which means .db archives cannot be read on the
 * PS3 yet (milestone 4).
 */
#ifndef PS3_STUB_LZO_LZO1X_H
#define PS3_STUB_LZO_LZO1X_H

#ifdef __cplusplus
extern "C" {
#endif

/* lzoconf.h types. The real LZO uses unsigned long for lzo_uint on LP64,
 * but xrCore casts a u32& to lzo_uintp, so the 32-bit definition is the one
 * that matches its call sites. */
typedef unsigned char        lzo_byte;
typedef lzo_byte*            lzo_bytep;
typedef const lzo_byte*      lzo_bytecp;
typedef unsigned int         lzo_uint;
typedef lzo_uint*            lzo_uintp;
typedef unsigned int         lzo_uint32_t;
typedef void*                lzo_voidp;

/* Error codes, verbatim from lzoconf.h. */
#define LZO_E_OK                    0
#define LZO_E_ERROR                 (-1)
#define LZO_E_OUT_OF_MEMORY         (-2)
#define LZO_E_NOT_COMPRESSIBLE      (-3)
#define LZO_E_INPUT_OVERRUN         (-4)
#define LZO_E_OUTPUT_OVERRUN        (-5)
#define LZO_E_LOOKBEHIND_OVERRUN    (-6)
#define LZO_E_EOF_NOT_FOUND         (-7)
#define LZO_E_INPUT_NOT_CONSUMED    (-8)
#define LZO_E_NOT_YET_IMPLEMENTED   (-9)
#define LZO_E_INVALID_ARGUMENT      (-10)
#define LZO_E_INVALID_ALIGNMENT     (-11)
#define LZO_E_OUTPUT_NOT_CONSUMED   (-12)
#define LZO_E_INTERNAL_ERROR        (-99)

/* Real value from lzo1x.h (LZO 2.10), kept so callers that size a work
 * buffer by it still over-allocate rather than under-allocate. */
#define LZO1X_999_MEM_COMPRESS ((lzo_uint32_t)(14 * 16384L * sizeof(short)))

int lzo1x_999_compress_dict(const lzo_bytep src, lzo_uint src_len,
                            lzo_bytep dst, lzo_uintp dst_len,
                            lzo_voidp wrkmem,
                            const lzo_bytep dict, lzo_uint dict_len);

int lzo1x_decompress_dict_safe(const lzo_bytep src, lzo_uint src_len,
                               lzo_bytep dst, lzo_uintp dst_len,
                               lzo_voidp wrkmem /* NOT USED */,
                               const lzo_bytep dict, lzo_uint dict_len);

/* lzo_init() is a macro in real LZO (it checks library/compiler ABI sizes). */
int ps3_lzo_init_stub(void);
#define lzo_init() ps3_lzo_init_stub()

#ifdef __cplusplus
}
#endif

#endif /* PS3_STUB_LZO_LZO1X_H */
