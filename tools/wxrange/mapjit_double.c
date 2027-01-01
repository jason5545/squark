/* Controlled host-mapping double for offline tests.
 * - SQ_TEST_MAPJIT_MODE=wrong|both on an mmap with MAP_JIT and len==SQ_TEST_MAPJIT_SIZE
 *   forces the MAP_JIT mapping away from the hint address. "both" first places a foreign
 *   read-write marker mapping at the hint address.
 * - SQ_TEST_MPROTECT_LOG=<path> records every mprotect call as "mprotect <addr> <len> <prot>".
 * - SQ_TEST_MMAP_LOG=<path> records target-size mmap calls as "mmap <hint> <len> <flags> <ret>". */
#define _DARWIN_C_SOURCE
#include <sys/mman.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void *my_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
static int my_mprotect(void *addr, size_t len, int prot);

static const struct {
    const void *replacement;
    const void *replacee;
} interposers[] __attribute__((used, section("__DATA,__interpose"))) = {
    { (const void *)my_mmap, (const void *)mmap },
    { (const void *)my_mprotect, (const void *)mprotect },
};

static void *real_mmap(void *a, size_t n, int p, int f, int fd, off_t o)
{
    void *(*fn)(void *, size_t, int, int, int, off_t) = (void *)interposers[0].replacee;
    return fn(a, n, p, f, fd, o);
}

static int real_mprotect(void *a, size_t n, int p)
{
    int (*fn)(void *, size_t, int) = (void *)interposers[1].replacee;
    return fn(a, n, p);
}

static void append_hex(char *buf, int *pos, int cap, uint64_t v)
{
    static const char digits[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 16; i++) if (v >> (60 - 4 * i)) break;
    for (; i < 16 && *pos + 1 < cap; i++) buf[(*pos)++] = digits[(v >> (60 - 4 * i)) & 15];
    buf[*pos] = 0;
}

static void append_str(char *buf, int *pos, int cap, const char *s)
{
    while (*s && *pos + 1 < cap) buf[(*pos)++] = *s++;
    buf[*pos] = 0;
}

static void log_event(const char *env, const char *kind, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const char *path = getenv(env);
    char buf[160];
    int fd, pos = 0;
    if (!path) return;
    append_str(buf, &pos, sizeof(buf), kind);
    append_str(buf, &pos, sizeof(buf), " ");
    append_hex(buf, &pos, sizeof(buf), a);
    append_str(buf, &pos, sizeof(buf), " ");
    append_hex(buf, &pos, sizeof(buf), b);
    append_str(buf, &pos, sizeof(buf), " ");
    append_hex(buf, &pos, sizeof(buf), c);
    if (d != UINT64_MAX) { append_str(buf, &pos, sizeof(buf), " "); append_hex(buf, &pos, sizeof(buf), d); }
    append_str(buf, &pos, sizeof(buf), "\n");
    fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    if (write(fd, buf, (size_t)pos) < 0) { /* ignore */ }
    close(fd);
}

static int mode_is(const char *name)
{
    const char *v = getenv("SQ_TEST_MAPJIT_MODE");
    return v && !strcmp(v, name);
}

static void *my_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
    const char *size = getenv("SQ_TEST_MAPJIT_SIZE");
    size_t target = size ? (size_t)strtoull(size, NULL, 0) : 0;
    void *res;

    if (target && len == target && (flags & MAP_JIT) && (mode_is("wrong") || mode_is("both")))
    {
        if (mode_is("both") && addr)
        {
            void *m = real_mmap(addr, len, PROT_READ | PROT_WRITE,
                                MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
            if (m == addr)
            {
                volatile unsigned char *p = addr;
                for (size_t i = 0; i < len; i += 4096) p[i] = 0x5A;
                ((volatile unsigned char *)addr)[len - 1] = 0xA5;
            }
        }
        res = MAP_FAILED;
        for (uintptr_t hint = 0x6000000000ULL; hint <= 0x6000002000ULL; hint += 0x1000)
        {
            void *other = real_mmap((void *)hint, len, prot, flags, fd, off);
            if (other != MAP_FAILED && other != addr) { res = other; break; }
            if (other != MAP_FAILED) munmap(other, len);
        }
        if (res == MAP_FAILED) errno = ENOMEM;
        log_event("SQ_TEST_MMAP_LOG", "mmap", (uintptr_t)addr, len, (uint32_t)flags, (uintptr_t)res);
        return res;
    }
    res = real_mmap(addr, len, prot, flags, fd, off);
    if (target && len == target)
        log_event("SQ_TEST_MMAP_LOG", "mmap", (uintptr_t)addr, len, (uint32_t)flags, (uintptr_t)res);
    return res;
}

static int my_mprotect(void *addr, size_t len, int prot)
{
    log_event("SQ_TEST_MPROTECT_LOG", "mprotect", (uintptr_t)addr, len, (uint32_t)prot, UINT64_MAX);
    return real_mprotect(addr, len, prot);
}
