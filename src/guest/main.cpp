#include "ipc/win.hpp"
#include "ipc/wire.hpp"
#include "gl/fixture.hpp"
#include "mac/image.hpp"
#include "guest/guest.hpp"
#include "ipc/user_data.hpp"
#include <cstdio>
#include <string_view>

namespace {
HANDLE parseHandle(const wchar_t* str) {
    wchar_t* end = nullptr;
    const auto n = std::wcstoull(str, &end, 10);
    if (!n || *end || n > UINTPTR_MAX)
        throw std::runtime_error("bad inherited handle");
    return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(n));
}

wire::Probe runGame(HANDLE file, const guest::Query& query, const guest::PlayIntro& play,
                    const guest::Submit& submit, const guest::DrawUi& draw, const guest::PlayAudio& audio,
                    bool persist) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 64 * 1024 * 1024)
        throw std::runtime_error("unexpected executable size");
    win::Handle map(CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr));
    const auto n = static_cast<size_t>(size.QuadPart);
    win::View view(map.checked("read-only image mapping"), n, FILE_MAP_READ);
    std::span bytes(static_cast<const uint8_t*>(view.ptr), n);
    auto image = mac::parse(bytes);
    image.fileBytes(bytes, image.entry, 1);
    const auto saves = persist ? win::settingsDirectory() / L"saves" : std::filesystem::path{};
    auto report = guest::run(image, bytes, query, play, submit, mac::DatReader(file), draw, audio, saves);
    wire::Probe result{};
    std::snprintf(result.guest, sizeof result.guest, "%s", report.c_str());
    return result;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 6 && argc != 7)
            throw std::runtime_error("Use GangstarMV.exe to launch this host");
        std::wstring_view mode = argv[1];
        win::Handle memory(parseHandle(argv[2])), request(parseHandle(argv[3])), reply(parseHandle(argv[4])),
            parent(parseHandle(argv[5]));
        win::View data(memory.get(), wire::sectionBytes, FILE_MAP_WRITE);
        auto& p = *static_cast<wire::Packet*>(data.ptr);
        auto complete = [&](wire::Op op, uint32_t seq) {
            const HANDLE events[] = {reply.get(), parent.get()};
            if (WaitForMultipleObjects(2, events, FALSE, 30000) != WAIT_OBJECT_0)
                throw std::runtime_error("renderer exited or timed out");
            if (!wire::valid(p, op, seq))
                throw std::runtime_error("invalid reply");
        };
        auto send = [&](wire::Op op, uint32_t seq) {
            win::signal(request.get());
            complete(op, seq);
        };
        wire::begin(p, wire::Op::hello, 0);
        send(wire::Op::hello, 0);
        uint32_t seq = 1;
        if ((mode == L"menu" || mode == L"play") && argc == 7) {
            win::Handle exe(parseHandle(argv[6]));
            auto play = [&](uint32_t w, uint32_t h, bool muted) {
                wire::begin(p, wire::Op::intro, seq);
                p.intro = {w, h, muted};
                send(wire::Op::intro, seq++);
                return p.intro.completedFrames == 220;
            };
            auto tail = static_cast<uint8_t*>(data.ptr) + sizeof(wire::Packet);
            uint32_t queued = 0;
            wire::Display display{};
            // Clear has no return value and the desktop reads only the
            // header. Fill the disjoint draw tail while it finishes the
            // previous Present. Retire the reply before reusing the header.
            bool pendingClear = false;
            auto finishClear = [&] {
                if (pendingClear) {
                    complete(wire::Op::clear, seq - 1);
                    pendingClear = false;
                }
            };
            auto flushDraws = [&] {
                finishClear();
                if (!queued)
                    return;
                wire::begin(p, wire::Op::ui, seq);
                p.payload = queued * static_cast<uint32_t>(sizeof(wire::UiBatch));
                send(wire::Op::ui, seq++);
                queued = 0;
            };
            const auto report = runGame(
                exe.get(),
                [&](const wire::Format& fmt) {
                    finishClear();
                    wire::begin(p, wire::Op::format, seq);
                    p.format = fmt;
                    send(wire::Op::format, seq++);
                    return p.supported == 1;
                },
                play,
                [&](wire::Op op, const wire::Clear& clear, const wire::Swap& swap) {
                    flushDraws();
                    if (op == wire::Op::clear)
                        display = clear.display;
                    wire::begin(p, op, seq);
                    p.clear = clear;
                    p.swap = swap;
                    if (op == wire::Op::clear) {
                        pendingClear = true;
                        ++seq;
                        win::signal(request.get());
                        return wire::Swap{};
                    }
                    send(op, seq++);
                    return p.swap;
                },
                [&](const wire::UiBatch& batch, std::span<const uint8_t> dataBytes) {
                    if (!batch.valid(1, display) || batch.dataBytes != dataBytes.size())
                        throw std::runtime_error("Invalid guest UI batch");
                    // Uploads occupy the rest of the tail and must become
                    // visible before a later draw can refer to that revision.
                    if (batch.dataBytes)
                        flushDraws();
                    if (!wire::writeDraw(tail + queued * sizeof batch, batch))
                        throw std::runtime_error("Oversized guest draw");
                    ++queued;
                    if (batch.dataBytes)
                        std::memcpy(tail + sizeof batch, dataBytes.data(), batch.dataBytes);
                    if (batch.dataBytes || queued == wire::maxUiDraws)
                        flushDraws();
                },
                [&](const wire::Audio& block) {
                    // Pending UI draws live in the separate section tail.
                    finishClear();
                    wire::begin(p, wire::Op::audio, seq);
                    p.audio = block;
                    send(wire::Op::audio, seq++);
                    return p.audio.queued;
                },
                mode == L"play");
            flushDraws();
            wire::begin(p, wire::Op::probe, seq);
            p.probe = report;
            send(wire::Op::probe, seq++);
        } else if (mode == L"fixture" && argc == 6) {
            for (uint32_t frame = 1; frame <= wire::testFrames; frame++) {
                wire::begin(p, wire::Op::draw, seq);
                fixture::build(p.frame, frame);
                send(wire::Op::draw, seq++);
                fixture::Mismatch mismatch{};
                if (!fixture::matches(p, &mismatch)) {
                    std::fprintf(stderr, "GMV.AOT64: frame %u at (%u,%u) expected %08x, read %08x\n", frame,
                                 mismatch.x, mismatch.y, mismatch.expected, mismatch.actual);
                    throw std::runtime_error("D3D12 pixel mismatch");
                }
                // The readback must have reached this process before presenting this frame.
                wire::begin(p, wire::Op::present, seq);
                send(wire::Op::present, seq++);
            }
        } else
            throw std::runtime_error("invalid mode");
        wire::begin(p, wire::Op::done, seq);
        send(wire::Op::done, seq);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "GMV host: %s\n", e.what());
        return 2;
    }
}
