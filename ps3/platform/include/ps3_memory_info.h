/*
 * PS3 user-memory query used by xrMemory::mem_usage()/vminfo().
 *
 * PSL1GHT has no wrapper and no output struct for LV2 syscall 352
 * (SYSCALL_MEMORY_GET_USER_MEMORY_SIZE, see $PS3DEV/ppu/include/lv2/syscalls.h
 * and the lv2syscall1/return_to_user_prog macros in ppu-lv2.h), so both are
 * declared here. The struct is two u32s in the LV2 ABI order; the fs test and
 * log_vminfo() print the values so they can be sanity-checked on hardware
 * (total should be ~200 MiB on a retail console, not 0 and not a wild number).
 */
#ifndef PS3_MEMORY_INFO_H
#define PS3_MEMORY_INFO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fills *total_bytes / *available_bytes with the console's user memory in
 * bytes. Returns 0 on success, or the negative LV2 error code. */
int ps3GetUserMemorySize(size_t* total_bytes, size_t* available_bytes);

#ifdef __cplusplus
}
#endif

#endif /* PS3_MEMORY_INFO_H */
