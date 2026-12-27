// Read-only exercise of the selected file provider. Requires a user-supplied
// base game. No resource payload, save data or file names are written to stdout.
#define NOMINMAX
#include "Port/FileProvider.h"
#include "Port/LocationProvider.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace io = dao::port::files;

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
};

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

bool gff(const std::wstring &path, const char *type)
{
    File file(path);
    unsigned char header[28]{};
    return file.isOpen() && file.readBytes(header, 28) == 28 &&
           !std::memcmp(header, "GFF V4.0PC  ", 12) && !std::memcmp(header + 12, type, 4) &&
           word(header + 20) != 0 && word(header + 24) <= file.fileSize();
}

int run(const std::wstring &root, const std::wstring &save)
{
    Report report;
    if (root.empty() || !scan(root + L"\\packages\\core\\data", report) ||
        !scan(root + L"\\modules\\single player\\data", report) ||
        !gff(root + L"\\modules\\single player\\singleplayer.cif", "CIF ") ||
        (!save.empty() && !gff(save, "SAVE")))
    {
        std::fputs("Expected readable base-campaign ERF V2.0 directories and GFF V4.0 headers.\n", stderr);
        return 1;
    }
    std::printf("{\"archives\":%u,\"archive_bytes\":%llu,\"directory_entries\":%llu,"
                "\"index_bytes_read\":%llu,\"campaign_header\":true,\"save_checked\":%s}\n",
                report.files, report.bytes, report.entries, report.indexBytes, save.empty() ? "false" : "true");
    return 0;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    return argc == 2 || argc == 3 ? run(argv[1], argc == 3 ? argv[2] : L"") : 2;
}
#else
int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3)
        return 2;
    const auto save = argc == 3 ? dao::port::paths::wide(argv[2]) : std::wstring{};
    if (argc == 3 && save.empty())
        return 2;
    return run(dao::port::paths::wide(argv[1]), save);
}
#endif
