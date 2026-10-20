/*
 * PS3-STUB: emulated mmap()/munmap() for the PS3. See sys/mman.h.
 *
 * Every mapping gets a small header in front of the returned pointer so that
 * munmap() can write modified pages back and free the buffer.
 */
#include <sys/mman.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct ps3_mmap_header
{
    size_t size;   /* requested length */
    off_t  offset; /* file offset, for write-back */
    int    fd;     /* -1 for anonymous mappings */
    int    prot;
    int    flags;
} ps3_mmap_header;

#define PS3_MMAP_HDR_SIZE ((sizeof(ps3_mmap_header) + 15u) & ~(size_t)15u)

static int ps3_read_fully(int fd, void* buffer, size_t count)
{
    unsigned char* out = (unsigned char*)buffer;
    size_t done = 0;
    while (done < count)
    {
        const ssize_t got = read(fd, out + done, count - done);
        if (got <= 0)
            return -1;
        done += (size_t)got;
    }
    return 0;
}

static int ps3_write_fully(int fd, const void* buffer, size_t count)
{
    const unsigned char* in = (const unsigned char*)buffer;
    size_t done = 0;
    while (done < count)
    {
        const ssize_t put = write(fd, in + done, count - done);
        if (put <= 0)
            return -1;
        done += (size_t)put;
    }
    return 0;
}

void* mmap(void* addr, size_t len, int prot, int flags, int fd, off_t offset)
{
    (void)addr;

    if (len == 0 || len > PS3_MMAN_STUB_MAX_BYTES)
    {
        printf("! PS3-STUB mmap: refusing %zu bytes (limit %u)\n", len,
            (unsigned)PS3_MMAN_STUB_MAX_BYTES);
        return MAP_FAILED;
    }

    const int anonymous = (flags & MAP_ANONYMOUS) != 0;
    if (!anonymous && fd < 0)
        return MAP_FAILED;

    unsigned char* base = (unsigned char*)malloc(PS3_MMAP_HDR_SIZE + len);
    if (!base)
    {
        printf("! PS3-STUB mmap: out of memory for %zu bytes\n", len);
        return MAP_FAILED;
    }

    ps3_mmap_header* hdr = (ps3_mmap_header*)base;
    hdr->size = len;
    hdr->offset = offset;
    hdr->fd = anonymous ? -1 : fd;
    hdr->prot = prot;
    hdr->flags = flags;

    void* result = base + PS3_MMAP_HDR_SIZE;

    if (anonymous)
    {
        memset(result, 0, len);
    }
    else
    {
        if (lseek(fd, offset, SEEK_SET) == (off_t)-1 || ps3_read_fully(fd, result, len) != 0)
        {
            printf("! PS3-STUB mmap: cannot read %zu bytes at offset %ld\n", len, (long)offset);
            free(base);
            return MAP_FAILED;
        }
    }

    return result;
}

int munmap(void* addr, size_t len)
{
    if (!addr || addr == MAP_FAILED || len == 0)
        return -1;

    ps3_mmap_header* hdr = (ps3_mmap_header*)((unsigned char*)addr - PS3_MMAP_HDR_SIZE);

    /* Copy modified shared mappings back before releasing the buffer. */
    if (hdr->fd >= 0 && (hdr->prot & PROT_WRITE) && (hdr->flags & MAP_SHARED))
    {
        if (lseek(hdr->fd, hdr->offset, SEEK_SET) == (off_t)-1 ||
            ps3_write_fully(hdr->fd, addr, hdr->size) != 0)
        {
            printf("! PS3-STUB munmap: write-back failed for %zu bytes\n", hdr->size);
        }
    }

    free(hdr);
    return 0;
}
