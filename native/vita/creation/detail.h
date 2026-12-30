#pragma once

#include "creation.h"
#include "../campaign/worksheets.h"
#include "../campaign/properties.h"
#include <map>
#include <stdexcept>

namespace dao::vita::creation {
namespace detail {
constexpr unsigned magic = 0x31485644; // DVH1
constexpr unsigned localHero = 3, firstItem = 4;
constexpr int attributeBudget = 5, skillBudget = 1, talentBudget = 2;
constexpr std::array<int,2> classes{warrior,rogue};
constexpr std::array<const char *,3> temporary{"default_player","default_warrior","default_rogue"};
// Created by sys_chargen in base campaign mode. The four Awakening
// rune recipes are exclusive to the expansion branch of the script.
constexpr std::array<const char *,9> recipes{
    "gen_im_cft_hrb_102","gen_im_cft_hrb_206","gen_im_cft_hrb_101",
    "gen_im_cft_psn_101","gen_im_cft_psn_102","gen_im_cft_trp_104",
    "gen_im_cft_trp_103","gen_im_cft_trp_205","gen_im_cft_trp_102"
};

struct ClassRules {
    Attributes attributes{};
    Attributes initialSpend{};
    std::vector<int> preferredSkills, preferredTalents;
    std::vector<int> grants;
    std::vector<int> presets;
    float baseHealth{}, baseStamina{}, attack{}, defense{}, damage{};
    std::array<std::string,2> names;
};
struct Entry {
    Ability display;
    int category{}, requiresGroup{}, prerequisite{}, level{}, stat{}, minimum{}, rank{};
    bool training{}, skill{}, passive{};
};
struct Assets {
    std::map<unsigned,std::string> names;
    std::array<std::vector<std::string>,2> presets;
    std::map<std::string,campaign::Inventory> gear;
    campaign::Inventory recipes;
};
inline void check(bool value, const char *why)
{
    if (!value) throw std::runtime_error(why);
}

std::vector<Origin> origins(const campaign::Worksheets &tables);
Assets decode(const Bytes &bytes, const std::vector<Origin> &origins);
Bytes encode(const Assets &assets);
bool validName(const std::string &name);
void captureStats(campaign::Actor &actor,const campaign::PropertyState &state);
} // namespace detail

struct RuleData {
    std::map<int,detail::ClassRules> classes;
    std::vector<detail::Entry> entries;
    unsigned appearance{};
    int tactics{};
    std::optional<campaign::PropertyState> properties;
    detail::Assets assets;
};
} // namespace dao::vita::creation
