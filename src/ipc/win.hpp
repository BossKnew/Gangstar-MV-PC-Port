#pragma once
#include <windows.h>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace win {
[[noreturn]] inline void fail(const char* what, DWORD code = GetLastError()) {
    throw std::system_error(static_cast<int>(code), std::system_category(), what);
}
struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, nullptr)) {}
    ~Handle() {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
    HANDLE get() const { return value; }
    HANDLE checked(const char* message) const {
        if (!value || value == INVALID_HANDLE_VALUE)
            fail(message);
        return value;
    }
};
struct View {
    void* ptr;
    View(HANDLE file, size_t size, DWORD access) : ptr(MapViewOfFile(file, access, 0, 0, size)) {
        if (!ptr)
            fail("MapViewOfFile");
    }
    ~View() { UnmapViewOfFile(ptr); }
    View(const View&) = delete;
    View& operator=(const View&) = delete;
};
inline void signal(HANDLE event) {
    if (!SetEvent(event))
        fail("SetEvent");
}
} // namespace win
