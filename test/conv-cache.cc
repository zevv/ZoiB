/* Blackfin data cache model for test/conv.cc: 16 KiB, two-way LRU, 32-byte
 * lines. Compile without -fsanitize=thread. The instrumented engine calls
 * these hooks; only accesses inside the watched range count. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

constexpr int LINE = 5, SETS = 16384 >> (LINE + 1);
static uintptr_t lo, hi, tag[SETS][2];
static unsigned char lru[SETS];
static unsigned long fills;
int cache_on;

void cache_watch(const void *p, size_t size)
{
    lo = (uintptr_t)p;
    hi = lo + size;
    memset(tag, 0xff, sizeof tag);
}

unsigned long cache_fills(void)
{
    unsigned long f = fills;
    fills = 0;
    return f;
}

static void touch(const void *p)
{
    uintptr_t a = (uintptr_t)p;
    if (!cache_on || a < lo || a >= hi)
        return;
    uintptr_t l = a >> LINE;
    int s = l % SETS;
    if (tag[s][0] == l) { lru[s] = 1; return; }
    if (tag[s][1] == l) { lru[s] = 0; return; }
    tag[s][lru[s]] = l;
    lru[s] ^= 1;
    ++fills;
}

static void range(const void *p, size_t n)
{
    for (size_t i = 0; i < n; i += 4)
        touch((const char *)p + i);
}

extern "C" {
#define HOOKS(n) \
    void __tsan_read##n(void *a) { touch(a); } \
    void __tsan_write##n(void *a) { touch(a); } \
    void __tsan_unaligned_read##n(void *a) { touch(a); } \
    void __tsan_unaligned_write##n(void *a) { touch(a); }
HOOKS(1) HOOKS(2) HOOKS(4) HOOKS(8) HOOKS(16)
void __tsan_read_range(void *a, long n) { range(a, n); }
void __tsan_write_range(void *a, long n) { range(a, n); }
void __tsan_init(void) {}
void __tsan_func_entry(void *p) { (void)p; }
void __tsan_func_exit(void) {}

void *__tsan_memset(void *d, int c, size_t n)
{
    range(d, n);
    return memset(d, c, n);
}

void *__tsan_memcpy(void *d, const void *s, size_t n)
{
    range(s, n);
    range(d, n);
    return memcpy(d, s, n);
}

void *__tsan_memmove(void *d, const void *s, size_t n)
{
    range(s, n);
    range(d, n);
    return memmove(d, s, n);
}
}
