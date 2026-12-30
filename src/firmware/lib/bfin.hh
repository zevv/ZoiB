#pragma once

namespace bfin {
inline unsigned irq_save()
{
    unsigned mask;
    __asm__ volatile("cli %0;" : "=d"(mask) :: "memory");
    return mask;
}

inline void irq_restore(unsigned mask)
{
    __asm__ volatile("sti %0;" :: "d"(mask) : "memory");
}

class irq_guard {
    unsigned mask = irq_save();
public:
    irq_guard() = default;
    irq_guard(const irq_guard &) = delete;
    irq_guard &operator=(const irq_guard &) = delete;
    ~irq_guard() { irq_restore(mask); }
};

inline unsigned cycles()
{
    unsigned n;
    __asm__ volatile("%0 = CYCLES;" : "=d"(n) :: "memory");
    return n;
}

inline void barrier() { __asm__ volatile("ssync;" ::: "memory"); }

// Stock SDRAM is write-through. Complete stores before invalidating I-cache.
inline void sync_code(unsigned addr, unsigned n)
{
    barrier();
    for (unsigned line = addr & ~31u; line < addr + n; line += 32)
        __asm__ volatile("iflush [%0];" :: "a"(line) : "memory");
    __asm__ volatile("ssync; csync;" ::: "memory");
}
}
