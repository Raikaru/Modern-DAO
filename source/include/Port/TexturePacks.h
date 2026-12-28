#pragma once
#include "Port/FileProvider.h"
#include <string>

namespace dao { namespace port {
// Low and Medium both use the medium texture directory. Only adjust an
// automatic High recommendation when there is a usable alternative.
// Saved settings and explicit changes go through SetTextureQuality directly.
inline int recommendedTexturePack(int requested, const wchar_t *installation)
{
    if (requested != 2 || !installation || !*installation)
        return requested;

    std::wstring root(installation);
    if (root.back() != L'\\' && root.back() != L'/')
        root += L'\\';
    root += L"packages\\core\\textures\\";
    const auto hasArchive = [&](const wchar_t *folder) {
        const auto search = root + folder + L"\\*.erf";
        bool found = false;
        files::find(search.c_str(), [&](const files::Entry &entry) {
            // Ignore empty placeholders, short headers and directories.
            if (!entry.directory && entry.size >= 32)
                found = true;
        });
        return found;
    };
    return !hasArchive(L"high") && hasArchive(L"medium") ? 1 : requested;
}
}} // namespace dao::port
