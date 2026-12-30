#pragma once
#include <cstdlib>

namespace dao::port
{
// Read these options once. The hot paths also run in the standalone
// campaign checks, which need the same settings as the full game.
struct CampaignLookups
{
    bool objects;
    bool archives;
    bool materials;
};

inline const CampaignLookups &campaignLookups()
{
    static const auto settings = [] {
        const auto enabled = [](const char *name) {
            const char *value = std::getenv(name);
            return !value || value[0] != '0';
        };
        return CampaignLookups{enabled("DAO_OBJECT_LOOKUP"), enabled("DAO_ARCHIVE_SWEEP"),
                               enabled("DAO_MATERIAL_PLAN")};
    }();
    return settings;
}
} // namespace dao::port
