/*
 * PS3-STUB: subset of the LZO 2.10 public API (lzo/lzo1x.h + lzoconf.h) that
 * src/xrCore/Compression uses.
 *
 * Names, prototypes and error codes are copied from the real LZO 2.10 headers,
 * including the fact that lzo_bytep/lzo_voidp/lzo_uintp are *macros* rather
 * than typedefs - that is what makes `const lzo_bytep` mean `const unsigned
 * char*` (const pointee) and keeps xrCore's `(const lzo_byte*)` casts valid.
 *
 * lzo1x_decompress()/lzo1x_decompress_dict_safe() and the 1x/999 compressors
 * are implemented in ps3/lzo/src (the engine needs decompression for .db
 * archives/savegames and compression for savegames/network packets). The
 * 999 compressors emit valid standard LZO1X streams (currently the same
 * dictionary-independent encoder as 1x). See docs/ps3/log/2026-12.md.
 */
#ifndef PS3_STUB_LZO_LZO1X_H
#define PS3_STUB_LZO_LZO1X_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __LZO_MMODEL
#define __LZO_MMODEL /* empty */
#endif

typedef unsigned char       lzo_byte;
typedef unsigned int        lzo_uint32_t;

/* Real LZO uses unsigned long for lzo_uint on LP64, but xrCore casts a u32&
 * to lzo_uintp and the engine's sizes are 32-bit, so 32 bits is both correct
 * for its call sites and cheaper on the PPU. */
typedef unsigned int        lzo_uint;

#define lzo_bytep           unsigned char __LZO_MMODEL *
#define lzo_charp           char __LZO_MMODEL *
#define lzo_voidp           void __LZO_MMODEL *
#define lzo_uintp           lzo_uint __LZO_MMODEL *
#define lzo_voidpp          lzo_voidp __LZO_MMODEL *
#define lzo_bytepp          lzo_bytep __LZO_MMODEL *

/* Alignment type, as in lzoconf.h (LZO's HEAP_ALLOC macro depends on it). */
typedef union
{
    lzo_voidp      a00;
    lzo_bytep      a01;
    lzo_uint       a02;
    void*          a05;
    unsigned char* a06;
    unsigned long  a07;
    size_t         a08;
    ptrdiff_t      a09;
} lzo_align_t;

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

/* Real values from lzo1x.h (LZO 2.10): lzo_sizeof_dict_t is
 * sizeof(lzo_bytep), i.e. 8 on the PPU. Kept so callers that size a work
 * buffer by them over-allocate rather than under-allocate. */
#define lzo_sizeof_dict_t       ((unsigned)sizeof(lzo_bytep))
#define LZO1X_1_MEM_COMPRESS    ((lzo_uint32_t)(16384L * lzo_sizeof_dict_t))
#define LZO1X_MEM_COMPRESS      LZO1X_1_MEM_COMPRESS
#define LZO1X_999_MEM_COMPRESS  ((lzo_uint32_t)(14 * 16384L * sizeof(short)))

int lzo1x_1_compress(const lzo_bytep src, lzo_uint src_len,
                     lzo_bytep dst, lzo_uintp dst_len,
                     lzo_voidp wrkmem);

int lzo1x_999_compress(const lzo_bytep src, lzo_uint src_len,
                       lzo_bytep dst, lzo_uintp dst_len,
                       lzo_voidp wrkmem);

int lzo1x_decompress(const lzo_bytep src, lzo_uint src_len,
                     lzo_bytep dst, lzo_uintp dst_len,
                     lzo_voidp wrkmem /* NOT USED */);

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
