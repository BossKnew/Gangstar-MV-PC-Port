#include "ipc/session.hpp"
#include "ipc/user_data.hpp"
#include "mac/session_files.hpp"
#include "d3d12/renderer.hpp"
#include "media/playback.hpp"
#include "media/audio.hpp"
#include "frame_pacer.hpp"
#include <shlobj.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string_view>
#include <vector>

static_assert(sizeof(void*) == 8);
extern "C" HANDLE gmv_check(const wchar_t* path, size_t count, char* error, size_t capacity,
                            HANDLE* movie, unsigned prepare);
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {
std::wstring wide(std::string_view s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(n, 0);
    if (n)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}
std::string utf8(std::wstring_view s) {
    const int n =
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr,
                            nullptr);
    return out;
}
void print(std::wstring text, bool error = false) {
    text += L"\n";
    HANDLE h = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE)
        return;
    DWORD mode{}, written{};
    if (GetConsoleMode(h, &mode))
        WriteConsoleW(h, text.c_str(), static_cast<DWORD>(text.size()), &written, nullptr);
    else {
        auto line = utf8(text);
        std::fwrite(line.data(), 1, line.size(), error ? stderr : stdout);
    }
}
fs::path hostPath() {
    return win::executableDirectory() / L"GMV.AOT64.exe";
}

struct BundleError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct CheckedBundle {
    win::Handle exe, movie;
};
CheckedBundle checkBundle(const fs::path& dir, bool prepare = true) {
    char error[2048]{};
    const auto root = fs::absolute(dir);
    CheckedBundle bundle;
    bundle.exe.value = gmv_check(root.c_str(), root.native().size(), error, sizeof error,
                                 &bundle.movie.value, prepare);
    if (!bundle.exe.get())
        throw BundleError(*error ? error : "Invalid package path");
    return bundle;
}

// A headless check advances only through the title screen. No player input
// is synthesized during interactive play, and checks never open a save file.
class MenuCheck {
    unsigned titleFrames = 0, menuFrames = 0, changes = 0;
    bool advanced = false;
    uint64_t last = 0;
    std::vector<uint32_t> pixels;

  public:
    bool ready() const { return menuFrames >= 150 && changes >= 8; }

    wire::Input input(bool title) {
        if (!title || advanced || titleFrames < 70)
            return {};
        advanced = true;
        return {wire::InputKind::advanceTitle};
    }

    std::span<uint32_t> readback(const wire::Swap& swap, wire::Display display) {
        if (swap.phase == wire::Phase::title && ++titleFrames > 900)
            throw std::runtime_error("Title prompt timed out");
        if (swap.phase != wire::Phase::menu)
            return {};
        if (++menuFrames > 600)
            throw std::runtime_error("No moving menu background");
        pixels.resize(display.w * display.h);
        return pixels;
    }

    void checkScene(wire::Display display) {
        // Sample the street behind the buttons, away from the cursor.
        uint64_t hash = 14695981039346656037ull;
        unsigned lit = 0, samples = 0;
        for (unsigned y = display.h / 4; y < display.h * 3 / 4; y += 4)
            for (unsigned x = display.w / 3; x < display.w * 4 / 5; x += 4) {
                const auto color = pixels[y * display.w + x] & 0xffffff;
                ++samples;
                lit += (color & 0xe0e0e0) != 0;
                hash = (hash ^ color) * 1099511628211ull;
            }
        if (2 * lit > samples && last && last != hash)
            ++changes;
        last = hash;
    }
};

void play(const CheckedBundle& bundle, bool interactive) {
    const auto host = hostPath();
    if (!fs::is_regular_file(host))
        throw std::runtime_error("Keep GMV.AOT64.exe next to GangstarMV.exe.");
    const auto display =
        interactive ? mac::SessionFiles::loadDisplay(win::settingsDirectory() / L"saves") : wire::Display{};
    ipc::Session session;
    std::unique_ptr<gpu::Renderer> engine;
    std::unique_ptr<media::AudioOutput> audio;
    desktop::FramePacer pacer;
    desktop::FrameThread renderThread(THREAD_PRIORITY_HIGHEST), simulationThread;
    MenuCheck check;
    std::string report;
    bool closed = false, titlePrompt = false, enteredMenu = false;
    bool scene = false, label = false, menuLayer = false;
    unsigned draws = 0;
    uint32_t inputLeadUs = 0;
    wire::Phase phase = wire::Phase::startup;

    auto present = [&](gpu::WindowActivity activity, bool inputSent) {
        pacer.wait(engine->graphicsMode().fpsLimit, activity);
        engine->present(inputSent);
        closed = engine->closeRequested();
    };
    auto swap = [&](const wire::Swap& frame) {
        if (frame.phase < phase || unsigned(frame.phase) > unsigned(phase) + 1)
            throw std::runtime_error("Out of order engine swap");
        phase = frame.phase;
        engine->cameraMode(frame.camera != 0);
        auto pixels = interactive ? std::span<uint32_t>{} : check.readback(frame, engine->displayMode());
        engine->finishUI(pixels, frame);
        if (!pixels.empty() && scene && menuLayer)
            check.checkScene(engine->displayMode());
        if (interactive && phase == wire::Phase::title && !titlePrompt && scene && label) {
            engine->waitForTitleKey();
            titlePrompt = true;
        }
        if (phase == wire::Phase::menu && !enteredMenu) {
            engine->enterMenu(interactive);
            enteredMenu = true;
        }
        scene = label = menuLayer = false;
        draws = 0;

        const auto activity = interactive ? engine->windowActivity() : gpu::WindowActivity::foreground;
        const bool active = interactive && phase == wire::Phase::story && frame.camera &&
                            activity == gpu::WindowActivity::foreground && !closed;
        renderThread.update(GetCurrentThread(), active);
        simulationThread.update(session.simulationThread(), active);
        // Let the next simulation step overlap Present only for ordinary gameplay.
        const auto graphics = engine->graphicsMode();
        const bool overlap = active && !graphics.fg && engine->depthView() == gpu::DepthView::off;
        if (overlap)
            engine->waitForPresentSlot(pacer.queueBudget(graphics.fpsLimit));
        inputLeadUs = overlap ? pacer.prepareInput(graphics.fpsLimit) : 0;
        if (!inputLeadUs)
            present(activity, false);
    };

    session.run(
        host, bundle.exe.get(),
        [&](const wire::Packet& packet, uint32_t* reply) {
            if (packet.op == wire::Op::probe) {
                report.assign(packet.probe.guest, strnlen(packet.probe.guest, sizeof packet.probe.guest));
            } else if (engine && packet.op == wire::Op::audio) {
                if (!audio)
                    audio = std::make_unique<media::AudioOutput>(interactive, wire::Audio::rate);
                *reply = audio->queue(packet.audio);
            } else if (engine && packet.op == wire::Op::clear) {
                engine->clear(packet.clear, false);
            } else if (engine && packet.op == wire::Op::swap) {
                *reply = engine->capabilities().bits;
                swap(packet.swap);
            } else {
                throw std::runtime_error("Unexpected graphics operation");
            }
        },
        [&](const wire::Format& format) {
            engine = std::make_unique<gpu::Renderer>(false, false, interactive, gpu::Renderer::Mode::movie,
                                                     display);
            return engine->supportsFormat(format);
        },
        [&](bool muted) {
            auto frames = media::play(bundle.movie.get(), *engine, interactive, muted);
            engine->loading(true, false);
            return frames;
        },
        [&](const wire::UiBatch& batch, std::span<const uint8_t> bytes) {
            if (!engine || ++draws > wire::maxFrameDraws)
                throw std::runtime_error("Unexpected UI batch");
            scene |= batch.layer == wire::Layer::scene;
            menuLayer |= batch.menuLayer();
            label |= batch.format == wire::ImageFormat::alpha && batch.w > 1 && batch.indexCount >= 12;
            engine->drawUi(batch, bytes);
        },
        [&] { return closed || (!interactive && check.ready()); },
        [&] {
            engine->beginInput();
            auto event = interactive ? engine->nextInput() : check.input(phase == wire::Phase::title);
            return ipc::Session::FrameInput{event, inputLeadUs};
        },
        interactive,
        [&](const wire::Swap&) {
            if (inputLeadUs) {
                inputLeadUs = 0;
                present(gpu::WindowActivity::foreground, true);
            }
        });
    const bool success =
        interactive ? closed || report.find("milestone: menu quit") != std::string::npos
                    : check.ready() && report.find("milestone: original menu presented") != std::string::npos;
    if (!success)
        throw std::runtime_error("Game stopped unexpectedly. " + report);
}

void selfTest() {
    gpu::Renderer renderer(true, false);
    ipc::Session session;
    session.run(hostPath(), nullptr, [&](const wire::Packet& p, uint32_t* out) {
        if (p.op == wire::Op::draw)
            renderer.render(p.frame, out);
        else if (p.op == wire::Op::present)
            renderer.present();
    });
}

fs::path pick() {
    // End the picker's STA before Media Foundation starts on this thread in an MTA.
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        throw std::runtime_error("COM initialization failed");
    struct Scope {
        ~Scope() { CoUninitialize(); }
    } scope;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(
            CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) ||
        FAILED(dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                  FOS_DONTADDTORECENT)))
        throw std::runtime_error("Cannot open folder picker");
    dialog->SetTitle(L"选择你自己的 GangstarMV.app 文件夹");
    HRESULT hr = dialog->Show(nullptr);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    if (FAILED(hr) || FAILED(dialog->GetResult(&item)) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        throw std::runtime_error("Cannot read selected path");
    fs::path result(path);
    CoTaskMemFree(path);
    return result;
}

using win::settingsDirectory;

// The guest can report a controlled stop and exit successfully. Preserve
// the player's diagnostic even when launched without a console.
void logGameError(const char* reason) noexcept {
    try {
        const auto dir = settingsDirectory() / L"logs";
        fs::create_directories(dir);
        const auto path = dir / L"last-game-error.log";
        SYSTEMTIME now{};
        GetLocalTime(&now);
        char stamp[32]{};
        std::snprintf(stamp, sizeof stamp, "%04u-%02u-%02u %02u:%02u:%02u", now.wYear, now.wMonth, now.wDay,
                      now.wHour, now.wMinute, now.wSecond);
        std::ofstream log(path, std::ios::binary | std::ios::trunc);
        log << stamp << "  GangstarMV  IPC v" << wire::version << "  exit=2\n" << reason << '\n';
        if (log.flush())
            print(L"错误日志    " + path.native(), true);
    } catch (...) {
        // A missing or read-only profile must not mask the original error.
    }
}

int interactive(bool choose) {
    const auto settings = settingsDirectory();
    const auto file = settings / L"bundle-path.txt";
    fs::path saved, path;
    if (!choose) {
        std::ifstream in(file, std::ios::binary);
        std::string line;
        if (std::getline(in, line) && line.size() < 131072)
            saved = wide(line);
        path = win::findBundle(saved, win::executableDirectory(), settings.parent_path());
    }
    for (;;) {
        const bool picked = path.empty();
        if (picked)
            path = pick();
        if (path.empty())
            return 0;
        try {
            const auto bundle = checkBundle(path);
            fs::create_directories(settings / L"saves");
            fs::create_directories(settings / L"logs");
            // Only persist explicit choices. A copied player must discover its own adjacent bundle.
            if (picked && path != saved) {
                std::ofstream out(file, std::ios::binary | std::ios::trunc);
                out << utf8(path.native());
                if (!out.flush())
                    MessageBoxW(nullptr, L"未能保存原包路径。", L"GangstarMV", MB_OK | MB_ICONWARNING);
            }
            play(bundle, true);
            return 0;
        } catch (const BundleError& e) {
            if (MessageBoxW(nullptr, wide(e.what()).c_str(), L"原包检查未通过",
                            MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
                return 2;
            path.clear();
        }
    }
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    const std::wstring_view mode = argc > 1 ? argv[1] : L"";
    const bool launch = argc == 1 || (argc == 2 && mode == L"--choose");
    try {
        if (launch)
            return interactive(argc == 2);
        if (!GetStdHandle(STD_OUTPUT_HANDLE))
            AttachConsole(ATTACH_PARENT_PROCESS);
        if (argc == 3 && mode == L"--inspect") {
            checkBundle(argv[2], false);
            print(L"Verified Mac 1.0.0 (i386), menu, intro and 2,660 resource entries.");
        } else if (argc == 3 && mode == L"--verify-menu") {
            play(checkBundle(argv[2]), false);
            print(L"Intro, title and animated menu passed.");
        } else if (argc == 2 && mode == L"--self-test") {
            selfTest();
            print(L"Direct3D 12 and IPC passed.");
        } else {
            print(L"GangstarMV.exe [--choose | --inspect <GangstarMV.app> | "
                  L"--verify-menu <GangstarMV.app> | --self-test]");
            return mode == L"--help" ? 0 : 1;
        }
        return 0;
    } catch (const std::exception& e) {
        print(L"GangstarMV    " + wide(e.what()), true);
        if (launch) {
            logGameError(e.what());
            MessageBoxW(nullptr, wide(e.what()).c_str(), L"GangstarMV", MB_OK | MB_ICONERROR);
        }
        return 2;
    }
}
