/*
 * PS3-STUB: mmap()/munmap() for the PS3, where the ppu newlib has no
 * <sys/mman.h> and lv2 offers no file mapping to user space.
 *
 * This is a whole-window copy into system RAM: mmap() allocates a buffer and
 * reads the requested range into it, munmap() writes it back (when the mapping
 * was created with PROT_WRITE|MAP_SHARED) and frees it.
 *
 * MEMORY: this costs len bytes of the 256 MB system RAM until munmap(). To
 * keep a mistake from silently exhausting memory, requests above
 * PS3_MMAN_STUB_MAX_BYTES fail with MAP_FAILED and a message. That cap is a
 * stub-only guard, not a design limit - replace this with a real streaming
 * file wrapper before milestone 4 (archive reading).
 *
 * The constants below are the conventional Linux values; only the symbolic
 * names are used by OpenXRay, never the numbers.
 */
#ifndef PS3_STUB_SYS_MMAN_H
#define PS3_STUB_SYS_MMAN_H

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PROT_NONE      0x0
#define PROT_READ      0x1
#define PROT_WRITE     0x2
#define PROT_EXEC      0x4

#define MAP_SHARED     0x01
#define MAP_PRIVATE    0x02
#define MAP_FIXED      0x10
#define MAP_ANONYMOUS  0x20
#define MAP_ANON       MAP_ANONYMOUS

#define MAP_FAILED ((void*)-1)

/* 32 MiB; see the memory note above. */
#define PS3_MMAN_STUB_MAX_BYTES (32u * 1024u * 1024u)

extern void* mmap(void* addr, size_t len, int prot, int flags, int fd, off_t offset);
extern int   munmap(void* addr, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* PS3_STUB_SYS_MMAN_H */
