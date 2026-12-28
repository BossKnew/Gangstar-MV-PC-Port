#include "mac/dat.hpp"
#include "mac/session_files.hpp"
#include <string>

int main() {
    struct Reader {
        mutable unsigned calls = 0;
        const std::vector<uint8_t> bytes = std::vector<uint8_t>(2 * 1024 * 1024 + 1, 23);
        std::optional<mac::DatBytes> read(uint32_t id) const {
            ++calls;
            if (id == 0)
                return {};
            return mac::DatBytes{std::span(bytes).first(id == 100 ? bytes.size() : 8), {}};
        }
    } reader;
    mac::DatCache packs;
    mac::DatStream firstOpen{packs.read(reader, 1).value()};
    firstOpen.take(4);
    mac::DatStream nextOpen{packs.read(reader, 1).value()};
    if (reader.calls != 1 || nextOpen.pos || nextOpen.eof || nextOpen.take(8) != 8 || firstOpen.pos != 4)
        return 22;
    if (packs.read(reader, 0) || packs.read(reader, 0) || reader.calls != 3)
        return 23;
    if (!packs.read(reader, 100) || !packs.read(reader, 100) || reader.calls != 5)
        return 24;
    for (unsigned id = 2; id <= 33; ++id)
        packs.read(reader, id);
    if (!packs.read(reader, 1) || reader.calls != 38 || firstOpen.take(4) != 4)
        return 25;

    const std::string root = "/Game/GangstarMV.app/Contents/Resources";
    if (mac::resourceId(root + "/_packMac/file000000.dat") != 0u ||
        mac::resourceId(root + root + "/_packMac/file001886.dat") != 1886u)
        return 1;
    for (const char* file : {"file000001.dat.old", "../file000000.dat", "file00a000.dat", "file-00001.dat",
                             "file00000.dat", "file999999.dat", "file000000.dat:meta"}) {
        if (mac::resourceId(root + "/_packMac/" + file))
            return 2;
    }
    if (mac::resourceId("/other/_packMac/file000001.dat"))
        return 3;
    const uint8_t sample[]{0, 1, 2, 3};
    mac::DatStream data{{sample, {}}};
    if (data.take(4) != 4 || data.eof || data.pos != 4)
        return 4;
    if (data.take(1) || !data.eof)
        return 5;
    if (!data.seek(-2, 2) || data.eof || data.pos != 2)
        return 6;
    if (data.seek(-3, 1) || data.seek(0, 3) || data.pos != 2)
        return 7;
    if (!data.seek(1, 1) || data.take(UINT64_MAX) != 1 || !data.eof || data.pos != 4)
        return 8;
    if (!data.seek(9, 0) || data.eof || data.take(1) || !data.eof)
        return 9;
    if (!data.seek(0, 0) || data.take(0) || data.eof)
        return 10;
    auto chunk = data.readAt(1, UINT32_MAX);
    if (chunk.size() != 3 || chunk[0] != 1 || chunk[2] != 3 || data.pos || data.eof)
        return 11;
    if (!data.readAt(UINT64_MAX, 4).empty() || !data.readAt(0, 0).empty() || data.pos || data.eof)
        return 12;

    mac::SessionFiles files;
    auto* save = files.find("/User/Library/GangstarMV/Gangstar2.sav");
    auto* prefs = files.find("/User/Library/GangstarMV/Gangstar2.preferences");
    if (!save || !prefs || save == prefs || files.find(0u) ||
        files.find("/User/Library/GangstarMV/other.sav") || files.find(root + "/_packMac/file001886.dat"))
        return 13;
    if (save->open("rb") != 2 || save->open("a+b") || !save->exists || !save->writable)
        return 14;
    save->token = 1;
    if (files.find(1) != save || save->open("wb") != 16 || prefs->open("wb+"))
        return 15;
    mac::DatStream stream{};
    auto first = save->reserveWrite(stream, 1);
    if (first.size() != 1)
        return 16;
    first[0] = 17;
    if (!stream.seek(0, 0))
        return 17;
    auto second = save->reserveWrite(stream, 1);
    if (second.size() != 1 || stream.pos != 2 || !prefs->bytes.empty())
        return 18;
    second[0] = 23;
    if (stream.bytes.size() != 2 || stream.bytes[0] != 17 || stream.bytes[1] != 23 ||
        !save->reserveWrite(stream, UINT64_MAX).empty() || stream.pos != 2)
        return 19;
    save->token = 0;
    if (files.find(1) || save->open("rb") || save->bytes.size() != 2 ||
        !save->reserveWrite(stream, 1).empty())
        return 20;
    if (save->open("r+b") || !stream.seek(0, 0) || save->reserveWrite(stream, 1).size() != 1 ||
        stream.pos != 1 || save->bytes.size() != 2 || save->open("wb") || !save->bytes.empty())
        return 21;
}
