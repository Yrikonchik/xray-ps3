/*
 * PS3-STUB: force C linkage on PSL1GHT's <pthread.h>.
 *
 * PSL1GHT ships its own pthread header ($PSL1GHT/ppu/include/pthread.h, the
 * "pte" implementation) and it has no extern "C" block, while libpthread.a
 * exports plain C symbols. A C++ translation unit that calls pthread_create()
 * would therefore reference a mangled name and fail to link:
 *
 *   undefined reference to `pthread_join(pte_handle_t, void**)'
 *
 * This wrapper re-includes the real header inside extern "C". C translation
 * units get it unchanged. Remove it if a future PSL1GHT adds the guards.
 */
#ifndef PS3_STUB_PTHREAD_H
#define PS3_STUB_PTHREAD_H

#ifdef __cplusplus
extern "C" {
#endif

#include_next <pthread.h>

#ifdef __cplusplus
}
#endif

#endif /* PS3_STUB_PTHREAD_H */
