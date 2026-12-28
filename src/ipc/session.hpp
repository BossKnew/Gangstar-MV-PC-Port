#pragma once
#include "ipc/win.hpp"
#include "ipc/wire.hpp"
#include <filesystem>
#include <functional>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ipc {
// Only these inherited handles are exposed to the child. No persistent mapping
// names or public command channels are required.
class Session {
    win::Handle memory{
        CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, wire::sectionBytes, nullptr)};
    win::Handle request{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    win::Handle reply{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    win::View view{memory.checked("CreateFileMapping"), wire::sectionBytes, FILE_MAP_WRITE};
    std::optional<win::Handle> mainThread;

    win::Handle launch(const std::filesystem::path& host, HANDLE file, bool persist) {
        std::wstring args =
            L"\"" + host.native() + L"\" " + (file ? (persist ? L"play" : L"menu") : L"fixture");
        std::vector<win::Handle> copies;
        std::vector<HANDLE> inherited;
        auto append = [&](HANDLE h, DWORD access = 0) {
            HANDLE copy = nullptr;
            if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &copy, access, TRUE,
                                 access ? 0 : DUPLICATE_SAME_ACCESS))
                win::fail("DuplicateHandle");
            copies.emplace_back(copy);
            inherited.push_back(copy);
            args += L" " + std::to_wstring(reinterpret_cast<uintptr_t>(copy));
        };
        append(memory.get());
        append(request.checked("request event"), EVENT_MODIFY_STATE);
        append(reply.checked("reply event"), SYNCHRONIZE);
        append(GetCurrentProcess(), SYNCHRONIZE);
        if (file)
            append(file);
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<uint8_t> storage(size);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof startup;
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size))
            win::fail("InitializeProcThreadAttributeList");
        struct Guard {
            LPPROC_THREAD_ATTRIBUTE_LIST attributes;
            ~Guard() { DeleteProcThreadAttributeList(attributes); }
        } guard{startup.lpAttributeList};
        if (!UpdateProcThreadAttribute(guard.attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       inherited.data(), inherited.size() * sizeof(HANDLE), nullptr, nullptr))
            win::fail("handle list");
        PROCESS_INFORMATION pi{};
        // A console host launched by the GUI player would otherwise open its own window.
        DWORD flags = EXTENDED_STARTUPINFO_PRESENT;
        if (!GetConsoleCP())
            flags |= CREATE_NO_WINDOW;
        if (!CreateProcessW(host.c_str(), args.data(), nullptr, nullptr, TRUE, flags, nullptr,
                            host.parent_path().c_str(), &startup.StartupInfo, &pi))
            win::fail("CreateProcess GMV host");
        mainThread.emplace(pi.hThread);
        return win::Handle(pi.hProcess);
    }

  public:
    HANDLE simulationThread() const { return mainThread ? mainThread->get() : nullptr; }
    using FormatQuery = std::function<bool(const wire::Format&)>;
    using DrawUi = std::function<void(const wire::UiBatch&, std::span<const uint8_t>)>;
    using PlayIntro = std::function<uint32_t(bool)>;
    struct FrameInput {
        wire::Input event;
        uint32_t leadUs;
    };
    template <class Handler>
    void run(const std::filesystem::path& host, HANDLE file, Handler handle, FormatQuery query = {},
             PlayIntro play = {}, DrawUi draw = {}, std::function<bool()> finish = {},
             std::function<FrameInput()> input = {}, bool persist = false,
             std::function<void(const wire::Swap&)> afterSwapReply = {}) {
        if (file && !(query && play && draw && input))
            throw std::runtime_error("Game session requires all callbacks");
        if (persist && !file)
            throw std::runtime_error("Only interactive play supports saved progress");
        auto child = launch(host, file, persist);
        std::vector<uint8_t> upload;
        std::unique_ptr<wire::UiBatch[]> local;
        std::exception_ptr deferredFailure;
        HANDLE events[] = {request.get(), child.get()};
        auto& packet = *static_cast<wire::Packet*>(view.ptr);
        uint32_t extra = 0;
        bool ready = false;
        bool inGame = false, hasTarget = false;
        wire::Display display{};
        try {
            for (uint32_t seq = 0;; seq++) {
                // The desktop thread owns the swap chain window. Continue
                // dispatching messages during guest-side resource loading.
                DWORD status = WAIT_TIMEOUT;
                const auto start = GetTickCount64();
                const DWORD budget = play ? 60000u : 30000u;
                for (;;) {
                    const auto elapsed = GetTickCount64() - start;
                    if (elapsed >= budget) {
                        status = WAIT_TIMEOUT;
                        break;
                    }
                    const auto remaining = static_cast<DWORD>(budget - elapsed);
                    status = play ? MsgWaitForMultipleObjectsEx(2, events, remaining, QS_ALLINPUT,
                                                                MWMO_INPUTAVAILABLE)
                                  : WaitForMultipleObjects(2, events, FALSE, remaining);
                    if (status != WAIT_OBJECT_0 + 2)
                        break;
                    MSG msg{};
                    for (unsigned n = 0; n < 128 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++n) {
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                }
                if (status != WAIT_OBJECT_0) {
                    if (status == WAIT_TIMEOUT)
                        throw std::runtime_error("host timed out");
                    DWORD code = 0;
                    if (play && GetExitCodeProcess(child.get(), &code))
                        throw std::runtime_error("guest exited before reply, code=" + std::to_string(code));
                    throw std::runtime_error("host exited before reply");
                }
                // An early draw or swap acknowledgement released the shared section.
                // Reject the next request only once we own it again.
                if (deferredFailure)
                    std::rethrow_exception(deferredFailure);
                // Snapshot header and payload before inspecting offsets, lengths or vertices.
                const wire::Packet snapshot = packet;
                const bool wantsFormat = query && file && seq == 1 && snapshot.op == wire::Op::format;
                const bool opening = play && ready && seq == 2 && snapshot.op == wire::Op::intro;
                const bool engine =
                    inGame && seq < UINT32_MAX &&
                    (snapshot.op == wire::Op::clear ||
                     (hasTarget && (snapshot.op == wire::Op::swap || (draw && snapshot.op == wire::Op::ui))));
                const bool audio = inGame && snapshot.op == wire::Op::audio;
                const auto op = audio         ? wire::Op::audio
                                : engine      ? snapshot.op
                                : opening     ? wire::Op::intro
                                : wantsFormat ? wire::Op::format
                                              : wire::requestAt(file != nullptr, seq - extra);
                if (!wire::valid(snapshot, op, seq))
                    throw std::runtime_error("host protocol mismatch");
                if (audio) {
                    if (snapshot.audio.queued)
                        throw std::runtime_error("Unexpected audio reply");
                    handle(snapshot, &packet.audio.queued);
                    ++extra;
                } else if (engine) {
                    if (op == wire::Op::ui) {
                        const auto count = snapshot.payload / static_cast<uint32_t>(sizeof(wire::UiBatch));
                        const auto tail = static_cast<const uint8_t*>(view.ptr) + sizeof(wire::Packet);
                        if (!local)
                            local = std::make_unique_for_overwrite<wire::UiBatch[]>(wire::maxUiDraws);
                        for (uint32_t i = 0; i < count; ++i)
                            if (!wire::readDraw(local[i], tail + i * sizeof(wire::UiBatch)))
                                throw std::runtime_error("Invalid guest UI batch");
                        if (count > 1) {
                            // readDraw has bounded and copied every stream. No
                            // shared bytes are needed again for cached draws.
                            // Overlap validation with gathering the next group.
                            ++extra;
                            win::signal(reply.get());
                            try {
                                for (uint32_t i = 0; i < count; ++i)
                                    if (!local[i].valid(count, display))
                                        throw std::runtime_error("Invalid cached UI batch");
                                for (uint32_t i = 0; i < count; ++i)
                                    draw(local[i], {});
                            } catch (...) {
                                deferredFailure = std::current_exception();
                            }
                            continue;
                        }
                        const auto& batch = local[0];
                        if (!batch.valid(1, display))
                            throw std::runtime_error("Invalid guest UI batch");
                        if (upload.size() < batch.dataBytes)
                            upload.resize(batch.dataBytes);
                        if (batch.dataBytes)
                            std::memcpy(upload.data(), tail + sizeof batch, batch.dataBytes);
                        // Uploads can take a driver allocation. Release the
                        // producer as soon as all shared bytes are private,
                        // just as for a group of texture-cache hits.
                        ++extra;
                        win::signal(reply.get());
                        try {
                            draw(batch, std::span<const uint8_t>(upload.data(), batch.dataBytes));
                        } catch (...) {
                            deferredFailure = std::current_exception();
                        }
                        continue;
                    } else {
                        if (op == wire::Op::clear) {
                            display = snapshot.clear.display;
                        }
                        if (op == wire::Op::swap && (snapshot.swap.stop || snapshot.swap.inputLeadUs ||
                                                     snapshot.swap.capabilities.bits ||
                                                     snapshot.swap.input.kind != wire::InputKind::none ||
                                                     !snapshot.swap.input.look.empty()))
                            throw std::runtime_error("Unexpected engine phase");
                        handle(snapshot, op == wire::Op::swap ? &packet.swap.capabilities.bits : packet.rgba);
                        if (op == wire::Op::swap && finish)
                            packet.swap.stop = finish() ? 1u : 0u;
                        if (op == wire::Op::swap && input && !packet.swap.stop &&
                            snapshot.swap.phase >= wire::Phase::title) {
                            const auto sample = input();
                            packet.swap.input = sample.event;
                            packet.swap.inputLeadUs = sample.leadUs;
                        }
                    }
                    hasTarget = op != wire::Op::swap;
                    ++extra;
                } else if (opening) {
                    if (snapshot.intro.completedFrames)
                        throw std::runtime_error("unexpected movie response");
                    packet.intro.completedFrames = play(snapshot.intro.muted != 0);
                    inGame = packet.intro.completedFrames == 220;
                    ++extra;
                } else if (wantsFormat) {
                    if (snapshot.supported)
                        throw std::runtime_error("unexpected format response");
                    packet.supported = query(snapshot.format) ? 1 : 0;
                    ready =
                        packet.supported == 1 && wire::Display{snapshot.format.w, snapshot.format.h}.valid();
                    ++extra;
                } else if (op != wire::Op::done && op != wire::Op::hello) {
                    handle(snapshot, packet.rgba);
                    if (op == wire::Op::probe)
                        inGame = false;
                }
                win::signal(reply.get());
                // The guest may now simulate until its next synchronous request.
                // Only the private snapshot remains ours during presentation.
                if (op == wire::Op::swap && afterSwapReply) {
                    try {
                        afterSwapReply(snapshot.swap);
                    } catch (...) {
                        deferredFailure = std::current_exception();
                    }
                }
                if (op == wire::Op::done)
                    break;
            }
            DWORD code = 0;
            if (WaitForSingleObject(child.get(), 5000) != WAIT_OBJECT_0 ||
                !GetExitCodeProcess(child.get(), &code) || code != 0)
                throw std::runtime_error("host exit failed");
        } catch (...) {
            // Wake the host with a rejected response, even during a GPU error.
            packet.signature = 0;
            SetEvent(reply.get());
            WaitForSingleObject(child.get(), 2000);
            throw;
        }
    }
};
} // namespace ipc
