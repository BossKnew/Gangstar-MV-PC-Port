#pragma once
#include "ipc/win.hpp"
#include <filesystem>
#include <optional>
#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <cstdint>

namespace mac {
inline std::optional<uint32_t> resourceId(std::string_view path) {
    constexpr std::string_view dir = "/Game/GangstarMV.app/Contents/Resources";
    if (!path.starts_with(dir))
        return {};
    path.remove_prefix(dir.size());
    // The original concatenates the resource root with a bundle-relative
    // name that can already start with that root. Accept only these two forms.
    if (path.starts_with(dir))
        path.remove_prefix(dir.size());
    constexpr std::string_view prefix = "/_packMac/file";
    if (!path.starts_with(prefix) || !path.ends_with(".dat") || path.size() != prefix.size() + 10)
        return {};
    uint32_t n = 0;
    for (auto c : path.substr(prefix.size(), 6)) {
        if (c < '0' || c > '9')
            return {};
        n = 10 * n + (c - '0');
    }
    return n < 3392 ? std::optional<uint32_t>(n) : std::nullopt;
}
struct DatBytes {
    std::span<const uint8_t> bytes;
    std::shared_ptr<win::View> mapping;
};
// Repeated opens of one traffic/streetscape pack need separate cursors,
// but can share its already checked, read-only view. Retain at most 64 MiB
// of small mappings per session. Don't evict the street set for a large
// streaming track, or retain a failed lookup.
class DatCache {
    struct Entry {
        uint32_t id = UINT32_MAX;
        DatBytes data{};
    };
    std::array<Entry, 32> entries{};
    size_t next = 0;

  public:
    template <class Reader> std::optional<DatBytes> read(const Reader& reader, uint32_t id) {
        for (const auto& e : entries)
            if (e.id == id && !e.data.bytes.empty())
                return e.data;
        auto data = reader.read(id);
        if (data && data->bytes.size() <= 2 * 1024 * 1024) {
            entries[next] = {id, *data};
            next = (next + 1) % entries.size();
        }
        return data;
    }
};
class DatReader {
    static std::filesystem::path finalPath(HANDLE h) {
        std::wstring name(32768, L'\0');
        DWORD n =
            GetFinalPathNameByHandleW(h, name.data(), static_cast<DWORD>(name.size()), FILE_NAME_NORMALIZED);
        if (!n || n >= name.size())
            win::fail("GetFinalPathNameByHandle");
        name.resize(n);
        return name;
    }
    const std::filesystem::path dir;

  public:
    explicit DatReader(HANDLE checkedExe)
        : dir(finalPath(checkedExe).parent_path().parent_path() / L"Resources" / L"_packMac") {}
    std::optional<DatBytes> read(uint32_t id) const {
        if (id >= 3392)
            throw std::runtime_error("Unknown pack entry");
        auto path = dir / (L"file" + std::to_wstring(1000000 + id).substr(1) + L".dat");
        win::Handle f(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (f.get() == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND)
            return {};
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(f.checked("Open DAT"), &info))
            win::fail("Inspect DAT");
        if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY) ||
            info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > 20 * 1024 * 1024 ||
            finalPath(f.get()) != path)
            throw std::runtime_error("Invalid DAT path or size");
        // Startup opens hundreds of files just to inspect a short header.
        // Page in only the bytes accessed by the guest.
        win::Handle map(CreateFileMappingW(f.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
        auto view = std::make_shared<win::View>(map.checked("Map DAT"), info.nFileSizeLow, FILE_MAP_READ);
        return DatBytes{{static_cast<const uint8_t*>(view->ptr), info.nFileSizeLow}, std::move(view)};
    }
};

struct DatStream : DatBytes {
    uint32_t pos = 0;
    bool eof = false;
    bool seek(int32_t offset, uint32_t origin) {
        int64_t next = origin == 0 ? 0 : origin == 1 ? pos : static_cast<int64_t>(bytes.size());
        next += offset;
        if (origin > 2 || next < 0 || next > INT32_MAX)
            return false;
        pos = static_cast<uint32_t>(next);
        eof = false;
        return true;
    }
    // Positional reads by a resource worker leave the buffered stream alone.
    std::span<const uint8_t> readAt(uint64_t offset, uint32_t count) const {
        if (offset >= bytes.size())
            return {};
        const auto start = static_cast<size_t>(offset);
        return bytes.subspan(start, std::min<size_t>(count, bytes.size() - start));
    }
    uint32_t take(uint64_t count) {
        const auto len =
            static_cast<uint32_t>(std::min<uint64_t>(count, pos < bytes.size() ? bytes.size() - pos : 0));
        if (len < count)
            eof = true;
        pos += len;
        return len;
    }
};
} // namespace mac
