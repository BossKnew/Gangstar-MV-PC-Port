#pragma once
#include "ipc/win.hpp"
#include <filesystem>

namespace win {
inline std::filesystem::path executableDirectory() {
    std::wstring path(32768, L'\0');
    const auto n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n == path.size())
        fail("GetModuleFileName");
    path.resize(n);
    return std::filesystem::path(path).parent_path();
}

inline std::filesystem::path gameDirectory() {
    // The desktop and host have different working directories. Keep the
    // profile at the project root, outside the disposable build tree.
    const auto bin = executableDirectory();
    const auto output = bin.parent_path();
    if (output.filename() == L"out" &&
        std::filesystem::is_regular_file(output.parent_path() / L"CMakeLists.txt"))
        return output.parent_path();
    return bin; // Standalone distribution.
}

inline std::filesystem::path settingsDirectory() {
    return gameDirectory() / L"UserData";
}

// Resolve a double-click independently of the shortcut's working directory.
// This locates candidates only. The player still verifies the entire bundle.
inline std::filesystem::path findBundle(const std::filesystem::path& saved,
                                        const std::filesystem::path& bin,
                                        const std::filesystem::path& game) {
    for (const auto& path : {saved, bin / L"GangstarMV.app", game / L"GangstarMV.app",
                             game.parent_path() / L"GangstarMV.app"}) {
        std::error_code ec;
        if (path.is_absolute() && std::filesystem::is_regular_file(path / L"Contents/MacOS/GangstarMV", ec))
            return path;
    }
    return {};
}
} // namespace win
