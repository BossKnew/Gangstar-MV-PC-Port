#include "aot/backend.hpp"
#include <sstream>
#include <algorithm>

namespace guest {
extern "C" void GmvEnter(Context*);
extern "C" const uint8_t GmvCode[];
extern "C" const uint8_t GmvEnd[];
extern "C" const uint32_t GmvIndex[];

Backend::Backend()
    : reservation(static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100010000ull, MEM_RESERVE, PAGE_NOACCESS))) {
    if (!reservation)
        throw std::bad_alloc();
    state.base = reservation.get();
    map(heap, heapSize, readable | writable);
    map(stack, stackSize, readable | writable);
}

void Backend::map(uint32_t start, uint32_t size, uint32_t protection) {
    // Guest executability is represented solely by the immutable AOT index.
    // A trailing guard catches an access straddling the end of the 4 GiB window.
    const uint64_t end = uint64_t(start) + size;
    auto it = regions.lower_bound(start);
    if (!size || !start || (start | size) % 4096 || end > 0x100000000ull || !(protection & readable) ||
        (sealed && protection != (readable | writable)) || (it != regions.end() && it->first < end) ||
        (it != regions.begin() && uint64_t(std::prev(it)->first) + std::prev(it)->second.size > start))
        throw std::runtime_error("invalid AOT guest mapping");
    if (!VirtualAlloc(state.base + start, size, MEM_COMMIT, PAGE_READWRITE))
        throw std::bad_alloc();
    regions.emplace(start, Region{size, protection});
}

void Backend::seal() {
    for (auto [start, region] : regions)
        if (!(region.protection & writable)) {
            DWORD old{};
            if (!VirtualProtect(state.base + start, region.size, PAGE_READONLY, &old))
                throw std::runtime_error("cannot seal AOT guest image");
        }
    sealed = true;
}

uint8_t* Backend::address(uint64_t addr, size_t len, bool writing) const {
    if (addr > UINT32_MAX)
        return nullptr;
    if ((addr - heap < heapSize && len <= heapSize - (addr - heap)) ||
        (addr - stack < stackSize && len <= stackSize - (addr - stack)))
        return state.base + addr;
    auto it = regions.upper_bound(static_cast<uint32_t>(addr));
    if (it == regions.begin())
        return nullptr;
    --it;
    const auto offset = addr - it->first;
    if (offset >= it->second.size || len > it->second.size - offset ||
        (sealed && writing && !(it->second.protection & writable)))
        return nullptr;
    return state.base + addr;
}

uint8_t* Backend::require(uint64_t addr, size_t n, bool writing) const {
    if (auto p = address(addr, n, writing))
        return p;
    std::ostringstream s;
    s << "AOT " << (writing ? "write" : "read") << " outside guest memory at 0x" << std::hex << addr;
    throw std::runtime_error(s.str());
}

bool Backend::tryRead(uint64_t a, void* out, size_t n) const {
    if (!n)
        return true;
    auto p = address(a, n);
    if (!p)
        return false;
    std::memcpy(out, p, n);
    return true;
}
void Backend::read(uint64_t a, void* out, size_t n) const {
    if (n)
        std::memcpy(out, require(a, n), n);
}
void Backend::write(uint64_t a, const void* in, size_t n) {
    if (n)
        std::memcpy(require(a, n, true), in, n);
}
void Backend::move(uint32_t dst, uint32_t src, uint32_t n) {
    if (n)
        std::memmove(require(dst, n, true), require(src, n), n);
}
void Backend::fill(uint32_t dst, uint8_t value, uint32_t n) {
    if (n)
        std::memset(require(dst, n, true), value, n);
}

namespace {
// The generated leaf code uses the host call frame of GmvEnter. Report a
// fault at the guest PC and abandon this session, never retry a native fault.
struct Trap {
    uint32_t error, pc;
    uint64_t address;
};
int trap(EXCEPTION_POINTERS* e, Context* state, Trap* out) {
    auto r = e->ExceptionRecord;
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION && r->ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        r->ExceptionCode != EXCEPTION_INT_OVERFLOW && r->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION)
        return EXCEPTION_CONTINUE_SEARCH;
    out->error = r->ExceptionCode;
    const auto off = reinterpret_cast<uintptr_t>(r->ExceptionAddress) - reinterpret_cast<uintptr_t>(GmvCode);
    out->pc = static_cast<uint32_t>(e->ContextRecord->R11);
    if (off < reinterpret_cast<uintptr_t>(GmvEnd) - reinterpret_cast<uintptr_t>(GmvCode)) {
        for (uint32_t i = 0; i < 0x5ef000; ++i) {
            if (GmvIndex[i] > off)
                break;
            if (GmvIndex[i])
                out->pc = i;
        }
    }
    if (r->NumberParameters >= 2)
        out->address = r->ExceptionInformation[1] - reinterpret_cast<uintptr_t>(state->base);
    return EXCEPTION_EXECUTE_HANDLER;
}
Trap enter(Context* state) {
    Trap t{};
    __try {
        GmvEnter(state);
    } __except (trap(GetExceptionInformation(), state, &t)) {
    }
    return t;
}
} // namespace

Exit Backend::run(uint32_t pc, uint32_t budget) {
    if (!sealed || !budget)
        throw std::logic_error("AOT session is not ready");
    state.pc = pc;
    state.remaining = budget;
    const auto t = enter(&state);
    if (t.error) {
        std::ostringstream s;
        s << "AOT fault 0x" << std::hex << t.error << " pc=0x" << t.pc << " address=0x" << t.address;
        throw std::runtime_error(s.str());
    }
    if (state.pc == returned)
        return {Stop::returnedToHost, state.pc};
    if (state.pc >= external && state.pc % gap == 0)
        return {Stop::import, state.pc};
    if (!state.remaining)
        return {Stop::budget, state.pc};
    std::ostringstream s;
    s << "untranslated AOT target pc=0x" << std::hex << state.pc << " from 0x" << pc << " sp=0x"
      << reg(Reg::esp);
    throw std::runtime_error(s.str());
}
} // namespace guest
