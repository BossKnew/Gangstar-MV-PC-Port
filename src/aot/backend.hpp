#pragma once
#include <cstdint>
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace guest {
inline constexpr uint32_t stack = 0x30000000, stackSize = 1024 * 1024;
inline constexpr uint32_t heap = 0x20000000, heapSize = 248 * 1024 * 1024;
inline constexpr uint32_t returned = 0x40000000, external = 0x50000000, gap = 4096;
// Gate addresses are guest PCs, including for host-supplied leaf functions.
inline constexpr uint32_t fpReturn = returned + gap, copyFn = fpReturn + gap;
inline constexpr uint32_t tellFn = copyFn + 128, compareFn = copyFn + 256, minFn = copyFn + 512;
inline constexpr uint32_t readable = 1, writable = 2;

enum class Reg { eax, ebx, ecx, edx, esi, edi, ebp, esp };
enum class Stop { returnedToHost, import, budget };
struct Exit {
    Stop why;
    uint32_t pc;
};

// Shared with enter.asm. Store only guest state across thread switches.
struct alignas(16) Context {
    uint32_t regs[8]{}, pc{}, flags{2};
    uint8_t* base{};
    uint32_t fx[128]{0x037f, 0, 0, 0, 0, 0, 0x1f80}; // FXSAVE, empty x87 stack
    uint32_t remaining{};
    int32_t direction = 1; // Scratch for string instructions, derived from EFLAGS.DF on entry.
    uint32_t reserved[2]{};
};
static_assert(sizeof(void*) == 8 && offsetof(Context, pc) == 32 && offsetof(Context, flags) == 36 &&
              offsetof(Context, base) == 40 && offsetof(Context, fx) == 48 &&
              offsetof(Context, remaining) == 560 && offsetof(Context, direction) == 564);

class Backend {
    struct Release {
        void operator()(uint8_t* p) const { VirtualFree(p, 0, MEM_RELEASE); }
    };
    Context state;
    std::unique_ptr<uint8_t, Release> reservation;
    struct Region {
        uint32_t size, protection;
    };
    std::map<uint32_t, Region> regions;
    bool sealed = false;
    uint8_t reserved[7]{};
    uint8_t* address(uint64_t addr, size_t len, bool writing = false) const;
    uint8_t* require(uint64_t addr, size_t len, bool writing = false) const;

  public:
    Backend();
    void map(uint32_t base, uint32_t size, uint32_t protection);
    void seal();
    bool tryRead(uint64_t addr, void* out, size_t n) const;
    // Borrow a checked, contiguous attribute stream for one synchronous
    // draw. No guest code runs or changes its mapping while it is gathered.
    const uint8_t* readPointer(uint64_t addr, size_t n) const { return address(addr, n); }
    void read(uint64_t addr, void* out, size_t n) const;
    void write(uint64_t addr, const void* in, size_t n);
    void move(uint32_t dst, uint32_t src, uint32_t n);
    void fill(uint32_t dst, uint8_t value, uint32_t n);
    uint32_t reg(Reg r) const { return state.regs[static_cast<unsigned>(r)]; }
    void set(Reg r, uint32_t value) { state.regs[static_cast<unsigned>(r)] = value; }
    void save(Context& dst) const { dst = state; }
    void restore(const Context& src) {
        state = src;
        state.base = reservation.get();
    }
    Exit run(uint32_t pc, uint32_t budget);
};
} // namespace guest
