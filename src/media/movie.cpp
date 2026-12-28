#include "media/movie.hpp"
#include "ipc/win.hpp"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <cstdio>
#include <stdexcept>

namespace media {
using Microsoft::WRL::ComPtr;
namespace {
constexpr auto videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr auto audioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
void check(HRESULT hr, const char* action) {
    if (FAILED(hr)) {
        char error[192];
        std::snprintf(error, sizeof error, "%s (Media Foundation 0x%08lx)", action,
                      static_cast<unsigned long>(hr));
        throw std::runtime_error(error);
    }
}
struct Apartment {
    Apartment() { check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx"); }
    ~Apartment() { CoUninitialize(); }
};
struct Foundation {
    Foundation() { check(MFStartup(MF_VERSION, MFSTARTUP_LITE), "MFStartup"); }
    ~Foundation() { MFShutdown(); }
};
} // namespace
struct Movie::Impl {
    Apartment com;
    Foundation mf;
    ComPtr<IMFSourceReader> reader;
    std::vector<int16_t> track;
    bool ended = false;
    int64_t last = INT64_MIN;

    explicit Impl(HANDLE file) {
        // Consume only the bytes held by Rust's checked read-only handle.
        // The decoder never resolves a guest-supplied path or URL.
        LARGE_INTEGER n{};
        if (!GetFileSizeEx(file, &n) || n.QuadPart != 1518478)
            throw std::runtime_error("intro size mismatch");
        std::vector<BYTE> bytes(static_cast<size_t>(n.QuadPart));
        DWORD read = 0;
        if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN) ||
            !ReadFile(file, bytes.data(), n.LowPart, &read, nullptr) || read != n.LowPart)
            win::fail("Read intro.mov");
        // The verified logo lasts just over seven seconds. Decode the audio
        // in advance so that video readback cannot starve the sound device.
        try {
            decodeAudio(open(bytes));
        } catch (const std::runtime_error& e) {
            track.clear();
            std::fprintf(stderr, "GMV: intro audio unavailable: %s\n", e.what());
        }
        reader = open(bytes);
        check(reader->SetStreamSelection(videoStream, TRUE), "Select video stream");
        ComPtr<IMFMediaType> desired;
        check(MFCreateMediaType(&desired), "Create video type");
        check(desired->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Select video");
        check(desired->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12), "Select NV12");
        check(reader->SetCurrentMediaType(videoStream, nullptr, desired.Get()), "Decode H.264 to NV12");
        verifyType();
    }
    static ComPtr<IMFSourceReader> open(const std::vector<BYTE>& bytes) {
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
        if (!stream)
            throw std::runtime_error("Movie stream allocation failed");
        ComPtr<IMFByteStream> input;
        check(MFCreateMFByteStreamOnStream(stream.Get(), &input), "Open movie stream");
        ComPtr<IMFAttributes> metadata;
        if (SUCCEEDED(input.As(&metadata)))
            check(metadata->SetString(MF_BYTESTREAM_CONTENT_TYPE, L"video/mp4"), "Set movie content type");
        ComPtr<IMFSourceReader> source;
        check(MFCreateSourceReaderFromByteStream(input.Get(), nullptr, &source), "Open original movie");
        check(source->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE),
              "Deselect streams");
        return source;
    }
    void decodeAudio(ComPtr<IMFSourceReader> source) {
        check(source->SetStreamSelection(audioStream, TRUE), "Select audio stream");
        ComPtr<IMFMediaType> desired;
        check(MFCreateMediaType(&desired), "Create audio type");
        check(desired->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "Select audio");
        check(desired->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM), "Select PCM");
        check(source->SetCurrentMediaType(audioStream, nullptr, desired.Get()), "Decode AAC to PCM");
        ComPtr<IMFMediaType> type;
        check(source->GetCurrentMediaType(audioStream, &type), "Audio format");
        if (MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0) != movieRate ||
            MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_NUM_CHANNELS, 0) != 2 ||
            MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_BITS_PER_SAMPLE, 0) != 16)
            throw std::runtime_error("Unexpected intro PCM format");
        constexpr size_t limit = movieRate * 8 * 2;
        track.reserve(limit);
        for (unsigned i = 0; i < 512; ++i) {
            DWORD flags = 0;
            ComPtr<IMFSample> sample;
            check(source->ReadSample(audioStream, 0, nullptr, &flags, nullptr, &sample), "Read AAC");
            if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))
                throw std::runtime_error("Invalid intro audio stream");
            if (sample) {
                ComPtr<IMFMediaBuffer> buffer;
                check(sample->ConvertToContiguousBuffer(&buffer), "PCM buffer");
                DWORD length = 0;
                BYTE* data = nullptr;
                check(buffer->Lock(&data, nullptr, &length), "Lock PCM");
                const auto offset = track.size();
                const bool valid = !(length % 4) && length / 2 <= limit - offset;
                if (valid && length) {
                    track.resize(offset + length / 2);
                    std::memcpy(track.data() + offset, data, length);
                }
                check(buffer->Unlock(), "Unlock PCM");
                if (!valid)
                    throw std::runtime_error("Invalid intro PCM size");
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                return;
        }
        throw std::runtime_error("Intro audio exceeds sample limit");
    }
    void verifyType() {
        ComPtr<IMFMediaType> actual;
        check(reader->GetCurrentMediaType(videoStream, &actual), "Video format");
        UINT w = 0, h = 0;
        GUID subtype{};
        check(MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h), "Frame size");
        check(actual->GetGUID(MF_MT_SUBTYPE, &subtype), "Frame format");
        if (w != width || h != height || subtype != MFVideoFormat_NV12)
            throw std::runtime_error("Expected 1280x720 NV12");
    }
    bool readFrame(Sample& out) {
        for (unsigned attempts = 0; attempts < 64; ++attempts) {
            if (ended)
                return false;
            DWORD flags = 0;
            LONGLONG pts = 0;
            ComPtr<IMFSample> sample;
            check(reader->ReadSample(videoStream, 0, nullptr, &flags, &pts, &sample), "Decode movie frame");
            if (flags & MF_SOURCE_READERF_ERROR)
                throw std::runtime_error("Movie decoder returned error");
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                verifyType();
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                ended = true;
            if (!sample)
                continue;
            if (pts < last)
                throw std::runtime_error("Nonmonotonic movie time");
            last = out.pts = pts;
            ComPtr<IMFMediaBuffer> buffer;
            check(sample->ConvertToContiguousBuffer(&buffer), "Contiguous NV12");
            out.nv12.resize(frameSize);
            ComPtr<IMF2DBuffer> image;
            DWORD len = 0;
            if (SUCCEEDED(buffer.As(&image))) {
                check(image->GetContiguousLength(&len), "NV12 plane sizes");
                if (len != frameSize)
                    throw std::runtime_error("Unexpected NV12 layout");
                check(image->ContiguousCopyTo(out.nv12.data(), len), "Copy NV12 planes");
            } else {
                BYTE* src = nullptr;
                check(buffer->Lock(&src, nullptr, &len), "Lock NV12");
                if (len == frameSize)
                    std::memcpy(out.nv12.data(), src, frameSize);
                check(buffer->Unlock(), "Unlock NV12");
                if (len != frameSize)
                    throw std::runtime_error("Unexpected NV12 stride");
            }
            return true;
        }
        throw std::runtime_error("No movie frame in 64 attempts");
    }
};
Movie::Movie(HANDLE movie) : impl(std::make_unique<Impl>(movie)) {
}
Movie::~Movie() = default;
const std::vector<int16_t>& Movie::soundtrack() const {
    return impl->track;
}
bool Movie::read(Sample& out) {
    return impl->readFrame(out);
}
} // namespace media
