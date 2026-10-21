/*
 * LV2 user-memory query for xrMemory (PS3).
 *
 * The syscall number comes from PSL1GHT's own lv2/syscalls.h
 * (SYSCALL_MEMORY_GET_USER_MEMORY_SIZE) and it is invoked exactly like the
 * PSL1GHT sys wrappers do it: lv2syscallN() followed by return_to_user_prog(),
 * both from ppu-lv2.h. Only the output struct is ours - PSL1GHT does not
 * declare one - so its layout is checked at runtime by the fs test before
 * anything relies on the numbers.
 */
#include <stdint.h>

#include <ppu-lv2.h>
#include <lv2/syscalls.h>

#include "ps3_memory_info.h"

typedef struct ps3_memory_info
{
    unsigned int total_user_memory;
    unsigned int available_user_memory;
} ps3_memory_info;

int ps3GetUserMemorySize(size_t* total_bytes, size_t* available_bytes)
{
    ps3_memory_info info = { 0, 0 };

    if (!total_bytes || !available_bytes)
        return -1;

    lv2syscall1(SYSCALL_MEMORY_GET_USER_MEMORY_SIZE, (u64)(uintptr_t)&info);
    if ((s32)p1 == 0)
    {
        *total_bytes = (size_t)info.total_user_memory;
        *available_bytes = (size_t)info.available_user_memory;
    }

    return_to_user_prog(s32);
}
