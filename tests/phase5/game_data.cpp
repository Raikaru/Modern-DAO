// Read-only exercise of the selected file provider. Requires a user-supplied
// base game. No resource payload, save data or file names are written to stdout.
#define NOMINMAX
#include "Port/FileProvider.h"
#include "Port/LocationProvider.h"
#include "Port/TexturePacks.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

namespace io = dao::port::files;
static_assert(io::fourCC("V3.2") == 0x322e3356u, "GFF version tag");
static_assert(io::fourCC("\xff\x00\x80\xfe") == 0xfe8000ffu, "Unsigned little-endian bytes");

namespace {
struct File : io::Storage
{
    explicit File(const std::wstring &name) { openFile(name.c_str(), {io::readAccess, io::openExisting, 0}); }
    ~File() { closeFile(); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
};

struct Report
{
    unsigned files = 0;
    unsigned long long entries = 0;
    unsigned long long bytes = 0;
    unsigned long long indexBytes = 0;
    unsigned long long comparedArchiveBytes = 0;
    unsigned long long comparedGffBytes = 0;
    bool compare = false;
};

// Compare the random-access provider used by the resource manager with the
// binary C stream used by codecs and saves. Rewind the already-used handle
// and check the last partial block as well as each provider's EOF behavior.
bool sameBytes(File &file, const std::wstring &path, std::uint32_t size)
{
    auto close = [](std::FILE *file) { std::fclose(file); };
    std::unique_ptr<std::FILE, decltype(close)> stream(io::openStream(path.c_str(), io::Mode::Read), close);
    if (!stream || file.seekFile(io::begin, 0) != 0 || size == io::invalidPosition)
        return false;

    constexpr std::uint32_t chunk = 256 * 1024;
    std::vector<unsigned char> handleBytes(chunk), streamBytes(chunk);
    for (auto remaining = size; remaining;)
    {
        const auto amount = remaining < chunk ? remaining : chunk;
        if (file.readBytes(handleBytes.data(), amount) != amount ||
            std::fread(streamBytes.data(), 1, amount, stream.get()) != amount ||
            std::memcmp(handleBytes.data(), streamBytes.data(), amount))
            return false;
        remaining -= amount;
    }
    return file.seekFile(io::current, 0) == size && file.readBytes(handleBytes.data(), 1) == 0 &&
           std::fgetc(stream.get()) == EOF && std::feof(stream.get()) && !std::ferror(stream.get());
}

std::uint32_t word(const unsigned char *p)
{
    return p[0] | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

bool archive(const std::wstring &path, std::uint32_t expectedSize, Report &report)
{
    File file(path);
    if (!file.isOpen() || file.fileSize() != expectedSize || expectedSize == io::invalidPosition)
        return false;
    std::array<unsigned char, 32> header{};
    const char tag[] = "ERF V2.0";
    if (file.readBytes(header.data(), 32) != 32)
        return false;
    for (unsigned i = 0; i < 8; ++i)
        if (header[i * 2] != tag[i] || header[i * 2 + 1] != 0)
            return false;
    const auto entries = word(header.data() + 16);
    if (entries > (expectedSize - 32) / 72)
        return false;
    // Each V2.0 directory record has a 32-code-unit label and two LE32 fields.
    std::array<unsigned char, 72 * 256> block{};
    for (std::uint32_t i = 0; i < entries;)
    {
        const auto batch = entries - i < 256 ? entries - i : 256;
        if (file.readBytes(block.data(), batch * 72) != batch * 72)
            return false;
        for (unsigned j = 0; j < batch; ++j)
        {
            const auto *record = block.data() + j * 72;
            const auto offset = word(record + 64), size = word(record + 68);
            if (offset > expectedSize || size > expectedSize - offset)
                return false;
        }
        i += batch;
    }
    // Verify the provider's logical position, signed seek and final short read.
    unsigned char last[2]{};
    if (file.seekFile(io::current, 0) != 32 + entries * 72 ||
        file.seekFile(io::end, -1) != expectedSize - 1 || file.readBytes(last, 2) != 1 ||
        file.readBytes(last, 1) != 0)
        return false;
    if (report.compare)
    {
        if (!sameBytes(file, path, expectedSize))
            return false;
        report.comparedArchiveBytes += expectedSize;
    }
    ++report.files;
    report.entries += entries;
    report.bytes += expectedSize;
    report.indexBytes += 32u + entries * 72u;
    return true;
}

bool scan(const std::wstring &directory, Report &report)
{
    bool valid = true;
    const auto before = report.files;
    const bool enumerated = io::find((directory + L"\\*.erf").c_str(), [&](const io::Entry &entry) {
        if (!entry.directory && !archive(directory + L"\\" + entry.name, entry.size, report))
            valid = false;
    });
    return enumerated && valid && report.files > before;
}

bool gff(const std::wstring &path, const char *type, Report &report)
{
    File file(path);
    unsigned char header[28]{};
    if (!file.isOpen() || file.readBytes(header, 28) != 28 || std::memcmp(header, "GFF V4.0PC  ", 12) ||
        std::memcmp(header + 12, type, 4) || !word(header + 20) || word(header + 24) > file.fileSize())
        return false;
    if (report.compare)
    {
        const auto size = file.fileSize();
        if (!sameBytes(file, path, size))
            return false;
        report.comparedGffBytes += size;
    }
    return true;
}

int run(const std::wstring &root, const std::wstring &save, bool compare)
{
    Report report;
    report.compare = compare;
    if (root.empty() || !scan(root + L"\\packages\\core\\data", report) ||
        !scan(root + L"\\modules\\single player\\data", report) ||
        !gff(root + L"\\modules\\single player\\singleplayer.cif", "CIF ", report) ||
        (!save.empty() && !gff(save, "SAVE", report)))
    {
        std::fputs("Base-campaign ERF, GFF or stream comparison failed.\n", stderr);
        return 1;
    }
    const auto *base = root.c_str();
    if (dao::port::recommendedTexturePack(0, base) != 0 || dao::port::recommendedTexturePack(1, base) != 1)
        return 1;
    std::printf("{\"archives\":%u,\"archive_bytes\":%llu,\"directory_entries\":%llu,"
                "\"index_bytes_read\":%llu,\"campaign_header\":true,\"save_checked\":%s,"
                "\"archive_bytes_compared\":%llu,\"gff_bytes_compared\":%llu,\"auto_high_texture_pack\":%d}\n",
                report.files, report.bytes, report.entries, report.indexBytes, save.empty() ? "false" : "true",
                report.comparedArchiveBytes, report.comparedGffBytes, dao::port::recommendedTexturePack(2, base));
    return 0;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    const bool compare = argc > 1 && !std::wcscmp(argv[1], L"--compare-streams");
    const int first = compare ? 2 : 1;
    if (argc < first + 1 || argc > first + 2)
        return 2;
    return run(argv[first], argc == first + 2 ? argv[first + 1] : L"", compare);
}
#else
int main(int argc, char **argv)
{
    const bool compare = argc > 1 && !std::strcmp(argv[1], "--compare-streams");
    const int first = compare ? 2 : 1;
    if (argc < first + 1 || argc > first + 2)
        return 2;
    const auto save = argc == first + 2 ? dao::port::paths::wide(argv[first + 1]) : std::wstring{};
    if (argc == first + 2 && save.empty())
        return 2;
    return run(dao::port::paths::wide(argv[first]), save, compare);
}
#endif
