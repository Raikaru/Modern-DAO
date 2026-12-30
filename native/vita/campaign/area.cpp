#include "area.h"
#include "bank.h"
#include "character.h"
#include "commands.h"
#include "combat_vm.h"
#include "dialog.h"
#include "inventory.h"
#include "selection.h"
#include "effect_stage.h"
#include "volume.h"
#include "location_commands.h"
#include "utf.h"
#include "plots.h"
#include "worksheets.h"
#include "Clock.h"
#include "Game/ScriptConstants.h"
#include "ScriptStackValue.h"
#include "ScriptArray.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
// ScriptCommand.cpp, server-side campaign command table.
enum AreaCommand {
    TableString = 9, TableRows = 11, TableColumns = 12, TableResource = 13,
    NewEffect = 19, EffectValid = 595, ApplyAtLocation = 596, ApplyEffect = 597,
    EffectModifyProperty = 835, EffectModifyPropertyHostile = 847,
    ApplyEffectModifyProperty = 854, RemoveEffectModifyProperty = 855,
    SetAttackDuration = 353, SetAimLoopDuration = 394, GetAttackTarget = 522,
    HasDeathEffect = 326, WeaponStyle = 354, IsHumanoid = 363, CombatantType = 763,
    AddCommand = 533, SetAttackResult = 691, RetrieveImpact = 695, SetCommandResult = 716,
    SetAbilityResult = 715, SetModalAbility = 725,
    GetConditionedAbilities = 816, CanUseConditionedAbility = 819,
    GetEffects = 712, HasEffect = 177, EffectsByCreator = 713, RemoveEffectsByCreator = 139,
    GetEffectsFlags = 192, RemoveEffectsByParameters = 593, RemoveEffect = 598,
    CurrentEffect = 681, SetCurrentEffectValid = 682,
    GetPackage = 317, GetPackageAI = 318, GetCombatState = 526, EventFloat = 115, SetEventFloat = 116,
    EventLocation = 131, SetEventLocation = 132,
    SetFacing = 18, SetFacingPosition = 23, SetFacingObject = 24, SetOrientation = 657,
    GetGore = 719, SetGore = 720,
    SetCooldown = 194, RemainingCooldown = 195,
    TogglePause = 188, GetAutoPauseCombat = 189,
    SetGameMode = 530, OpenStore = 447, ShowDeathScreen = 771, SetDeathHint = 321,
    IsPartyAIEnabled = 787, GetNumTactics = 772, IsTacticEnabled = 774,
    GetTacticTargetType = 775, GetTacticCondition = 776, GetTacticCommand = 777,
    GetTacticCommandParam = 778, GetTacticTargetObject = 372, GetTacticConditionObject = 373,
    GetTacticCommandItem = 374,
    IsPerceivingHostile = 164, IsPartyPerceivingHostile = 165, PerceivedCreatures = 169,
    CreaturesInMeleeRing = 205,
    IsPerceiving = 170, PlayOverlayAnimation = 196,
    IsImmortal = 219, GetCanDiePermanently = 184, SpawnBodyBag = 672,
    GetCreatureBodyBag = 827, SetBodyBagDecayDelay = 698,
    EffectVolume = 634, EffectVisual = 635, SetCombatState = 525, GetAbilitiesDueToAreas = 389,
    InTrigger = 39, GetAllObjectsInShape = 673, FilterObjectsInShape = 197,
    IsPackageLoaded = 862, TriggerPerception = 166, ClearPerceptionList = 446, GetActiveWeaponSet = 167,
    GetItemStat = 305, GetItemEquipSlot = 358, GetCommandQueueSize = 724, GetCommandByIndex = 536,
    GetCreatureRank = 183, GetClassRank = 623, GetGameDifficulty = 15, DebugHelpers = 331,
    SetAtmosphere = 800, SetAtmosphereColor = 801, ResetAtmosphere = 802,
    SetFrameResource = 803, SetFrameEnabled = 804,
    ThreatByObject = 198, ThreatByIndex = 199, GetThreatEnemy = 200, GetThreatSize = 201,
    ClearThreatTable = 202, ClearEnemyThreat = 203, UpdateThreatTable = 204,
    GetWeaponRating = 693, GetWeaponDamage = 699, GetCreatureStrength = 700,
    GetWeaponStrength = 701, GetWeaponPenetration = 703, EffectDamage = 833, EffectImpact = 834,
    EffectType = 604, EffectFlags = 605, EffectAnimation = 607, EffectDurationType = 608,
    SetEffectFlags = 609, SetEffectAnimation = 611, EffectCreator = 612, SetEffectCreator = 613,
    EffectId = 614, EffectAbility = 620, SetEffectAbility = 621,
    SetEngineInt = 655, SetEngineFloat = 761,
    EffectInt = 683, SetEffectInt = 684, EffectFloat = 685, SetEffectFloat = 686,
    EffectObject = 687, SetEffectObject = 688, EffectString = 689, SetEffectString = 690,
    Random = 25, IntToString = 50, GetLocalInt = 63, SetLocalInt = 64,
    Abs = 26, FAbs = 27, Sin = 29, Pow = 35, GetTime = 705,
    HasAchievementId = 603, UnlockAchievementId = 616, IncrementAchievement = 617,
    AchievementCount = 618, HasAchievement = 629, UnlockAchievement = 638,
    LogStoryEvent = 837,
    StringToInt = 51, FloatToString = 52, StringToFloat = 53, ObjectToString = 54, VectorToString = 55,
    IntToHexString = 57, HexStringToInt = 58, ClearAllCommands = 538,
    SetRoamLocation = 824, SetRoamRadius = 825, GetRoamLocation = 826,
    GetGroupId = 469, SetGroupId = 470, SetReactionOverride = 471, ResetReaction = 669,
    GetCanLevelUp = 633, SetCanLevelUp = 760, GetAutoLevel = 384, SetAutoLevel = 385,
    SetTrainingMode = 842, BeginTrainingStep = 843,
    ShowTutorial = 310, HighlightElement = 848, SetCameraZoom = 849,
    GetStringLength = 96, IsStringEmpty = 104, GetBaseItem = 135, GetItemMaterial = 136,
    SetItemMaterial = 137, RemoveItemsByTag = 379, GetItemValue = 291,
    InventoryList = 180, GetItemAbility = 190, GetResource = 208, ItemDroppable = 295, SetItemDroppable = 296,
    MaximumStack = 299, ItemStack = 300, SetIndestructible = 377, IsIndestructible = 378,
    CountItems = 380, ItemInSlot = 401, ItemDamaged = 646, ItemPossessed = 675,
    ScaleEquippedItems = 386, EquipItem = 392, UnequipItem = 393,
    ItemUnique = 368, MaterialProgression = 369, ItemStealable = 641,
    GetBackpackSize = 404, SetBackpackSize = 405,
    GetLocalFloat = 66, SetLocalFloat = 67, GetLocalString = 69, SetLocalString = 70,
    GetLocalObject = 72, SetLocalObject = 73, PrintToScreen = 81, GetParty = 83, SignalDamage = 359,
    SetLoadImage = 361, Warning = 674,
    StringUppercase = 97, StringLowercase = 98, StringRight = 99, StringLeft = 100,
    SignalEvent = 105, NewEvent = 106, EventValid = 107, EventCreator = 109,
    FireHomingProjectile = 370, SetProjectileImpactEvent = 371,
    SetCreator = 110, EventType = 111, SetEventType = 112, EventInteger = 113, SetInteger = 114,
    SetObject = 118, EventString = 119, SetString = 120, HandleEvent = 121,
    EventTarget = 126, DelayEvent = 128, TableFloat = 138, GetActive = 141, LogTrace = 143,
    SetActionResult = 151, GetPlaceableAction = 152, GetBaseType = 153,
    GetAutoRemoveKey = 154, GetKeyRequired = 155, GetKeyTag = 156, GetPickLockLevel = 157,
    GetControlled = 168, SendRunText = 174, SendRunEvent = 175, GetLowResTimer = 176, GetPlotReward = 181,
    IsObjectValid = 206, GetObjectType = 207,
    GetHealth = 233, SetHealth = 234, GetMaxHealth = 235, SetMaxHealth = 236,
    IsDead = 237, ClearAmbientDialogs = 626,
    PlaySound = 477, PlaySoundSet = 479, PlayMusic = 484, StopMusic = 485,
    GetCreatureTreasureCategory = 315, GetPlaceableTreasureCategory = 817, GetPlaceableTreasureRank = 818,
    ActivateSound = 487, SetMusicVolume = 488, SetTimeBeforeDecay = 702, GetName = 275, GetNameStrRef = 838, SetPosition = 22,
    SetActive = 140, BeginConversation = 440, HasConversation = 444,
    GetObjectByTag = 211, IsPlot = 217,
    GetSingleNearestByTag = 360, GetNearestByTag = 435,
    GetNearest = 433, GetNearestByGroup = 436, GetNearestByHostility = 127,
    GetArea = 223, GetModule = 224, GetPlaceableState = 286, SetPlaceableState = 287, SetLoadHint = 322,
    SetPartyPicker = 311, ShowPopup = 323, GetPlaceablePopupText = 356,
    CloseWorldMap = 387, PreloadCharacterCreation = 390,
    StartCharacterCreation = 746,
    SetCreatureGender = 264, SetCreatureRace = 270, SetCreatureRank = 766, SetAppearance = 178,
    SetCreatureIsStatue = 642, SetLookAtEnabled = 805, RevealCurrentMap = 332,
    SetSoundSet = 182, SetName = 276, LoadItemsFromTemplate = 340, SetQuickslot = 748, GetQuickslot = 330,
    GetAbilityCount = 615, IsAbilityAvailable = 610, AddAbility = 253, RemoveAbility = 254,
    ClearAbilityList = 320, GetTacticPreset = 365, SetTacticPreset = 366, AddTacticPreset = 367,
    SetNumTactics = 773, SetTacticEntry = 319, CreateItemOnObject = 212, DestroyObject = 214,
    DialogIsAmbient = 344, LinkAreaMinimaps = 357, DialogParameter = 443,
    GetPartyPool = 395, PartySize = 398, FollowerState = 399, SetFollowerState = 706,
    AdjustApproval = 324, EnableApproval = 382, GetApproval = 622, DescribeApproval = 829,
    FollowerSubstate = 400, SetFollowerSubstate = 144, IsFollowerLocked = 146, SetFollowerLocked = 147,
    GetFollowLeader = 768, SetFollowLeader = 769, SetEventScript = 122, SetPlot = 218, SetImmortal = 220,
    SetAILevel = 222, InitHeartbeat = 342, EndHeartbeat = 343, AutoSave = 513,
    GetGroupHostility = 466, SetGroupHostility = 467, IsHostile = 468,
    GetPartyList = 504, GetGameMode = 529, GetPartyLeader = 624, LoadCutscene = 647,
    GetPartyPlotFlag = 660, SetPartyPlotFlag = 661, GetPlotName = 665, TableInt = 667,
    SetInteractive = 676, GetInteractive = 677, StartTravelling = 696, CompleteEncounter = 697,
    GetArraySize = 708, IsControlled = 714,
    IsModalActive = 726, IsConjuring = 731, SetTrapDetected = 416,
    ResourceToString = 732, GetLocalResource = 736, GetPlotResRef = 742, GetPlotFlagName = 743,
    AreaTransition = 745,
    MapGui = 752, MapStatus = 753, MapPlayer = 754, MapPrimary = 755, MapSecondary = 756, OpenWorldMap = 757,
    ShowPartyPicker = 794, ReadIniEntry = 809, SetControllable = 814, SetPrimaryControlled = 815,
    HashedTableInt = 841, GetPlotGuid = 853, TableRowId = 856,
    SetSharedStage = 858, FindSubstring = 103, GetStringByStrId = 179, RandomFloat = 767,
    AddGold = 406, GetGold = 408, SetGold = 409, GetMaxLevel = 840,
    GetCreatureGender = 263, GetStealthEnabled = 759, Substring = 102,
    TakeScreenshot = 599, ShowAreaUnlocked = 723, DisplayFloatyMessage = 744, DisplayStatusMessage = 747,
    DisplayPortraitMessage = 770, SetPlotGiver = 751, GetPrcEnabled = 828,
    IntToFloat = 48, AppearanceType = 150, CreatureAttribute = 248,
    CreaturePropertyType = 739, SetCreatureProperty = 740, UpdateCreatureProperty = 741,
    SetTeamId = 806, GetTeamId = 807, GetTeam = 808
};
std::string key(std::string name)
{
    for (char &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return name;
}
std::string narrow(const ECBase::ECString &s)
{
    detail::Text out;
    out.result.reserve(s.size());
    for (auto c : s) {
        if (!c || unsigned(c) > 0xffff) throw std::runtime_error("Unsupported script string");
        out.push(unsigned(c));
    }
    return out.take();
}
template<class T> T lookup(const std::map<std::string, T> &values, const std::string &name)
{
    auto it = values.find(name);
    return it == values.end() ? T{} : it->second;
}

class Commands final : public detail::ScriptCommands, private DialogHost {
    const Scripts &scripts;
    std::unique_ptr<AreaContext> creationInput;
    const AreaContext &context;
    const AreaEvent *current;
    std::deque<AreaEvent> events;
    std::deque<ScriptEffect> effects;
    detail::LocationValues locations;
    detail::CommandValues actionCommands;
    std::map<const ScriptEffect *,ScriptEffect> snapshots;
    std::set<const ScriptEffect *> removed;
    // During a nested callback the current effect belongs to the receiving
    // object. Keep additions at stable addresses until all callbacks finish.
    std::deque<EffectApplication> applied;
    std::optional<ScriptEffect> incoming;
    struct EffectFrame {
        unsigned owner{~0u};
        ScriptEffect *effect{};
    };
    EffectFrame effectFrame;
    AreaEffects out;
    // Only the mutable ability lists, without copying saved property data.
    std::map<unsigned,Actor> pendingAbilities;
    std::optional<Hostility> modifiedGroups;
    const DialogTurn *turn{};
    int parameter{};
    bool ambient{};

    void invoke(std::string name, unsigned self, bool valid = true)
    {
        if (vm.nestingLevel >= 9) throw std::runtime_error("Area script nesting limit");
        name = key(std::move(name));
        std::shared_ptr<const Scripts> loaded;
        if (!scripts.resources().count(name) && context.bank) {
            loaded = context.bank->load(name);
            if (!loaded) throw UnsupportedScript("Missing installed script");
        }
        const auto &programs = loaded ? *loaded : scripts;
        Resource binding(name, programs.find(name), vm.stack.sp);
        const bool outermost = vm.nestingLevel == -1;
        ++out.scripts;
        if (!vm.RunScript(name.c_str(), int(self), int(valid), valid ? current->type : -1) || failed) {
            if (binding.rejectedOpcode == Scripting::VMOpcode::ReserveSpace &&
                binding.rejectedSubtype >= Scripting::ScriptType::EngineStructureArray &&
                binding.rejectedSubtype < Scripting::ScriptType::EngineStructureArray + 10)
                throw UnsupportedScript("Missing engine structure array " +
                                        std::to_string(binding.rejectedSubtype -
                                                       Scripting::ScriptType::EngineStructureArray));
            if (binding.rejectedOpcode)
                throw std::runtime_error("Unsupported area operand " + std::to_string(binding.rejectedOpcode) +
                                         "/" + std::to_string(binding.rejectedSubtype));
            throw std::runtime_error("Area script failed after " + std::to_string(vm.instructionCount) +
                                     " instructions");
        }
        // A dialogue turn may run several independent programs. The VM
        // resets its count on each top-level invocation, including callees.
        if (outermost) out.instructions += unsigned(vm.instructionCount);
    }
    // The PC implementation deep-copies every engine event handle. Retain
    // immutable versions for this dispatch, copying only on script writes.
    const AreaEvent *eventValue(bool nullable = false)
    {
        void *p = nullptr;
        if (!vm.StackPopEngineStructure(0, &p) || (!p && !nullable)) invalid();
        return static_cast<const AreaEvent *>(p);
    }
    void publish(AreaEvent value)
    {
        if (events.size() >= 256) throw std::runtime_error("Too many script event updates");
        events.push_back(std::move(value));
        vm.StackPushEngineStructure(0, &events.back());
    }
    static constexpr int effectKind = Scripting::ScriptType::Effect - Scripting::ScriptType::EngineStructure;
    const ScriptEffect *effectValue()
    {
        void *p = nullptr;
        if (!vm.StackPopEngineStructure(effectKind, &p)) invalid();
        return static_cast<const ScriptEffect *>(p);
    }
    const AttackState *combatState(unsigned actor) const
    {
        if (auto it = out.combat.find(actor); it != out.combat.end()) return &it->second;
        if (!context.combat) throw UnsupportedScript("Missing live combat state");
        return context.combat->find(actor);
    }
    AttackState &editCombat(unsigned actor)
    {
        const auto *source = combatState(actor);
        auto [it,added] = out.combat.try_emplace(actor);
        if (added) {
            if (source) it->second = *source;
            else it->second.actor = actor;
        }
        return it->second;
    }
    void actorOrder(int argc)
    {
        if (argc != 4 && argc != 5) invalid();
        const auto id = object();
        const auto *command = actionCommands.read(vm);
        const bool front = integer() == 1;
        const bool fixed = integer() != 0;
        const int mode = argc == 5 ? integer() : -1;
        const bool valid = command && ccObject(id);
        if (valid) {
            detail::queueCommand(out,{id,*command,front,mode});
            out.orders.back().command.isStatic = fixed;
        }
        vm.StackPushInteger(valid);
    }
    void pushEffect(ScriptEffect value)
    {
        if (effects.size() >= 256) throw std::runtime_error("Too many script effect updates");
        effects.push_back(std::move(value));
        if (!vm.StackPushEngineStructure(effectKind, &effects.back())) invalid();
    }
    unsigned effectCreator(unsigned id) const
    {
        if (id == ~0u || actor(id)) return id;
        // SetCreatorFromObjectId redirects area-of-effect sources to the
        // object that created them. An unbound AoE must not get credit.
        if (owner(id).type == ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT) {
            if (context.areaEffectCreator) return context.areaEffectCreator(id);
            throw UnsupportedScript("Missing area-of-effect creator");
        }
        return id;
    }
    ScriptEffect makeEffect(int type) { return makeEffect(type,selfId); }
    ScriptEffect makeEffect(int type,unsigned source)
    {
        ScriptEffect value;
        value.type = type;
        value.creator = effectCreator(source);
        if (type != ScriptConst::EFFECT_TYPE_INVALID) {
            auto next = out.nextEffectId.value_or(context.nextEffectId);
            if (next == ~0u) next = 1;
            value.id = next;
            out.nextEffectId = next+1;
            // CGameEffect::ReadEffectRow uses integer cells by row ID.
            if (type >= 12) {
                const auto &data = worksheets();
                if (data.contains(0x88)) {
                    auto cell = [&](unsigned column) { return int(data.number(0x88,type,column).value_or(0)); };
                    value.animationPriority = cell(0x76e5bbcb);
                    value.animation = cell(0x43c8d895);
                    if (!value.animation) value.animationPriority = 0;
                    value.flags = cell(0xd97c90c5);
                }
            }
        }
        return value;
    }
    void weaponStat(int command)
    {
        const auto actor = object();
        if (command == GetCreatureStrength) {
            vm.StackPushInteger(creature(actor) ? 0 : -1);
            return;
        }
        const auto target = command == GetWeaponPenetration ? object() : ~0u;
        const auto hand = integer();
        // GetWeaponCombatStat resolves OBJECT_INVALID as the strength
        // target, leaving its initial value unchanged on the PC.
        if (command == GetWeaponStrength || !creature(actor) ||
            (command == GetWeaponPenetration && !creature(target))) {
            if (command == GetWeaponDamage) vm.StackPushInteger(-1);
            else vm.StackPushFloat(-.1f);
            return;
        }
        const auto &items = inventory(actor);
        auto it = items.holders.find(actor);
        if (it == items.holders.end()) throw UnsupportedScript("Missing actor weapons");
        const auto slot = hand == 1 ? ScriptConst::INVENTORY_SLOT_MAIN : ScriptConst::INVENTORY_SLOT_OFFHAND;
        std::uint32_t value = 0;
        auto &pending = edits(items);
        for (const auto &item : pending.worn(actor,it->second)) {
            if (item.slot != unsigned(slot) || item.set != it->second.activeSet) continue;
            const auto base = items.find(item.id,&pending)->base;
            const unsigned column = command == GetWeaponRating ? 0xa2ce7725 :
                                    command == GetWeaponDamage ? 0x3f1a84f6 : 0x16731bcd;
            value = worksheets().number(6,base,column).value_or(0);
            break;
        }
        if (command == GetWeaponDamage) vm.StackPushInteger(int(value));
        else {
            float rating;
            std::memcpy(&rating,&value,sizeof(rating));
            if (!std::isfinite(rating)) throw std::runtime_error("Invalid weapon statistic");
            vm.StackPushFloat(rating);
        }
    }
    const Inventory &inventory(unsigned id) const
    {
        if (auto *owner = context.inventoryOf(id)) return *owner;
        if (context.templateInventory && context.templateInventory->find(id,&out.templateInventoryChanges))
            return *context.templateInventory;
        if (context.inventory) return *context.inventory;
        if (context.templateInventory) return *context.templateInventory;
        throw UnsupportedScript("Missing saved inventory");
    }
    InventoryChanges &edits(const Inventory &source)
    {
        return &source == context.templateInventory ? out.templateInventoryChanges : out.inventoryChanges;
    }
    auto &itemFlags(const Inventory &source)
    {
        return &source == context.templateInventory ? out.templateIndestructible : out.indestructible;
    }
    const InventoryItem *item(unsigned id) const
    {
        if (context.inventory)
            if (auto *value = context.inventory->find(id,&out.inventoryChanges)) return value;
        return context.templateInventory ? context.templateInventory->find(id,&out.templateInventoryChanges)
                                         : nullptr;
    }
    const InventoryItem *queryItem(unsigned id)
    {
        if (id == ~0u) return nullptr;
        const auto &source = inventory(id);
        return source.find(id,&edits(source));
    }
    const Inventory &belongings(unsigned id) const
    {
        const auto &state = inventory(id);
        if (state.holders.count(id) || state.find(id)) return state;
        // Newly spawned and streamed actors are not covered by the
        // original area snapshot. Missing data must not pass an empty-
        // backpack test or allow a second copy of a quest item.
        const ScriptObject *row = nullptr;
        if (id == context.owner.id || id == context.area.id || id == context.module.id)
            row = &owner(id);
        else if (context.lookupObject) row = context.lookupObject(id);
        else throw UnsupportedScript("Missing inventory owner directory");
        if (actor(id) || (row && (row->type == ScriptConst::OBJECT_TYPE_CREATURE ||
                                 row->type == ScriptConst::OBJECT_TYPE_PLACEABLE ||
                                 row->type == ScriptConst::OBJECT_TYPE_STORE)))
            throw UnsupportedScript("Missing live inventory");
        return state;
    }
    void backpackSize(bool change)
    {
        const int value = change ? std::clamp(integer(),1,125) : 0;
        unsigned id = object();
        if (id == ~0u) id = controlledActor();
        int result = -1;
        if (id != ~0u) {
            const auto &state = belongings(id);
            const auto actor = state.holders.find(id);
            if (actor != state.holders.end() && actor->second.type == ScriptConst::OBJECT_TYPE_CREATURE) {
                if (actor->second.shared != ~0u) id = actor->second.shared;
                auto &limits = &state == context.templateInventory ? out.templateCapacities : out.capacities;
                if (change) limits.emplace_back(id,value);
                else {
                    result = state.holders.at(id).capacity;
                    for (const auto &[owner,limit] : limits)
                        if (owner == id) result = limit;
                }
            }
        }
        if (!change) vm.StackPushInteger(result);
    }
    void notifyInventory(const Inventory &items,unsigned owner,unsigned id,int type,bool split = false)
    {
        unsigned receiver = owner == items.party ? controlledActor() : owner;
        if (receiver == ~0u) return;
        const auto &holder = items.holders.at(owner);
        if (holder.type == ScriptConst::OBJECT_TYPE_CREATURE && !partyContains(receiver)) return;
        auto recipient = items.holders.find(receiver);
        if (recipient != items.holders.end()) {
            const auto &disabled = recipient->second.disabledEvents;
            if (std::find(disabled.begin(),disabled.end(),type) != disabled.end()) return;
        }
        if (split) throw UnsupportedScript("Inventory split needs a new object ID");
        if (out.queued.size() >= 256) throw std::runtime_error("Script signal limit");
        AreaEvent event{type,receiver,{0},receiver,{id}};
        out.queued.push_back({receiver,receiver,std::move(event),0});
    }
    unsigned allocateObject()
    {
        // Grants, area effects and projectiles consume IDs from one
        // preview stream. A rejected VM transaction consumes none.
        if (!context.allocateItem) throw UnsupportedScript("Missing object ID allocator");
        if (out.issuedIds.size()>=AreaEffects::maxIssuedIds)
            throw UnsupportedScript("Object creation limit");
        const auto id=context.allocateItem(unsigned(out.issuedIds.size()));
        if (id == ~0u || id == context.owner.id || id == context.area.id ||
            (!out.issuedIds.empty() && id<=out.issuedIds.back()) ||
            id == context.module.id || actor(id) || item(id) || context.inventoryOf(id) ||
            (context.lookupObject && context.lookupObject(id))) invalid();
        out.issuedIds.push_back(id);
        return id;
    }
    unsigned createItems(unsigned target,const std::string &name,const std::string &tag,int count,bool droppable)
    {
        if (!context.itemTemplates) throw UnsupportedScript("Missing inventory templates");
        const auto entry = context.itemTemplates->find(name);
        if (entry == context.itemTemplates->end()) return ~0u;
        const auto &items = belongings(target);
        const auto row = items.holders.find(target);
        if (row == items.holders.end()) return ~0u;
        const auto owner = row->second.shared == ~0u ? target : row->second.shared;
        const auto &definition = entry->second;
        if (owner == items.party && definition.ability && definition.ability != 200000)
            throw UnsupportedScript("Addition requires party item ability update");
        const int limit = std::max(1,definition.maximum);
        const bool split = count > 1;
        unsigned last = ~0u;
        while (count > 0) {
            last = allocateObject();
            auto value = definition;
            value.id = last;
            if (!tag.empty()) value.tag = tag;
            value.droppable = droppable;
            const int amount = std::min(count,limit);
            if (split && limit > 1) value.stack = amount;
            count -= amount;
            const auto added = items.insert(target,std::move(value),edits(items),itemFlags(items));
            notifyInventory(items,owner,added,ScriptConst::EVENT_TYPE_INVENTORY_ADDED);
        }
        return last;
    }
    void removeItems(int argc)
    {
        if (argc != 2 && argc != 3) invalid();
        const unsigned target = object();
        const auto tag = text();
        const int count = argc == 3 ? integer() : -1;
        if (target == ~0u) return;
        const auto &items = belongings(target);
        for (auto op : items.removeByTag(target,tag,count,edits(items))) {
            if (op.owner == items.party) {
                const auto *original = items.find(op.item);
                const auto ability = original ? original->ability : 0;
                if (ability && ability != 200000)
                    throw UnsupportedScript("Removal requires party item ability update");
            }
            notifyInventory(items,op.owner,op.item,ScriptConst::EVENT_TYPE_INVENTORY_REMOVED,op.split);
        }
    }
    int currentMoney(unsigned id) const
    {
        const bool shared = actor(id) != nullptr;
        const auto *holder = shared ? nullptr : context.holder(id);
        if (!holder && !context.money) throw UnsupportedScript("Missing inventory balance");
        int amount = holder ? holder->money : context.money(id);
        for (const auto &change : out.moneyChanges)
            if (change.actor == id || (shared && change.shared)) amount = change.apply(amount);
        return amount;
    }
    void spawnBodyBag(unsigned id,bool force)
    {
        if (!creature(id)) return;
        if (!context.appearance || !context.worksheets)
            throw UnsupportedScript("Missing corpse decay behavior");
        const auto appearance = context.appearance(id);
        if (context.worksheets->number(2,int(appearance),0x98bfb469).value_or(0) == 3)
            out.actorUpdates[id].decayDelayMs = 1000;
        if (!force) {
            if (property(id,ScriptConst::PROPERTY_DEPLETABLE_HEALTH,ScriptConst::PROPERTY_VALUE_CURRENT) >= 1.f)
                return;
            const auto &source = belongings(id);
            const auto &holder = source.holders.at(id);
            if (holder.pooledCreature) return;
            const bool linked = out.bodyBags.count(id) || holder.bodyBagId != ~0u ||
                                (context.hasBodyBag && context.hasBodyBag(id));
            if (!linked && currentMoney(id) <= 0 && !source.hasDroppable(id,&edits(source))) return;
        }
        // The original body bag is a proxy retaining the creature as its
        // loot source. Repeated calls refresh its placement, never its items.
        const auto location = context.currentLocation(id,out);
        if (!location || location->area == ~0u) return;
        if (out.bodyBags.size() >= 256 && !out.bodyBags.count(id))
            throw UnsupportedScript("Body bag limit");
        out.bodyBags[id] = *location;
    }
    unsigned creatureBodyBag(unsigned id)
    {
        if (!creature(id)) return ~0u;
        const auto *holder=context.holder(id);
        if (!holder) throw UnsupportedScript("Missing body bag owner inventory");
        if (holder->bodyBagId!=~0u) return holder->bodyBagId;
        const auto pending=out.actorUpdates.find(id);
        if (pending!=out.actorUpdates.end() && pending->second.bodyBagId)
            return *pending->second.bodyBagId;
        if (!out.bodyBags.count(id) && !(context.hasBodyBag && context.hasBodyBag(id))) return ~0u;
        // The portable scene stores the proxy location with its loot
        // owner. Give it a distinct script handle on first observation.
        const auto bag=allocateObject();
        out.actorUpdates[id].bodyBagId=bag;
        return bag;
    }
    unsigned bodyBagOwner(unsigned bag) const
    {
        if (bag==~0u) return ~0u;
        for (const auto &[id,change] : out.actorUpdates)
            if (change.bodyBagId==bag) return id;
        for (const auto *inventory : {context.inventory,context.templateInventory}) {
            if (!inventory) continue;
            for (const auto &[id,holder] : inventory->holders)
                if (holder.type==ScriptConst::OBJECT_TYPE_CREATURE && holder.bodyBagId==bag)
                    return id;
        }
        return ~0u;
    }
    void itemProperty(int command)
    {
        const auto id = object();
        const auto *entry = queryItem(id);
        int value = command == GetItemEquipSlot ? int(ScriptConst::INVENTORY_SLOT_INVALID) : 0;
        if (entry) switch (command) {
        case GetItemEquipSlot: {
            // Inactive weapon sets have a storage location but no wearer.
            // Equipment::OnItemAdded calls OnItemEquipped only for the
            // currently selected set.
            const auto &source = inventory(id);
            for (const auto &[owner,holder] : source.holders) {
                for (const auto &worn : edits(source).worn(owner,holder))
                    if (worn.id == id && worn.set == holder.activeSet) value = int(worn.slot);
                if (value != ScriptConst::INVENTORY_SLOT_INVALID) break;
            }
            break;
        }
        case GetBaseItem: value = entry->base; break;
        case GetItemMaterial: value = entry->material; break;
        case GetItemValue:
            if (!entry->price) throw UnsupportedScript("Missing saved item price");
            value = entry->price->current;
            break;
        case GetItemAbility: value = entry->ability; break;
        case ItemDamaged: value = entry->damaged; break;
        case ItemDroppable: value = entry->droppable; break;
        case ItemUnique: case ItemStealable: case MaterialProgression:
            if (!entry->traits) throw UnsupportedScript("Missing saved item traits");
            if (command == MaterialProgression) value = entry->traits->materialProgression;
            else value = command == ItemUnique ? entry->traits->unique : int(entry->traits->stealable);
            break;
        case ItemStack: value = entry->quantity(); break;
        case MaximumStack: value = std::max(1,entry->maximum); break;
        case IsIndestructible:
            value = entry->indestructible;
            for (const auto &[target,flag] : itemFlags(inventory(id)))
                if (target == id) value = flag;
            break;
        default: invalid();
        }
        vm.StackPushInteger(value);
    }
    std::vector<const ScriptEffect *> activeList(unsigned target) const
    {
        if (!context.effects) throw UnsupportedScript("Missing active effects");
        // ApplyEffect can consume, transform or invalidate an effect.
        // Don't guess the result of a host handler still awaiting commit.
        for (const auto &pending : out.applications) if (pending.target == target)
            throw UnsupportedScript("Pending effect application on queried object");
        std::vector<const ScriptEffect *> result;
        const auto &lists = context.effects->byOwner;
        if (auto it = lists.find(target); it != lists.end()) {
            result.reserve(it->second.size());
            for (const auto &value : it->second) result.push_back(&value);
        }
        for (const auto &op : applied) if (op.target == target) result.push_back(&op.effect);
        return result;
    }
    void notifyEffect(unsigned target, ScriptEffect &effect, bool removing)
    {
        const auto event = effectEvent(target,effect,removing);
        const auto handler = eventHandlerFor(context,target,event);
        if (handler.empty()) return;
        const auto *previous = current;
        const auto previousFrame = effectFrame;
        current = &event;
        effectFrame = {target,&effect};
        invoke(handler,target);
        effectFrame = previousFrame;
        current = previous;
    }
    void removeEffects()
    {
        const auto target = object();
        EffectQuery query;
        query.type = integer();
        query.ability = std::max(0,integer());
        query.creator = object();
        if (target != ~0u) removeEffects(target,query,false);
    }
    void removeEffects(unsigned target,const EffectQuery &query,bool includeProtected,
                       bool exactSource=false,int visual=0)
    {
        const auto list = activeList(target);
        const auto original = context.effects->byOwner.find(target);
        const auto saved = original == context.effects->byOwner.end() ? 0 : original->second.size();
        for (unsigned index = 0; index < list.size(); ++index) {
            const auto &effect = *list[index];
            // A sync interruption uses AbilityIs and CreatorIs even for
            // zero or invalid IDs, which ordinary VM queries treat as wildcards.
            if (exactSource && (effect.ability != query.ability || effect.creator != query.creator)) continue;
            if (visual && (!effect.engine || effect.engine->integers.size() <= 2 ||
                           effect.engine->integers[2] != visual)) continue;
            // EffectsHolder::RemoveMatchingEffects protects synchronised
            // and death effects from ordinary script-initiated removal.
            if (!query.matches(effect) ||
                (!includeProtected && effect.durationType >= 4 && effect.durationType <= 6)) continue;
            const bool equipment=includeProtected && query.durationType==ScriptEffect::equipmentDuration;
            endEffect({target,index,effect.id,includeProtected && !equipment,equipment},effect,index<saved);
        }
    }
    void endEffect(EffectRemoval removal,const ScriptEffect &effect,bool committed)
    {
        if (!removed.insert(&effect).second) return;
        if (committed) out.removals.push_back(removal);
        else for (auto &op : applied) if (&op.effect == &effect) op.effect.invalid = true;
        // EndEffect marks the record invalid before calling RemoveEffect.
        // Native handlers (e.g. visual effects) own their own teardown.
        if (context.scriptEffects && (effect.type == 7 || effect.type >= 12) && creature(removal.owner)) {
            auto ending = effect;
            ending.invalid = true;
            notifyEffect(removal.owner,ending,true);
            if (!ending.invalid) throw UnsupportedScript("Effect revalidation during removal");
        }
    }
    int effectsFlags(unsigned target)
    {
        if (!ccObject(target)) return 0;
        int flags = 0;
        if (creature(target)) {
            flags = defaultEffectFlags(context,target);
            ++out.worksheetReads;
        }
        for (const auto *effect : activeList(target))
            if (!effect->invalid && !removed.count(effect)) flags |= effect->flags;
        return flags;
    }
    std::vector<unsigned> effectOwners(unsigned creator) const
    {
        if (creator == ~0u) return {};
        if (!context.effectOwners) throw UnsupportedScript("Missing effect holder order");
        return context.effectOwners(creator);
    }
    void queryEffects(int command, int argc)
    {
        EffectQuery query;
        std::vector<unsigned> owners;
        if (command == EffectsByCreator) {
            if (argc != 2 && argc != 3) invalid();
            query.creator = object();
            query.ability = integer();
            if (argc == 3) query.type = integer();
            owners = effectOwners(query.creator);
        } else {
            if (argc < 3 || argc > 6) invalid();
            const auto target = object();
            if (target != ~0u) owners.push_back(target);
            query.type = integer();
            query.ability = integer();
            if (query.ability == -1) query.ability = 0;
            if (argc > 3) query.creator = object();
            if (argc > 4) query.durationType = integer();
            if (argc > 5) query.id = unsigned(integer());
        }
        ScriptArray::StructureArray result;
        for (const auto id : owners) {
            for (const auto *e : activeList(id)) if (query.matches(*e) && !removed.count(e)) {
                if (command == HasEffect) {
                    vm.StackPushInteger(1);
                    return;
                }
                // The VM stores mutable void pointers but all script setters
                // produce fresh values. Keep one stable copy per source for
                // the entire dispatch, even across nested script invocations.
                auto &copy = snapshots.try_emplace(e,*e).first->second;
                if (snapshots.size() > 4096) throw UnsupportedScript("Too many queried effects");
                result.push_back(&copy);
            }
        }
        if (command == HasEffect) vm.StackPushInteger(0);
        else {
            ScriptArray values(effectKind, &result);
            if (!vm.StackPushArray(&values)) invalid();
        }
    }
    const ScriptEffect *topAnimation(unsigned target) const
    {
        const ScriptEffect *best = nullptr;
        for (const auto *effect : activeList(target))
            if (!removed.count(effect) && effect->outranks(best)) best = effect;
        return best;
    }
    void readEffect(int command)
    {
        const auto *e = effectValue();
        // Empty handles return -1 for scalar values. A present handle
        // uses CDataArrays' per-type default at an absent index.
        if (command >= EffectInt && command <= EffectString) {
            const auto i = unsigned(integer());
            switch (command) {
            case EffectInt:
                vm.StackPushInteger(!e ? -1 : i < e->integers.size() ? e->integers[i] : 0); break;
            case EffectFloat:
                vm.StackPushFloat(!e ? -1.f : i < e->floats.size() ? e->floats[i] : 0.f); break;
            case EffectObject:
                vm.StackPushObject(e && i < e->objects.size() ? int(e->objects[i]) : -1); break;
            case EffectString:
                pushText(e && i < e->strings.size() ? e->strings[i].c_str() : ""); break;
            default: invalid();
            }
            return;
        }
        switch (command) {
        case EffectValid: vm.StackPushInteger(e && e->type && !e->invalid); break;
        case EffectId: vm.StackPushInteger(e ? int(e->id) : -1); break;
        case EffectType: vm.StackPushInteger(e ? e->type : -1); break;
        case EffectFlags: vm.StackPushInteger(e ? e->flags : -1); break;
        case EffectAnimation: vm.StackPushInteger(e ? e->animation : -1); break;
        case EffectCreator: vm.StackPushObject(e ? int(e->creator) : -1); break;
        case EffectAbility: vm.StackPushInteger(e ? e->ability : -1); break;
        case EffectDurationType: vm.StackPushInteger(e ? e->durationType : -1); break;
        default: invalid();
        }
    }
    float real()
    {
        float value;
        if (!vm.StackPopFloat(&value) || !std::isfinite(value)) invalid();
        return value;
    }
    void writeEffect(int command)
    {
        const auto *e = effectValue();
        ScriptEffect value;
        if (e) value = *e;
        auto assign = [&](auto &data, auto take, auto fallback) {
            const auto index = unsigned(integer());
            if (index >= 128) invalid();
            if (index >= data.size()) data.resize(index+1, fallback);
            data[index] = take();
        };
        switch (command) {
        case SetEffectFlags: value.flags = integer(); break;
        case SetEffectAnimation: value.animation = integer(); break;
        case SetEffectCreator: value.creator = object(); break;
        case SetEffectAbility: value.ability = integer(); break;
        case SetEngineInt: case SetEngineFloat: {
            // The engine arrays are shared by copied VM values until a
            // setter returns a new effect. Leave the original untouched.
            auto engine=value.engine ? std::make_shared<EffectEngineData>(*value.engine)
                                     : std::make_shared<EffectEngineData>();
            if (command==SetEngineInt) assign(engine->integers, [&] { return integer(); }, 0);
            else assign(engine->floats, [&] { return real(); }, 0.f);
            value.engine=std::move(engine);
            break;
        }
        case SetEffectInt: assign(value.integers, [&] { return integer(); }, 0); break;
        case SetEffectFloat: assign(value.floats, [&] { return real(); }, 0.f); break;
        case SetEffectObject: assign(value.objects, [&] { return object(); }, ~0u); break;
        case SetEffectString: assign(value.strings, [&] { return text(); }, std::string{}); break;
        default: invalid();
        }
        if (e) pushEffect(std::move(value));
        else if (!vm.StackPushEngineStructure(effectKind, nullptr)) invalid();
    }
    void applyVisual(unsigned target, ScriptEffect value, bool held=false)
    {
        if (out.applications.size() + applied.size() >= 256)
            throw std::runtime_error("Too many visual applications");
        if (!context.scriptEffects) {
            out.applications.push_back({target,std::move(value)});
            return;
        }
        if (!context.effects) throw UnsupportedScript("Missing live effect state");
        const bool instant = value.durationType == ScriptConst::EFFECT_DURATION_TYPE_INSTANT;
        if (!ScriptEffect::visualDuration(value.durationType))
            throw UnsupportedScript("Unsupported visual duration " + std::to_string(value.durationType));
        // ApplyVisualEffect retains the protected record but does not start
        // its presentation while a death effect owns the animation.
        const auto *top=value.durationType==ScriptEffect::protectedVisualDuration ? topAnimation(target) : nullptr;
        if (activeObject(target) && (!top || top->durationType!=ScriptConst::EFFECT_DURATION_TYPE_DEATH)) {
            if (instant && !context.modelLod) throw UnsupportedScript("Missing effect model LOD");
            if (instant && context.modelLod(target) > 2) value.invalid = true;
            if (!value.invalid) {
                auto engine = std::make_shared<EffectEngineData>();
                engine->integers = {0,0,value.integers.empty() ? 0 : value.integers[0]};
                if (held) {
                    engine->integers.resize(6);
                    engine->flags.resize(6);
                    engine->integers[5] = engine->flags[5] = 1;
                }
                value.engine = std::move(engine);
                if (value.objects.empty()) value.objects.push_back(target);
                else value.objects[0] = target;
            }
        }
        applied.push_back({target,std::move(value),true});
    }
    void applyDeath(unsigned target, ScriptEffect value)
    {
        // AddEffect rejects a second live death before invoking any actor
        // script. Invalid entries still occupy their slot until the update.
        if (value.durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH) {
            for (const auto *prior : activeList(target))
                if (!prior->invalid && !removed.count(prior) &&
                    prior->durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH) {
                    value.invalid = true;
                    break;
                }
        }
        if (!value.invalid) {
            value.durationType = ScriptConst::EFFECT_DURATION_TYPE_DEATH;
            value.animationPriority = 999;
            const int row = value.integers.empty() ? 0 : value.integers[0];
            const bool unsync = value.integers.size() < 2 || !value.integers[1];
            // GdaTables::GetDeathAnimation reads the target animation.
            value.animation = int(worksheets().number(unsync ? 0x67 : 0x66,row,0x2855abec).value_or(0));
            if (!value.animation) value.animation = 250;
            auto engine = value.engine ? std::make_shared<EffectEngineData>(*value.engine)
                                       : std::make_shared<EffectEngineData>();
            if (unsync) {
                // Integer 3 marks the unpaired variant. Flag 3 is separate
                // and only becomes true once ExecuteEffect fires DEATH.
                if (engine->integers.size() < 4) engine->integers.resize(4);
                engine->integers[3] = 1;
            }
            value.engine = std::move(engine);
            notifyEffect(target,value,false);
            if (!value.invalid) detail::queueEffectAnimation(context,out,target);
        }
        if (applied.size() >= 256) throw std::runtime_error("Too many nested effects");
        applied.push_back({target,std::move(value),true});
    }
    void clearPerception(unsigned actor)
    {
        if (out.perception.size() >= 512) throw std::runtime_error("Perception activation limit");
        out.perception.push_back(PerceptionChange::clear(actor));
    }
    void clearCommands(unsigned actor,bool hard)
    {
        if (out.commandEdits.size() >= 512) throw std::runtime_error("Actor command edit limit");
        out.commandEdits.emplace_back(false,unsigned(out.clearCommands.size()));
        out.clearCommands.emplace_back(actor,hard);
    }
    void changeProperty(unsigned actor,int stat,int mode,float amount,bool increment)
    {
        if (!context.statistics) throw UnsupportedScript("Missing creature property definitions");
        const bool health = stat == ScriptConst::PROPERTY_DEPLETABLE_HEALTH;
        const auto protectedActor = health ? immortal(actor) : std::nullopt;
        const auto count = out.propertyChanges.size();
        context.statistics->write(context,out.propertyChanges,actor,stat,mode,amount,increment,protectedActor);
        if (!context.scriptEffects || out.propertyChanges.size() == count) return;
        const auto &op = out.propertyChanges.back();
        if (health) healthChanged(actor,op.previous.current,op.next.current,protectedActor);
        else if (stat == ScriptConst::PROPERTY_DEPLETABLE_MANA_STAMINA)
            staminaChanged(actor,op.previous.current,op.next.current);
    }
    void staminaChanged(unsigned actor,float before,float now)
    {
        if (before <= 0 || now > 0) return;
        const int type = ScriptConst::EVENT_TYPE_MANA_STAM_DEPLETED;
        if (auto *holder = context.holder(actor)) {
            const auto &disabled = holder->disabledEvents;
            if (std::find(disabled.begin(),disabled.end(),type) != disabled.end()) return;
        }
        if (out.queued.size() >= 256) throw std::runtime_error("Script signal limit");
        AreaEvent event;
        event.type = type;
        event.creator = actor;
        out.queued.push_back({actor,actor,std::move(event),0});
    }
    void healthChanged(unsigned actor,float before,float now,std::optional<bool> protectedActor)
    {
        // OnHealthChanged receives a float old value and calls GetHealth
        // for the new one, truncating positive fractions below 1 to zero.
        // Dispatch immediately so later commands can see the death effect.
        if (before > 0 && now < 1) {
            if (!protectedActor.value_or(false)) {
                auto death = makeEffect(7,actor);
                death.durationType = ScriptConst::EFFECT_DURATION_TYPE_DEATH;
                death.integers = {1};
                applyDeath(actor,std::move(death));
            }
            clearPerception(actor);
        } else if (before <= 0 && now >= 1) {
            clearCommands(actor,true);
            EffectQuery death;
            death.durationType = ScriptConst::EFFECT_DURATION_TYPE_DEATH;
            removeEffects(actor,death,true);
        }
    }
    void objectsInShape(int argc,bool filter)
    {
        const int required=filter ? 7 : 6;
        if (argc!=required && argc!=required+1) invalid();
        auto input=filter ? array(ScriptArray::kObject) : nullptr;
        const int mask=integer(), shape=integer();
        const auto *at=locations.read(vm,true);
        const float angle=real(),reach=real();
        (void)real(); // Third dimension is ignored by FilterOrGetObjectsInShape.
        const bool living=argc>required && integer()!=0;
        ScriptArray::ObjectArray hits;
        auto visit=[&](unsigned id) {
            if (id==~0u || id==context.area.id || id==context.module.id) return;
            const auto *row=context.lookupObject ? context.lookupObject(id) : nullptr;
            if (!row || !(row->type & mask) || !activeObject(id)) return;
            if (living && health(id)<=0) return;
            const auto point=context.currentLocation(id,out);
            if (!point || point->area!=at->area) return;
            float space=0;
            if (row->type==ScriptConst::OBJECT_TYPE_CREATURE) {
                if (!context.appearance) throw UnsupportedScript("Missing shape target appearance");
                const auto cell=worksheets().number(2,int(context.appearance(id)),0xb04db298);
                space=.6f;
                if (cell) std::memcpy(&space,&*cell,sizeof(space));
            }
            if (intersectsShape(*at,shape,angle,reach,point->position,space)) hits.push_back(id);
        };
        if (at && at->area==context.area.id) {
            if (!context.lookupObject) throw UnsupportedScript("Missing area objects for shape");
            if (input) {
                for (int i=0;i<input->Size();++i) visit(*input->GetObjectVector()->At(i));
            } else for (const auto id : effectOwners(at->area)) visit(id);
        }
        ScriptArray result(&hits);
        if (!vm.StackPushArray(&result)) invalid();
    }
    void applyEffect(int argc, bool atLocation)
    {
        if (argc != 5 && argc != 6) invalid();
        const int durationType = integer();
        const auto *e = effectValue();
        const auto *location = atLocation ? locations.read(vm,true) : nullptr;
        const auto target = atLocation ? context.area.id : object();
        const auto duration = real();
        auto creator = object();
        const int ability = argc == 6 ? integer() : 0;
        if (!e || target == ~0u) return;
        if (atLocation) {
            // Location effects are owned by the area. The original accepts
            // that area itself, or an object in it, as the creator.
            if (!location || location->area != target) return;
            if (creator == ~0u) creator = target;
            if (creator != target && areaOf(creator,~0u) != target) return;
        }
        const auto type = actor(target) ? ScriptConst::OBJECT_TYPE_CREATURE : owner(target).type;
        if (type != ScriptConst::OBJECT_TYPE_CREATURE && type != ScriptConst::OBJECT_TYPE_PLACEABLE &&
            type != ScriptConst::OBJECT_TYPE_AREA && type != ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT) return;
        if (out.applications.size() + applied.size() >= 256)
            throw std::runtime_error("Too many effect applications");
        auto value = *e;
        if (location) {
            if (value.vectors.size() < 2) value.vectors.resize(2);
            value.vectors[0] = location->position;
            value.vectors[1] = location->direction();
        }
        value.creator = effectCreator(creator);
        value.ability = ability;
        const bool valid = durationType > 0 && (durationType <= 4 || durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH);
        value.durationType = valid ? durationType : ScriptConst::EFFECT_DURATION_TYPE_PERMANENT;
        if (durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY) {
            const auto ms = std::trunc(double(duration)*1000.0);
            if (ms < std::numeric_limits<int>::min() || ms > std::numeric_limits<int>::max()) invalid();
            value.durationMs = int(ms);
        }
        if (value.type == 4) {
            applyVisual(target,std::move(value));
            return;
        }
        if (!context.scriptEffects) {
            out.applications.push_back({target,std::move(value)});
            return;
        }
        if (!context.effects) throw UnsupportedScript("Missing live effect state");
        // EffectsManager::ApplyEffect handles native effect types first.
        // Other effects run the target's script before joining its list.
        // A script must never observe an unresolved native effect as live.
        if (type == ScriptConst::OBJECT_TYPE_CREATURE && value.type == 7) {
            applyDeath(target,std::move(value));
            return;
        }
        if (type == ScriptConst::OBJECT_TYPE_CREATURE && value.type == ScriptEffect::paralyze &&
            value.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY) {
            // The native handler freezes the current pose. There is no
            // APPLY_EFFECT script, animation lookup or added clip time.
            if (!value.invalid) {
                value.flags = ScriptEffect::paralyzeFlags;
                value.animationPriority = ScriptEffect::paralyzePriority;
                if (!value.engine) value.engine = std::make_shared<EffectEngineData>();
                detail::queueEffectAnimation(context,out,target);
            }
            applied.push_back({target,std::move(value),true});
            return;
        }
        if (value.type==5 && (value.durationType==ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY ||
                              value.durationType==ScriptConst::EFFECT_DURATION_TYPE_PERMANENT)) {
            if (value.objects.empty()) value.objects.resize(1);
            value.objects[0]=allocateObject();
            applied.push_back({target,std::move(value),true});
            return;
        }
        if ((value.type == 9 || value.type == 10 || value.type == 11) &&
            (value.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY ||
             value.durationType == ScriptConst::EFFECT_DURATION_TYPE_PERMANENT)) {
            // ApplyMovementRate and ApplyAlpha update the holder's
            // multipliers without invoking a script or animation.
            applied.push_back({target,std::move(value),true});
            return;
        }
        if (value.type == 6 && value.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY) {
            // ApplyCameraShake forwards the four floats and duration to
            // the presentation layer. No actor event is raised here.
            applied.push_back({target,std::move(value),true});
            return;
        }
        const bool persistentModifier = value.durationType == ScriptConst::EFFECT_DURATION_TYPE_PERMANENT &&
                                        value.persistentStat();
        if (type != ScriptConst::OBJECT_TYPE_CREATURE ||
            (value.durationType != ScriptConst::EFFECT_DURATION_TYPE_INSTANT &&
             value.durationType != ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY && !persistentModifier))
            throw UnsupportedScript("Unsupported effect handler " + std::to_string(value.type) +
                                    " duration " + std::to_string(value.durationType));
        applyScriptEffect(target,std::move(value));
    }
    void checkPair(unsigned target, ScriptEffect &value)
    {
        if (!synchronizedEffect(value,context.worksheets)) return;
        EffectQuery source;
        source.creator = value.creator;
        source.ability = value.ability;
        // The priority gate cancels the creator's side. The separation
        // gate instead cancels the opposite member of the pair.
        const auto *top = topAnimation(target);
        if (top && top->animationPriority >= value.animationPriority) {
            value.invalid = true;
            if (ccObject(value.creator)) removeEffects(value.creator,source,false,true);
            return;
        }
        const auto distanceBits = worksheets().number(0x65,value.ability,0x909085da);
        const auto partner = value.partnerFor(target);
        if (!distanceBits || !ccObject(partner)) return;
        const auto a = context.currentLocation(target,out), b = context.currentLocation(partner,out);
        if (!a || !b) return;
        const auto x = a->position, y = b->position;
        const float distance = ScriptVector{x.x-y.x,x.y-y.y,x.z-y.z}.magnitude();
        float limit;
        std::memcpy(&limit,&*distanceBits,sizeof(limit));
        if (distance > limit + 1.0) {
            value.invalid = true;
            removeEffects(partner,source,false,true);
        }
    }
    void timeReaction(unsigned target, ScriptEffect &value)
    {
        using namespace ScriptConst;
        const bool instant = value.durationType == EFFECT_DURATION_TYPE_INSTANT;
        if (instant) {
            // EffectsManager::ApplyEffect won't restart an instant reaction
            // of the same type, even with a different creator or ability.
            for (const auto *active : activeList(target)) {
                if (active->type == value.type && !active->invalid && !removed.count(active)) {
                    value.invalid = true;
                    return;
                }
            }
        } else if (value.durationType != EFFECT_DURATION_TYPE_TEMPORARY) return;

        const auto partner = value.partnerFor(target);
        const auto clip = context.effectClip ? context.effectClip(target,value.animation,partner) : std::nullopt;
        // Without a live model AnimBase::IsAnimationLooping consults the
        // worksheet flag. A one-shot still requires the actor's own length.
        const bool looping = clip ? clip->looping :
            (worksheets().number(0,value.animation,0x12a02374).value_or(0) & 1) != 0;
        if (!instant && looping) return;
        if (!clip || clip->milliseconds < 0)
            throw UnsupportedScript("Missing effect animation timing " + std::to_string(value.animation));
        if (instant) {
            value.durationType = EFFECT_DURATION_TYPE_TEMPORARY;
            value.durationMs = clip->milliseconds;
        } else {
            if (value.durationMs > std::numeric_limits<int>::max() - clip->milliseconds)
                throw UnsupportedScript("Effect duration overflow");
            value.durationMs += clip->milliseconds;
        }
    }
    void applyScriptEffect(unsigned target, ScriptEffect value)
    {
        if (value.type < 12 || value.type == 0x415)
            throw UnsupportedScript("Unsupported effect handler " + std::to_string(value.type) +
                                    " duration " + std::to_string(value.durationType));
        if (!value.invalid) checkPair(target,value);
        if (!value.invalid) notifyEffect(target,value,false);
        if (!value.invalid && value.animationPriority>0) {
            timeReaction(target,value);
            if (!value.engine) value.engine=std::make_shared<EffectEngineData>();
            if (!value.invalid) detail::queueEffectAnimation(context,out,target);
        }
        if (applied.size() >= 256) throw std::runtime_error("Too many nested effects");
        applied.push_back({target,std::move(value),true});
    }
    void applyEquipmentEffect(unsigned target, unsigned itemId, const EquipmentEffect &property)
    {
        // OnItemEquipped applies stats and properties before EVENT_TYPE_EQUIP.
        // Each application is visible to the next property on this same item.
        if (!context.scriptEffects || !context.effects)
            throw UnsupportedScript("Missing equipment effect dispatcher");
        auto value = makeEffect(property.type);
        value.creator = itemId;
        value.durationType = ScriptEffect::equipmentDuration;
        value.integers.assign(property.integers.begin(),property.integers.end());
        value.floats.assign(property.floats.begin(),property.floats.end());
        applyScriptEffect(target,std::move(value));
    }
    void modifyEffectProperties(bool remove)
    {
        const auto *effect = effectValue();
        if (!effect || !effect->modifiesProperty() || !creature(selfId)) return;
        if (!context.statistics) throw UnsupportedScript("Missing creature property definitions");
        auto adjust = [&](int stat,float amount) {
            changeProperty(selfId,stat,ScriptConst::PROPERTY_VALUE_MODIFIER,amount,true);
        };
        // ApplyOrRemoveEffectModifyProperty treats -1000 as all six primary
        // attributes. A zero secondary property terminates the list.
        for (unsigned i = 0; i < 3 && i < effect->integers.size(); ++i) {
            const int stat = effect->integers[i];
            if (i && !stat) break;
            float amount = i < effect->floats.size() ? effect->floats[i] : 0.f;
            if (remove) amount = -amount;
            if (stat == -1000) {
                for (int id = ScriptConst::PROPERTY_ATTRIBUTE_STRENGTH;
                     id <= ScriptConst::PROPERTY_ATTRIBUTE_CONSTITUTION; ++id) adjust(id,amount);
            } else adjust(stat,amount);
        }
    }
    unsigned areaOf(unsigned obj, unsigned missing)
    {
        // A resident NPC or projectile may belong to neither the party nor
        // the dispatch owner. Consult its actual scene before falling back.
        if (obj == ~0u) return missing;
        if (context.location)
            if (const auto location = context.location(obj)) return location->area;
        const bool local = (obj == context.owner.id && obj != context.module.id &&
                            obj != context.area.id) || partyContains(obj);
        return local ? context.area.id : missing;
    }
    void achievement(int command,int argc)
    {
        if (argc != (command == IncrementAchievement ? 2 : 1)) invalid();
        const bool named = command == HasAchievement || command == UnlockAchievement;
        const bool unlock = command == UnlockAchievement || command == UnlockAchievementId;
        const bool increment = command == IncrementAchievement;
        // OnlineFeatures::InitializeOfflineAchievements uses row IDs as
        // profile indices and performs a case-sensitive name lookup.
        constexpr int table = 0x10c;
        constexpr unsigned nameColumn = 0xbb263395;
        unsigned index = ~0u;
        if (named) {
            const auto name = text();
            const auto &rules = worksheets();
            if (!name.empty()) for (const auto row : rules.rowIds(table)) {
                if (unsigned(row) >= 400) continue;
                if (rules.text(table,row,nameColumn) == name) { index = unsigned(row); break; }
            }
        } else index = unsigned(integer());
        const int amount = increment ? integer() : 0;
        AchievementProgress value;
        if (auto it = out.achievements.find(index); it != out.achievements.end()) value = it->second;
        else if (context.progression) {
            const auto &previous = context.progression->achievements;
            auto old = previous.find(index);
            if (old != previous.end()) value = old->second;
        }
        if (!unlock && !increment) {
            vm.StackPushInteger(command == AchievementCount ? value.count : int(value.unlocked));
            return;
        }
        bool awarded = false;
        if (index < 400) {
            const auto &rules = worksheets();
            const auto &rows = rules.rowIds(table);
            if (std::binary_search(rows.begin(),rows.end(),int(index))) {
                const int required = int(rules.number(table,int(index),0xe43d219b).value_or(1));
                if (increment) {
                    value.count = int(unsigned(value.count)+unsigned(amount));
                    if (value.count >= required) value.count = required;
                }
                if ((unlock || value.count >= required) && !value.unlocked &&
                    !rules.text(table,int(index),nameColumn).empty()) {
                    value.unlocked = true;
                    awarded = true;
                }
                if (increment || awarded) out.achievements[index] = value;
            }
        }
        if (increment) vm.StackPushInteger(awarded);
    }
    void updateEvent(int id)
    {
        AreaEvent value = *eventValue();
        if (id == SetCreator) value.creator = object();
        else if (id == SetEventType) value.type = integer();
        else {
            const unsigned index = unsigned(integer());
            if (index >= 128) invalid();
            if (id == SetString) {
                if (index >= value.strings.size()) value.strings.resize(index+1);
                value.strings[index] = text();
            } else if (id == SetObject) {
                if (index >= value.objects.size()) value.objects.resize(index+1, ~0u);
                value.objects[index] = object();
            } else if (id == SetEventFloat) {
                if (index >= value.floats.size()) value.floats.resize(index+1);
                value.floats[index] = real();
            } else if (id == SetEventLocation) {
                if (index >= value.vectors.size()) value.vectors.resize(index+1);
                value.vectors[index] = locations.read(vm)->position;
            } else {
                if (index >= value.integers.size()) value.integers.resize(index+1);
                value.integers[index] = integer();
            }
        }
        publish(std::move(value));
    }
    void signal(int id, int argc)
    {
        float delay = 0;
        if (id == DelayEvent && (!vm.StackPopFloat(&delay) || !std::isfinite(delay) || delay < 0))
            invalid();
        const auto recipient = object();
        auto value = *eventValue();
        if (id == SignalEvent && argc == 3 && integer())
            throw UnsupportedScript("Immediate signal requires receiver dispatch");
        if (id == DelayEvent && argc == 4) {
            auto script = text();
            if (!script.empty()) value.script = std::move(script);
        }
        if (recipient == ~0u) return;
        if (!actor(recipient)) owner(recipient);
        if (out.queued.size() >= 256) throw std::runtime_error("Script signal limit");
        out.queued.push_back({selfId, recipient, std::move(value), delay});
    }
    std::string text(bool resource = false)
    {
        ECString s;
        if (!(resource ? vm.StackPopResource(&s) : vm.StackPopString(&s))) invalid();
        return narrow(s);
    }
    const std::vector<Object> &activeParty() const
    {
        return out.partyUpdate ? out.partyUpdate->active : context.party;
    }
    const std::vector<PoolMember> *followerPool() const
    {
        return out.partyUpdate ? &out.partyUpdate->pool : context.pool;
    }
    const std::vector<unsigned> &selectedParty() const
    {
        return out.partyUpdate ? out.partyUpdate->selected : context.selected;
    }
    unsigned controlledActor() const
    {
        return out.partyUpdate ? out.partyUpdate->controlled : context.controlled;
    }
    unsigned partyLeader() const
    {
        return out.partyUpdate ? out.partyUpdate->leader : context.leader;
    }
    PartyUpdate &editParty()
    {
        if (!context.pool) throw UnsupportedScript("Missing party pool");
        if (!out.partyUpdate) {
            auto &party = out.partyUpdate.emplace();
            party.pool = *context.pool;
            party.active = context.party;
            party.selected = context.selected;
            party.controlled = context.controlled;
            party.leader = context.leader;
        }
        return *out.partyUpdate;
    }
    void setControl(unsigned id, bool enabled, bool primary)
    {
        if (!creature(id)) return;
        out.actorUpdates[id].controllable = enabled;
        if (!partyContains(id) || (enabled && !primary)) return;

        auto available = [&](unsigned candidate) {
            const auto staged = out.actorUpdates.find(candidate);
            if (staged != out.actorUpdates.end() && staged->second.controllable) {
                if (!*staged->second.controllable) return false;
            } else if (const auto *holder = context.holder(candidate); holder && !holder->controllable) {
                return false;
            }
            const float hp = property(candidate,ScriptConst::PROPERTY_DEPLETABLE_HEALTH,
                                      ScriptConst::PROPERTY_VALUE_CURRENT);
            if (!std::isfinite(hp)) invalid();
            return hp >= 1.f;
        };
        PartySelection choice{selectedParty()};
        if (choice.ids.empty() && controlledActor() != ~0u) choice.ids.push_back(controlledActor());
        const bool single = primary || choice.ids.size() == 1;
        if (primary) {
            if (!available(id) || !choice.single(id)) return;
        } else if (!choice.deselect(id,activeParty(),available)) return;

        // SetSelection notifies tutorial scripts before the controlled actor
        // changes. EVENT_TYPE_ON_SELECT belongs only to manual selection.
        if (single && choice.ids.front() != partyLeader()) {
            constexpr int event = ScriptConst::EVENT_TYPE_TRAINING_FOLLOWER_SELECTED;
            const auto state = trainingState();
            if (state.accepts(event,0)) deliverTraining(event,state.mode);
        }
        auto &party = editParty();
        party.controlled = choice.ids.front();
        party.selected = std::move(choice.ids);
    }
    const PoolMember *poolMember(unsigned id) const
    {
        if (followerPool()) for (auto &member : *followerPool()) if (member.id == id) return &member;
        return nullptr;
    }
    std::optional<FollowerApproval> followerApproval(unsigned id) const
    {
        auto staged = out.approvalChanges.find(id);
        if (staged != out.approvalChanges.end()) return staged->second;
        if (context.progression) {
            const auto &live = context.progression->approvalChanges;
            if (auto previous = live.find(id); previous != live.end()) return previous->second;
        }
        if (context.inventory) {
            const auto &saved = context.inventory->approvals;
            if (auto previous = saved.find(id); previous != saved.end()) return previous->second;
        }
        return {};
    }
    void approval(int command,int argc)
    {
        if (command == AdjustApproval) {
            if (argc != 2 && argc != 3) invalid();
        } else if (argc != (command == GetApproval ? 1 : 2)) invalid();
        const auto id = object();
        auto entry = followerApproval(id);
        if (command == GetApproval) {
            vm.StackPushInteger(entry ? entry->level : 0);
            return;
        }
        const int argument = integer();
        if (command == AdjustApproval && argc == 3 && integer() && poolMember(id)) {
            // CCParty reports the requested delta, including at a clamp.
            if (out.approvalNotices.size() >= 512) throw UnsupportedScript("Approval notice limit");
            out.approvalNotices.emplace_back(id,argument);
        }
        if (command == EnableApproval) {
            if (bool(argument) == bool(entry)) return;
            if (argument) entry.emplace();
            else entry.reset();
        } else {
            if (!entry) return;
            if (command == AdjustApproval) entry->adjust(argument);
            else {
                entry->description = unsigned(argument);
                entry->literal.clear();
            }
        }
        if (out.approvalChanges.size() >= 4096 && !out.approvalChanges.count(id))
            throw UnsupportedScript("Follower approval limit");
        out.approvalChanges[id] = std::move(entry);
    }
    const Object *actor(unsigned id) const
    {
        for (auto &member : activeParty()) if (member.id == id) return &member;
        return poolMember(id);
    }
    const ScriptObject *resolveOwner(unsigned id) const
    {
        if (id == context.owner.id) return &context.owner;
        if (id == context.area.id && id != ~0u) return &context.area;
        if (id == context.module.id && id != ~0u) return &context.module;
        if (id == ~0u || !context.lookupObject) invalid();
        const auto *obj = context.lookupObject(id);
        if (obj && obj->id != id) invalid();
        return obj;
    }
    const ScriptObject &owner(unsigned id) const
    {
        if (const auto *obj = resolveOwner(id)) return *obj;
        invalid();
    }
    int localInt(unsigned id, const std::string &name) const
    {
        for (auto it = out.locals.rbegin(); it != out.locals.rend(); ++it)
            if (it->object == id && it->name == name) return it->value;
        return lookup(owner(id).locals.integers, name);
    }
    float localFloat(unsigned id, const std::string &name) const
    {
        for (auto it = out.reals.rbegin(); it != out.reals.rend(); ++it)
            if (it->object == id && it->name == name) return it->value;
        return lookup(owner(id).locals.reals, name);
    }
    unsigned localObject(unsigned id, const std::string &name) const
    {
        for (auto it = out.objectLocals.rbegin(); it != out.objectLocals.rend(); ++it)
            if (it->object == id && it->name == name) return it->value;
        const auto &objects = owner(id).locals.objects;
        const auto it = objects.find(name);
        return it == objects.end() ? ~0u : it->second;
    }
    std::string localString(unsigned id, const std::string &name) const
    {
        for (auto it = out.strings.rbegin(); it != out.strings.rend(); ++it)
            if (it->object == id && it->name == name) return it->value;
        return lookup(owner(id).locals.strings, name);
    }
    std::unique_ptr<ScriptArray> array(int kind)
    {
        ScriptArray *value = nullptr;
        if (!vm.StackPopArray(&value)) invalid();
        std::unique_ptr<ScriptArray> owned(value);
        if (!owned || owned->type != kind) invalid();
        return owned;
    }
    void loadCutscene()
    {
        CutsceneRequest request{text(true), object(), integer(), 0, {}};
        auto tags = array(ScriptArray::kString);
        auto ids = array(ScriptArray::kObject);
        request.lastOption = integer();
        if (!context.hasCutscene) throw UnsupportedScript("Missing cutscene lookup");
        if (!context.hasCutscene(request.resource)) return;
        if (context.skipCutscenes) {
            // LOADCUTSCENE's disableCutscenes branch runs the CUT end
            // script synchronously before the calling script resumes.
            if (!context.cutsceneEndScript) throw UnsupportedScript("Missing cutscene callback lookup");
            auto end = context.cutsceneEndScript(request.resource);
            out.skippedCutscenes.push_back(request.resource);
            if (!end.empty()) invoke(std::move(end),~0u,false);
            return;
        }
        if (out.cutscene || tags->Size() > ids->Size()) invalid();
        for (int i = 0; i < tags->Size(); ++i) {
            auto *tag = *tags->GetStringVector()->At(i);
            if (!tag) invalid();
            request.bindings.push_back({*ids->GetObjectVector()->At(i), narrow(*tag)});
        }
        out.cutscene = std::move(request);
    }
    const Plots &plots() const
    {
        if (!context.plots) throw UnsupportedScript("Missing campaign plots");
        return *context.plots;
    }
    void plotInfo(int command)
    {
        auto name = text();
        const auto *plot = command == GetPlotGuid ? plots().byResource(name) : plots().find(name);
        if (command == GetPlotName) vm.StackPushInteger(plot ? plot->name : -1);
        else if (command == GetPlotGuid) pushText(plot ? plot->guid.c_str() : "");
        else if (command == GetPlotResRef) pushText(plot ? plot->resource.c_str() : "");
        else {
            const auto number = unsigned(integer());
            const PlotFlag *flag = nullptr;
            if (plot) {
                const auto it = plot->flags.find(number);
                if (it != plot->flags.end()) flag = &it->second;
            }
            if (command == GetPlotReward) vm.StackPushInteger(flag ? flag->reward : 0);
            else pushText(flag ? flag->name.c_str() : "");
        }
    }
    bool runPlotScript(const Plot &plot, int flag, unsigned source, bool setting = false,
                       bool value = false, bool old = false)
    {
        // PlotManager::RunPlotScript keeps its default result of -1 when
        // there is no controlled creature, or the script has no int return.
        if (controlledActor() == ~0u) return true;
        if (!actor(controlledActor())) throw UnsupportedScript("Missing controlled plot actor");
        if (!context.bank && !scripts.resources().count(key(plot.script)))
            throw UnsupportedScript("Missing plot program bank");
        AreaEvent event{int(setting ? ScriptConst::EVENT_TYPE_SET_PLOT : ScriptConst::EVENT_TYPE_GET_PLOT),
                        controlledActor(), {0, flag, int(value), int(old), int(flag > 127), plot.entryType},
                        ~0u, {source}, {plot.guid, plot.resource}};
        const auto *previous = current;
        current = &event;
        ++out.plotScripts;
        invoke(plot.script, controlledActor());
        current = previous;
        int type = 0, result = -1;
        vm.GetReturnInteger(&type, &result);
        return result != 0;
    }
    bool stored(const Plot &plot, int flag) const
    {
        if (unsigned(flag) >= 128) return false;
        for (auto it = out.plotChanges.rbegin(); it != out.plotChanges.rend(); ++it)
            if (it->flag == flag && it->guid == plot.guid) return it->value;
        if (context.livePlots) {
            const auto &values = context.livePlots->values;
            const auto it = values.find({plot.guid, flag});
            if (it != values.end()) return it->second;
        }
        return plots().stored(plot, flag, context.plotSnapshot);
    }
    bool getFlag(const std::string &name, int flag, bool run, unsigned source)
    {
        ++out.plotReads;
        const auto *plot = plots().find(name);
        if (!plot) return plots().savedOnly(name, flag, context.plotSnapshot);
        bool result = false;
        if (!plot->script.empty() && (flag > 127 || run))
            result = runPlotScript(*plot, flag, source);
        return flag > 127 ? result : stored(*plot, flag);
    }
    void setFlag(const std::string &name, int flag, bool value, bool run, unsigned source)
    {
        const auto *plot = plots().find(name);
        if (!plot) return;
        while (flag >= 0 && plot->flags.count(unsigned(flag))) {
            const bool old = stored(*plot, flag);
            if (!plot->script.empty() && (flag > 127 || run))
                runPlotScript(*plot, flag, source, true, value, old);
            if (out.plotChanges.size() >= 1024) throw std::runtime_error("Plot change limit");
            out.plotChanges.push_back({plot->guid, flag, source, old, value});
            // Tutorial flags chain to the next consecutive entry without
            // invoking ordinary low-flag scripts (PlotManager::SetPlotFlag).
            if (!value || old || !context.worksheets || flag == std::numeric_limits<int>::max()) return;
            ++out.worksheetReads;
            if (!context.worksheets->number(0x6c, plot->entryType, 0x12e4743c).value_or(0)) return;
            ++flag;
            run = false;
            source = ~0u;
        }
    }
    bool hasText(unsigned id) const override
    {
        if (!turn->hasText) throw UnsupportedScript("Missing dialog text lookup");
        return turn->hasText(id);
    }
    bool seen(unsigned id) const override
    {
        return (turn->history && turn->history->count(id)) ||
               std::find(out.seenLines.begin(), out.seenLines.end(), id) != out.seenLines.end();
    }
    void markSeen(unsigned id) override
    {
        if (!seen(id)) out.seenLines.push_back(id);
    }
    bool condition(const DialogAction &gate, bool isAmbient) override
    {
        parameter = gate.parameter;
        ambient = isAmbient;
        bool script = true;
        if (!gate.script.empty()) {
            invoke(gate.script, context.owner.id);
            int type{}, value{};
            script = vm.GetReturnInteger(&type, &value) && value;
        }
        const bool plot = gate.plot.empty() ||
                          getFlag(gate.plot, gate.flag, true, context.owner.id) == gate.value;
        return script && plot;
    }
    void action(const DialogAction &op, bool isAmbient) override
    {
        parameter = op.parameter;
        ambient = isAmbient;
        if (!op.script.empty()) invoke(op.script, context.owner.id);
        if (!op.plot.empty()) setFlag(op.plot, op.flag, op.value, true, context.owner.id);
    }
    void activate(std::string_view tag, bool enabled) override
    {
        out.actorSwitches.push_back({std::string(tag), enabled});
    }
    void transition()
    {
        if (!context.canEnter || out.transition) invalid();
        Transition request{text(), text(), selfId};
        if (context.canEnter(request)) {
            out.transition = std::move(request);
            vm.StackPushInteger(1);
        } else vm.StackPushInteger(0);
    }
    std::optional<Placeable> placeableFor(unsigned id) const
    {
        if (id == ~0u) return {};
        if (id == context.owner.id) {
            if (context.owner.type == ScriptConst::OBJECT_TYPE_PLACEABLE) return context.placeable;
            return {};
        }
        if (context.lookupPlaceable) return context.lookupPlaceable(id);
        if (actor(id) || id == context.area.id || id == context.module.id) return {};
        if (context.lookupObject) {
            const auto *target = context.lookupObject(id);
            if (!target || target->type != ScriptConst::OBJECT_TYPE_PLACEABLE) return {};
        }
        throw UnsupportedScript("Missing placeable state lookup");
    }
    int placeableState(unsigned id,const Placeable &object) const
    {
        for (auto it=out.placeableStates.rbegin(); it!=out.placeableStates.rend(); ++it)
            if (it->first == id) return it->second;
        return object.state;
    }
    void setState(unsigned id,const Placeable &object,int requested)
    {
        if (!object.states || object.states->empty()) return;
        const auto index = std::uint16_t(requested);
        if (placeableState(id,object) == index) return;
        const unsigned next = index < object.states->size() ? index : 0;
        if (out.placeableStates.size() >= 512) throw UnsupportedScript("Placeable state change limit");
        out.placeableStates.emplace_back(id,int(next));
        if (id == context.owner.id) out.state = int(next);
        const auto &row = object.states->at(next);
        if (!row[0].id && !row[1].id) {
            if (id == context.owner.id) out.interactive = false;
            else out.interactionChanges.emplace_back(id,false);
        }
    }
    void actionResult()
    {
        const auto &object = context.placeable;
        const ActionResult result{integer(), integer() != 0, integer() != 0};
        if (result.updateState && result.action && object.states) {
            const auto currentState = unsigned(out.state.value_or(object.state));
            if (currentState < object.states->size())
                for (auto entry : object.states->at(currentState)) {
                    if (entry.id != result.action) continue;
                    const auto next = result.variation ? entry.alternate : entry.normal;
                    if (next != 0xffff) setState(context.owner.id,object,next);
                    break;
                }
        }
        // Clear the current action now. Further commands in this same
        // script must observe the updated state and the invalid action.
        out.action = result;
    }
    template<class... T> void formatted(const char *format, T... values)
    {
        char text[192];
        const int n = std::snprintf(text,sizeof(text),format,values...);
        if (n < 0 || std::size_t(n) >= sizeof(text)) invalid();
        pushText(text);
    }
    void toString()
    {
        ScriptStackValue value;
        if (!vm.StackPopValue(&value)) invalid();
        if (value.tag == Scripting::ScriptType::Int) {
            pushText(std::to_string(value.value.i).c_str());
        } else if (value.tag == Scripting::ScriptType::Float) {
            if (!std::isfinite(value.value.f)) invalid();
            formatted("%f",double(value.value.f));
        } else if (value.tag == Scripting::ScriptType::Object) {
            const auto id = value.value.u;
            if (id == ~0u) pushText(L"");
            else if (auto member = actor(id)) pushText(member->tag.c_str());
            else if (auto entry = item(id)) pushText(entry->tag.c_str());
            else if (id == context.module.id || id == context.area.id) pushText(L"OBJECT_INVALID");
            else if (id == context.owner.id) pushText(context.owner.tag.c_str());
            else if (context.lookupObject) {
                auto obj = context.lookupObject(id);
                if (!obj) pushText(L"");
                else if (!ccObject(id)) pushText(L"OBJECT_INVALID");
                else pushText(obj->tag.c_str());
            } else throw UnsupportedScript("Missing live object directory");
        } else pushText(L"(can not cast variable to string)");
    }
    const Hostility &groups() const
    {
        if (modifiedGroups) return *modifiedGroups;
        if (!context.hostility) throw UnsupportedScript("Missing group hostility");
        return *context.hostility;
    }
    void changeGroups(unsigned first, unsigned second, int value)
    {
        if (!modifiedGroups) modifiedGroups = groups();
        if (modifiedGroups->set(first, second, value))
            out.groupChanges.push_back({first, second, value == 1});
    }
    std::optional<bool> immortal(unsigned id) const
    {
        auto change = out.actorUpdates.find(id);
        if (change != out.actorUpdates.end() && change->second.immortal) return change->second.immortal;
        if (context.immortal) return context.immortal(id);
        if (auto *actor = context.actorData(id)) return actor->immortal;
        return std::nullopt;
    }
    Actor &editAbilities(unsigned id)
    {
        auto [it,inserted] = pendingAbilities.try_emplace(id);
        if (inserted) {
            const auto *source = context.actorData(id);
            if (!source) throw UnsupportedScript("Missing actor abilities");
            it->second.id = id;
            it->second.abilities = source->abilities;
        }
        return it->second;
    }
    const Actor *abilitySource(unsigned id) const
    {
        auto it = pendingAbilities.find(id);
        return it != pendingAbilities.end() ? &it->second : context.actorData(id);
    }
    bool hasAbility(unsigned id,int ability,bool modal = false) const
    {
        if (modal) {
            auto found = out.actorUpdates.find(id);
            if (found != out.actorUpdates.end() && found->second.activeModals) {
                const auto &values = *found->second.activeModals;
                return std::find(values.begin(),values.end(),ability) != values.end();
            }
        }
        if (!modal && pendingAbilities.count(id)) {
            const auto &values = pendingAbilities.at(id).abilities;
            return std::find(values.begin(),values.end(),ability) != values.end();
        }
        const auto &query = modal ? context.modalActive : context.hasAbility;
        if (query) return query(id,ability);
        const auto *actor = context.actorData(id);
        if (!actor || (modal && !actor->activeModals)) throw UnsupportedScript("Missing actor abilities");
        const auto &list = modal ? *actor->activeModals : actor->abilities;
        return std::find(list.begin(),list.end(),ability) != list.end();
    }
    void setModal(unsigned id,int ability,bool enabled)
    {
        if (!creature(id)) return;
        auto &pending = out.actorUpdates[id].activeModals;
        if (!pending) {
            const auto *source = context.actorData(id);
            if (!source || !source->activeModals) throw UnsupportedScript("Missing active modal list");
            pending = *source->activeModals;
        }
        const auto found = std::find(pending->begin(),pending->end(),ability);
        if (enabled == (found != pending->end())) return;
        if (enabled) pending->push_back(ability);
        else pending->erase(found);

        // SetModalAbilityGUI changes the list even when weapon types
        // suppress the animation. Read the actual hand slots without
        // GETITEMINEQUIPSLOT's main-hand substitution for a bite.
        const auto &rules = worksheets();
        auto tree = rules.text(1,ability,0x70f463fa);
        if (tree.empty()) return;
        const auto &source = belongings(id);
        const auto &holder = source.holders.at(id);
        const auto &changes = edits(source);
        auto allows = [&](unsigned slot) {
            for (const auto &entry : changes.worn(id,holder)) {
                if (entry.set != holder.activeSet || entry.slot != slot) continue;
                const auto *item = source.find(entry.id,&changes);
                if (!item) throw UnsupportedScript("Missing modal animation equipment");
                return rules.number(6,item->base,0x074dc804).value_or(1) == 1;
            }
            return true;
        };
        if (!allows(ScriptConst::INVENTORY_SLOT_MAIN) &&
            !allows(ScriptConst::INVENTORY_SLOT_OFFHAND)) return;
        ActorCommand animation;
        animation.type = ScriptConst::COMMAND_TYPE_PLAY_ANIMATION;
        animation.isStatic = true;
        animation.sequence = detail::commandSequence(context,out);
        animation.integers = {enabled ? 0x88 : 0x89,enabled ? 1 : 2,0,0,0,0,0,1};
        animation.floats = {0,0,0,1};
        animation.strings.push_back(std::move(tree));
        detail::queueCommand(out,{id,std::move(animation),true,enabled ? -1 : 0});
    }
    bool creature(unsigned id) const
    {
        if (id == ~0u) return false;
        if (actor(id)) return true;
        if (id == context.owner.id || id == context.module.id || id == context.area.id)
            return owner(id).type == ScriptConst::OBJECT_TYPE_CREATURE;
        if (!context.lookupObject) throw UnsupportedScript("Missing live object directory");
        const auto *value = context.lookupObject(id);
        return value && value->type == ScriptConst::OBJECT_TYPE_CREATURE;
    }
    float property(unsigned actor, int stat, int mode) const
    {
        if (context.statistics)
            return context.statistics->get(context, out.propertyChanges, actor, stat, mode);
        if (!context.property) throw UnsupportedScript("Missing actor property");
        return context.property(actor, stat, mode);
    }
    bool partyContains(unsigned id) const
    {
        return std::any_of(activeParty().begin(), activeParty().end(),
                           [id](const auto &member) { return member.id == id; });
    }
    bool ccObject(unsigned id) const
    {
        if (id == ~0u) return false;
        if (actor(id)) return true;
        const ScriptObject *value = nullptr;
        if (id == context.owner.id || id == context.module.id || id == context.area.id)
            value = &owner(id);
        else if (context.lookupObject) value = context.lookupObject(id);
        else throw UnsupportedScript("Missing live object directory");
        if (!value) return false;
        switch (value->type) {
        case ScriptConst::OBJECT_TYPE_CREATURE: case ScriptConst::OBJECT_TYPE_ITEM:
        case ScriptConst::OBJECT_TYPE_PLACEABLE: case ScriptConst::OBJECT_TYPE_TRIGGER:
        case ScriptConst::OBJECT_TYPE_WAYPOINT: case ScriptConst::OBJECT_TYPE_SOUND:
        case ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT: case ScriptConst::OBJECT_TYPE_STORE:
        case ScriptConst::OBJECT_TYPE_PROJECTILE:
            return true;
        default: return false;
        }
    }
    CreationState &creation(unsigned id)
    {
        if (!context.creation || id != context.creation->actor.id)
            throw UnsupportedScript("Missing character creation actor");
        if (!out.creation) {
            out.creation = std::make_shared<CreationState>(*context.creation);
            out.creation->bind(*creationInput);
        }
        return *out.creation;
    }
    const Quickslots *quickslots(unsigned id) const
    {
        if (context.creation && id == context.creation->actor.id) return &context.creation->quickslots;
        auto edit = out.actorUpdates.find(id);
        if (edit != out.actorUpdates.end() && edit->second.quickslots) return &*edit->second.quickslots;
        if (context.progression) {
            const auto &all = context.progression->quickslots;
            if (auto found = all.find(id); found != all.end()) return &found->second;
        }
        return nullptr;
    }
    Quickslots &editQuickslots(unsigned id)
    {
        auto &edit = out.actorUpdates[id].quickslots;
        if (!edit) {
            if (const auto *prior = quickslots(id)) edit.emplace(*prior);
            else edit.emplace();
        }
        return *edit;
    }
    void characterCommand(int command,int argc)
    {
        if (argc < 1 || argc > 4) invalid();
        auto id = object();
        auto arity = [&](int low,int high) { if (argc < low || argc > high) invalid(); };
        if (command == GetAbilityCount || command == IsAbilityAvailable) {
            const bool count = command == GetAbilityCount;
            if (count) arity(1,3);
            else arity(2,2);
            int first = argc > 1 ? integer() : -1;
            int second = argc > 2 ? integer() : -1;
            if (!creature(id)) {
                vm.StackPushInteger(0);
                return;
            }
            auto *data = abilitySource(id);
            if (!data) throw UnsupportedScript("Missing actor abilities");
            if (count) vm.StackPushInteger(countAbilities(worksheets(),*data,first,second));
            else vm.StackPushInteger(abilityAvailable(worksheets(),*data,first,[&](int stat,int mode) {
                return property(id,stat,mode);
            }));
            return;
        }
        if (command == ClearAbilityList) {
            arity(1,2);
            int kind = argc > 1 ? integer() : 0;
            if (creature(id)) {
                if (context.creation && id == context.creation->actor.id)
                    creation(id).clearAbilities(worksheets(),kind);
                else clearAbilityList(worksheets(),editAbilities(id),kind,&editQuickslots(id));
            }
            return;
        }
        if (command == LoadItemsFromTemplate) {
            arity(3,3);
            auto name = key(text());
            if (name.size() > 4 && name.compare(name.size()-4,4,".utc") == 0) name.resize(name.size()-4);
            bool clear = integer() != 0;
            if (!creature(id)) return;
            if (!context.creationTemplate) throw UnsupportedScript("Missing creation templates");
            creation(id).equipment(context.creationTemplate(name),clear);
            return;
        }
        if (command == SetSoundSet || command == SetName) {
            arity(2,2);
            auto value = text();
            if (command == SetName && ccObject(id)) creation(id).holder().nameOverride = std::move(value);
            if (command == SetSoundSet && creature(id)) creation(id).soundSet = std::move(value);
            return;
        }
        if (command == GetQuickslot) {
            arity(2,2);
            const auto index = integer();
            const auto *slots = creature(id) ? quickslots(id) : nullptr;
            vm.StackPushInteger(slots && slots->count(index) ? slots->at(index).ability : 0);
            return;
        }
        if (command == SetQuickslot) {
            arity(3,4);
            int slot = integer(), ability = integer();
            auto tag = argc == 4 ? text() : std::string{};
            if (creature(id)) {
                if (context.creation && id == context.creation->actor.id)
                    creation(id).setQuickslot(worksheets(),slot,ability,std::move(tag));
                else assignQuickslot(editQuickslots(id),worksheets(),inventory(id),id,slot,ability,std::move(tag));
            }
            return;
        }
        arity(2,command == SetAppearance || command == AddAbility || command == RemoveAbility ? 3 : 2);
        int value = integer(), extra = argc > 2 ? integer() : 0;
        if (!creature(id)) return;
        if ((command == AddAbility || command == RemoveAbility) &&
            !(context.creation && id == context.creation->actor.id)) {
            changeAbility(worksheets(),editAbilities(id),value,command == AddAbility);
            return;
        }
        auto &state = creation(id);
        switch (command) {
        case SetCreatureGender: state.actor.gender = value; break;
        case SetCreatureRace: state.actor.race = value; break;
        case SetCreatureRank: state.holder().rank = value; break;
        case SetAppearance:
            if (extra && value > 0) state.originalAppearance = value;
            if (value == -1) state.actor.appearance = state.originalAppearance;
            else if (value > 0) state.actor.appearance = value;
            break;
        case AddAbility: case RemoveAbility:
            state.setAbility(worksheets(),value,command == AddAbility);
            break;
        default: invalid();
        }
    }
    const SavedTactics *tactics(unsigned id) const
    {
        auto change = out.actorUpdates.find(id);
        if (change != out.actorUpdates.end() && change->second.tactics)
            return &*change->second.tactics;
        const auto *holder = context.holder(id);
        if (!holder || !holder->tactics) throw UnsupportedScript("Missing party tactics");
        const auto &table = *holder->tactics;
        if (!table.enabled && table.entries.empty() && !table.preset) return nullptr;
        return &table;
    }
    SavedTactics *editTacticsFor(unsigned id)
    {
        if (!creature(id)) return nullptr;
        if (context.creation && id == context.creation->actor.id)
            return &*creation(id).holder().tactics;
        const auto *current = tactics(id);
        if (!current) return nullptr;
        auto &change = out.actorUpdates[id].tactics;
        if (!change) change.emplace(*current);
        return &*change;
    }
    void editTactics(int command,int argc)
    {
        if (argc != (command == GetTacticPreset ? 1 : command == SetTacticEntry ? 7 : 2)
            && !(command == SetNumTactics && argc == 3)) invalid();
        const auto id = object();
        if (command == GetTacticPreset) {
            if (!creature(id)) vm.StackPushInteger(0);
            else if (context.creation && id == context.creation->actor.id)
                vm.StackPushInteger(context.creation->tacticPreset);
            else if (const auto *table = tactics(id)) {
                if (!table->preset) throw UnsupportedScript("Missing tactics preset");
                vm.StackPushInteger(*table->preset);
            } else vm.StackPushInteger(0);
            return;
        }
        const int value = integer();
        if (command == SetTacticEntry) {
            TacticEntry row;
            row.enabled = integer() != 0;
            row.target = integer();
            row.condition = integer();
            row.command = integer();
            row.parameter = integer();
            if (auto *table = editTacticsFor(id)) {
                const auto *actor = abilitySource(id);
                if (!actor || !context.inventory) throw UnsupportedScript("Missing tactic inputs");
                table->setEntry(worksheets(),*actor,*context.inventory,unsigned(value)-1,row);
            }
            return;
        }
        if (command == SetNumTactics) {
            if (argc == 3) integer(); // UI notification flag
            if (auto *table = editTacticsFor(id)) table->resize(unsigned(value));
            return;
        }
        auto *table = editTacticsFor(id);
        if (!table) return;
        auto *creating = context.creation && id == context.creation->actor.id ? &creation(id) : nullptr;
        if (command == AddTacticPreset) {
            auto &ids = table->presetIds;
            if (std::find(ids.begin(),ids.end(),value) == ids.end()) {
                if (ids.size() >= 1024) throw UnsupportedScript("Tactics preset limit");
                ids.push_back(value);
            }
            if (creating) creating->presetIds = ids;
        } else if (table->resetPreset(value)) {
            // PartyTactics::SetPresetId delivers before publishing the new
            // preset index. Script writes during that event update the rows.
            AreaEvent event{ScriptConst::EVENT_TYPE_LOAD_TACTICS_PRESET,id,{value},id,{id}};
            auto update = out.actorUpdates.find(id);
            std::string_view replacement;
            if (update != out.actorUpdates.end() && update->second.eventScript)
                replacement = *update->second.eventScript;
            const auto handler = eventHandlerFor(context,id,event,replacement);
            if (!handler.empty()) {
                const auto *previous = current;
                current = &event;
                invoke(handler,id);
                current = previous;
            }
            table->preset = value;
            if (creating) creating->tacticPreset = value;
        }
    }
    void tacticsQuery(int command)
    {
        const auto id = object();
        const SavedTactics *table = nullptr;
        if (creature(id)) table = tactics(id);
        if (command == IsPartyAIEnabled || command == GetNumTactics) {
            const bool enabled = table && table->enabled;
            vm.StackPushInteger(command == IsPartyAIEnabled ? int(enabled)
                                : enabled ? int(table->entries.size()) : 0);
            return;
        }
        // The script table is one-based. Individual rows remain readable
        // when the table is disabled, unlike the GetNumTactics count.
        const auto index = unsigned(integer()) - 1;
        const auto *entry = table && index < table->entries.size() ? &table->entries[index] : nullptr;
        switch (command) {
        case IsTacticEnabled:
            vm.StackPushInteger(entry && entry->enabled && entry->target && entry->condition && entry->command);
            break;
        case GetTacticTargetType: vm.StackPushInteger(entry ? entry->target : 0); break;
        case GetTacticCondition: vm.StackPushInteger(entry ? entry->condition : 0); break;
        case GetTacticCommand: vm.StackPushInteger(entry ? entry->command : 0); break;
        case GetTacticCommandParam: vm.StackPushInteger(entry ? entry->parameter : 0); break;
        case GetTacticCommandItem: pushText(entry ? entry->itemTag.c_str() : ""); break;
        // The original getters have different invalid object defaults.
        case GetTacticTargetObject: vm.StackPushObject(entry ? int(entry->targetObject) : 0); break;
        case GetTacticConditionObject: vm.StackPushObject(entry ? int(entry->conditionObject) : -1); break;
        default: invalid();
        }
    }
    void cooldown(int command, int argc)
    {
        const bool write = command == SetCooldown;
        const int minimum = write ? 3 : 2;
        if (argc != minimum && argc != minimum+1) invalid();
        const auto id = object();
        const int ability = integer();
        const float duration = write ? real() : 0.f;
        const auto tag = argc == minimum ? std::string{} : text();
        const bool valid = creature(id);
        if (!write) {
            const auto *state = valid ? combatState(id) : nullptr;
            vm.StackPushFloat(state ? state->remainingCooldown(ability,tag) : 0.f);
            return;
        }
        if (!valid) return;
        // SetCooldown only starts an entry still known to the creature.
        // An item ability has a separate timer for each distinct item tag.
        if (tag.empty()) {
            if (!hasAbility(id,ability)) return;
        } else {
            const auto &items = belongings(id);
            const auto held = items.list(id,1,0,{},false,&edits(items));
            const Cooldown key{ability,tag,0,0};
            if (std::none_of(held.begin(),held.end(),[&](unsigned itemId) {
                const auto &item = *items.find(itemId,&edits(items));
                return key.matches(item.ability,item.tag);
            })) return;
        }
        editCombat(id).setCooldown(ability,tag,duration);
    }
    ScriptVector readVector()
    {
        float v[3];
        if (!vm.StackPopVector(v) || !std::isfinite(v[0]) || !std::isfinite(v[1]) ||
            !std::isfinite(v[2])) invalid();
        return {v[0],v[1],v[2]};
    }
    void setPosition()
    {
        const auto target = object();
        auto desired = readVector();
        const bool safe = integer() != 0;
        if (!ccObject(target)) return;
        if (safe && creature(target)) {
            if (!context.safePosition) throw UnsupportedScript("Missing safe position lookup");
            bool formation = false;
            if (target != controlledActor() && partyContains(target)) {
                if (const auto origin = context.currentLocation(controlledActor(),out)) {
                    const float x = desired.x-origin->position.x;
                    const float y = desired.y-origin->position.y;
                    formation = x*x + y*y < .01f;
                }
            }
            auto found = context.safePosition(target,desired,formation);
            if (!found) return;
            desired = *found;
            if (!std::isfinite(desired.x) || !std::isfinite(desired.y) || !std::isfinite(desired.z)) invalid();
        }
        if (out.positions.size() >= 512) throw UnsupportedScript("Position update limit");
        out.positions.emplace_back(target,desired);
    }
    void setFacing(int command, int argc)
    {
        if (argc != 2 && (argc != 3 || (command != SetFacing && command != SetFacingObject))) invalid();
        const auto source = object();
        ScriptVector direction;
        if (command == SetOrientation) {
            // SETORIENTATION accepts a direction in world coordinates.
            direction = readVector().normalized();
        } else if (command == SetFacing) {
            const float degrees = real();
            direction = ScriptVector::fromAngle(degrees,argc < 3 || integer() == 1);
        } else {
            auto position = [&](unsigned id) {
                if (!context.location) throw UnsupportedScript("Missing facing location lookup");
                const auto location = context.currentLocation(id,out);
                if (!location) throw UnsupportedScript("Missing facing location");
                return location->position;
            };
            ScriptVector point;
            bool reverse = false;
            if (command == SetFacingObject) {
                const auto target = object();
                reverse = argc == 3 && integer() == 0;
                if (!ccObject(source) || !ccObject(target)) return;
                point = position(target);
            } else {
                point = readVector();
                if (!ccObject(source)) return;
            }
            const auto from = position(source);
            direction = ScriptVector{point.x-from.x,point.y-from.y,point.z-from.z}.normalized();
            if (reverse) direction = {-direction.x,-direction.y,-direction.z};
        }
        if (!ccObject(source)) return;
        if (out.facings.size() >= 512) throw std::runtime_error("Facing update limit");
        out.facings.emplace_back(source,direction);
    }
    GroupMember membership(unsigned id) const
    {
        for (auto it = out.memberships.rbegin(); it != out.memberships.rend(); ++it)
            if (it->object == id) return it->next;
        if (context.progression) {
            const auto &committed = context.progression->memberships;
            if (auto found = committed.find(id); found != committed.end()) return found->second;
        }
        if (!context.groupMember) throw UnsupportedScript("Missing object group membership");
        return context.groupMember(id);
    }
    void changeMembership(int command, unsigned id, int value)
    {
        if (!ccObject(id)) return;
        const auto before = membership(id);
        auto after = before;
        if (command == SetGroupId) {
            if (before.group == unsigned(value)) return;
            after.group = unsigned(value);
        } else {
            after.overrideSet = command == SetReactionOverride;
            after.overrideValue = after.overrideSet && value;
        }
        out.memberships.push_back({id, before, after});
    }
    bool hostile(unsigned first, unsigned second) const
    {
        if (!creature(first) || !creature(second)) return false;
        return groups().hostile(membership(first), membership(second));
    }
    bool perceived(unsigned observer, unsigned target) const
    {
        if (!context.perception) throw UnsupportedScript("Missing observer perception state");
        for (auto it = out.perception.rbegin(); it != out.perception.rend(); ++it) {
            if (it->observer != observer) continue;
            if (it->clears()) return false;
            if (it->remembered && it->target == target) return true;
        }
        return context.perception->contains(observer,target);
    }
    bool perceivingHostile(unsigned observer) const
    {
        if (!context.perception) throw UnsupportedScript("Missing observer perception state");
        for (auto it = out.perception.rbegin(); it != out.perception.rend(); ++it) {
            if (it->observer != observer) continue;
            if (it->clears()) return false;
            if (it->remembered && hostile(observer,it->target)) return true;
        }
        auto found = context.perception->perceived.find(observer);
        if (found != context.perception->perceived.end())
            for (auto id : found->second) if (hostile(observer,id)) return true;
        return false;
    }
    bool perceive(unsigned observer, unsigned target)
    {
        if (observer == target || !creature(observer) || !creature(target) || perceived(observer,target)) return false;
        if (!context.location) throw UnsupportedScript("Missing object location lookup");
        const auto a = context.currentLocation(observer,out), b = context.currentLocation(target,out);
        if (!a || !b || a->area != b->area || !activeObject(target)) return false;
        // CCCreature::CanPerceive checks planar distance inside visible
        // rooms. It does not perform a geometry ray test here.
        const float x = a->position.x - b->position.x, y = a->position.y - b->position.y;
        if (!(std::sqrt(x*x+y*y) < 60.f)) return false;
        if (!context.roomsVisible) throw UnsupportedScript("Missing room visibility");
        if (!context.roomsVisible(observer,target)) return false;
        for (auto id : {observer,target})
            if (property(id,ScriptConst::PROPERTY_DEPLETABLE_HEALTH,
                         ScriptConst::PROPERTY_VALUE_CURRENT) < 1.f) return false;
        const auto *other = context.actorData(target);
        if (!other || !other->stealth) throw UnsupportedScript("Missing creature stealth state");
        const bool concealed = *other->stealth && hostile(target,observer);
        if (out.perception.size() >= 512) throw std::runtime_error("Perception activation limit");
        out.perception.push_back({observer,target,!concealed,partyContains(observer)});
        const auto *origin = context.holder(observer);
        if (!origin) throw UnsupportedScript("Missing perception owner metadata");
        const auto &disabled = origin->disabledEvents;
        if (std::find(disabled.begin(),disabled.end(),ScriptConst::EVENT_TYPE_PERCEPTION_APPEAR)
            != disabled.end()) return true;
        if (!partyContains(target)) {
            const auto *destination = context.holder(target);
            if (!origin->combatantType || !destination || !destination->combatantType)
                throw UnsupportedScript("Missing creature combatant type");
            if (*origin->combatantType == ScriptConst::CREATURE_TYPE_NON_COMBATANT ||
                *destination->combatantType == ScriptConst::CREATURE_TYPE_NON_COMBATANT) return true;
        }
        if (out.queued.size() >= 256) throw std::runtime_error("Script signal limit");
        AreaEvent event{ScriptConst::EVENT_TYPE_PERCEPTION_APPEAR,~0u,
                        {int(hostile(observer,target)),*other->stealth,0,0},target,{target}};
        out.queued.push_back({observer,observer,std::move(event),0});
        return true;
    }
    LevelState levelState(unsigned id) const
    {
        for (auto it = out.levelChanges.rbegin(); it != out.levelChanges.rend(); ++it)
            if (it->actor == id) return it->state;
        if (context.progression) {
            const auto &committed = context.progression->levels;
            if (auto found = committed.find(id); found != committed.end()) return found->second;
        }
        LevelState state;
        if (auto *saved = context.actorData(id)) {
            state.canLevelUp = saved->canLevelUp;
            state.autoLevel = saved->autoLevel;
        }
        return state;
    }
    void setFollowerState(unsigned id, int state)
    {
        using namespace ScriptConst;
        const bool add = state == FOLLOWER_STATE_ACTIVE || state == FOLLOWER_STATE_LOCKEDACTIVE;
        const bool remove = state == FOLLOWER_STATE_INVALID;
        if (!add && !remove && state != FOLLOWER_STATE_AVAILABLE &&
            state != FOLLOWER_STATE_UNAVAILABLE && state != FOLLOWER_STATE_SUSPENDED) return;
        if (!creature(id)) return;
        const bool active = partyContains(id);
        if (!add && active && activeParty().size() <= 1) return;
        if (remove && !poolMember(id)) return;
        auto &party = editParty();
        auto same = [id](const Object &item) { return item.id == id; };
        auto member = std::find_if(party.pool.begin(),party.pool.end(),same);
        if (member == party.pool.end()) {
            const auto *actor = context.actorData(id);
            if (!actor || !context.charType) throw UnsupportedScript("Missing recruit data");
            if (party.pool.size() >= 255) throw UnsupportedScript("Follower pool limit");
            PoolMember added;
            added.id = id;
            added.tag = actor->tag;
            added.charType = context.charType(id);
            if (added.charType > 255) throw UnsupportedScript("Missing recruit type");
            added.membership = membership(id);
            auto level = levelState(id);
            if (level.autoLevel != 2) {
                if (!context.autoLevelDefault) throw UnsupportedScript("Missing automatic leveling preference");
                level.autoLevel = *context.autoLevelDefault;
                out.levelChanges.push_back({id,level});
            }
            party.recruits.emplace(id,*actor);
            const auto *holder = context.holder(id);
            if (!holder || !holder->tactics ||
                (!holder->tactics->enabled && holder->tactics->entries.empty()))
                out.actorUpdates[id].tactics = SavedTactics::initial();
            party.pool.push_back(std::move(added));
            member = std::prev(party.pool.end());
        }
        if (!add && active) {
            party.active.erase(std::find_if(party.active.begin(),party.active.end(),same));
            member->active = false;
            party.selected.erase(std::remove(party.selected.begin(),party.selected.end(),id),party.selected.end());
            if (party.controlled == id) {
                party.controlled = party.active.front().id;
                party.selected = {party.controlled};
            }
            if (party.leader == id) party.leader = party.active.front().id;
        }
        if (remove) {
            if (party.pool.size() > 1 && member->charType != 1) {
                party.pool.erase(member);
                out.actorUpdates[id].tactics.emplace();
            }
            return;
        }
        member->followerState = state;
        if (!add || active || member->nonPartyFollower) return;
        // CCParty::Add joins group zero and keeps nonzero character types
        // sorted ahead of later types. Type zero always appends.
        changeMembership(SetGroupId,id,0);
        member->membership = membership(id);
        auto slot = party.active.end();
        if (member->charType == 1 || id == party.leader) slot = party.active.begin();
        else if (member->charType != 0) {
            slot = std::find_if(party.active.begin(),party.active.end(),[&](const Object &object) {
                const auto *entry = poolMember(object.id);
                if (!entry || entry->charType > 255) throw UnsupportedScript("Missing companion type");
                return member->charType < entry->charType;
            });
        }
        party.active.insert(slot,{id,member->tag});
        member->active = true;
        if (party.active.size() == 1) {
            party.controlled = party.leader = id;
            party.selected = {id};
        }
    }
    void followerFlag(int command, unsigned id, int value)
    {
        if (!poolMember(id)) return;
        auto &list = editParty().pool;
        auto row = std::find_if(list.begin(),list.end(),[id](const Object &entry) { return entry.id == id; });
        if (command == SetFollowerSubstate) row->substate = value;
        else if (command == SetFollowLeader) row->followLeader = value != 0;
        else row->locked = value != 0;
    }
    void updateCanLevel(unsigned id)
    {
        if (!creature(id)) return;
        // CCCreature::UpdateCanLevelUp recomputes the flag irrespective
        // of the optional second script argument, preserving float order.
        auto points = [&](int stat) { return property(id, stat, ScriptConst::PROPERTY_VALUE_TOTAL); };
        const float first = points(0x22);
        const float partial = points(0x23) + first;
        const bool flag = (points(0x24) + partial) > 0.f;
        auto state = levelState(id);
        if (state.canLevelUp.value_or(false) == flag) return;
        state.canLevelUp = flag;
        state.notification = flag && partyContains(id);
        out.levelChanges.push_back({id,state});
    }
    TrainingState trainingState() const
    {
        if (out.training) return *out.training;
        return context.progression ? context.progression->training : TrainingState{};
    }
    void deliverTraining(int type,int mode)
    {
        if (!mode || controlledActor()==~0u) return;
        // CCObject::DeliverEventScript sets an unset target to its owner.
        AreaEvent event{type,~0u,{mode},controlledActor()};
        const auto *previous=current;
        current=&event;
        invoke("genev_tutorial",controlledActor());
        current=previous;
    }
    void trainingMode(int requested)
    {
        auto state = trainingState();
        const auto update = state.setMode(requested,context.gameMode);
        if (!update) return;
        out.trainingUpdates.push_back(*update);
        out.training = state;
        deliverTraining(ScriptConst::EVENT_TYPE_TRAINING_BEGIN,state.mode);
    }
    void equipmentEvent(unsigned target,WornItem worn,bool equip)
    {
        AreaEvent event{int(equip ? ScriptConst::EVENT_TYPE_EQUIP : ScriptConst::EVENT_TYPE_UNEQUIP),
                        target,{int(worn.slot)},target,{worn.id}};
        if (equip) event.integers.push_back(0);
        const auto handler=eventHandlerFor(context,target,event);
        if (handler.empty()) return;
        const auto *previous=current;
        current=&event;
        invoke(handler,target);
        current=previous;
    }
    bool unequip(unsigned target,unsigned id)
    {
        if (!creature(target) || !item(id)) return false;
        const auto &source=belongings(target);
        auto &pending=edits(source);
        unsigned slot=ScriptConst::INVENTORY_SLOT_INVALID;
        const bool moved=source.unequip(target,id,context,out,pending,[&](WornItem worn) {
            slot=worn.slot;
            if (worn.set!=source.holders.at(target).activeSet) return;
            if (!context.effects || !context.scriptEffects)
                throw UnsupportedScript("Missing unequip effect dispatcher");
            // RemoveCreatedEffects uses the equipment duration and
            // creator together. Other gear and unrelated spells remain.
            EffectQuery query;
            query.durationType=ScriptEffect::equipmentDuration;
            query.creator=id;
            removeEffects(target,query,true);
            removeEffects(id,query,true);
            const auto *value=source.find(id,&pending);
            if (!value) throw UnsupportedScript("Missing unequip stat source");
            value->applyStats(context,out,target,-1.f);
            equipmentEvent(target,worn,false);
        });
        // InventoryFlagsGuard(0x42) suppresses the normal item-grant
        // notifications, but a tutorial may be waiting for this slot.
        if (moved && partyContains(target)) {
            auto state=trainingState();
            constexpr auto event=ScriptConst::EVENT_TYPE_TRAINING_ITEM_UNEQUIPPED;
            if (state.accepts(event,int(slot))) deliverTraining(event,state.mode);
        }
        return moved;
    }
    bool activeObject(unsigned id) const
    {
        if (id == ~0u) return false;
        for (auto it = out.activeChanges.rbegin(); it != out.activeChanges.rend(); ++it)
            if (it->first == id) return it->second;
        if (auto member = poolMember(id)) return member->active;
        return owner(id).active;
    }
    std::string defaultDialog(unsigned id) const
    {
        if (id == ~0u) return {};
        if (!context.defaultDialog) throw UnsupportedScript("Missing object dialogue lookup");
        return context.defaultDialog(id);
    }
    void setHealth(unsigned id,int value,bool maximum)
    {
        if (!ccObject(id)) return;
        const auto hp=std::int16_t(value);
        if (creature(id)) {
            // CCCreature::SetMaxHealth writes SetCurrent directly on the
            // property, bypassing NotifyPropertyChanged. It does not set base.
            using namespace ScriptConst;
            if (!maximum) {
                changeProperty(id,PROPERTY_DEPLETABLE_HEALTH,PROPERTY_VALUE_CURRENT,hp,false);
            } else {
                if (!context.statistics) throw UnsupportedScript("Missing creature property definitions");
                context.statistics->write(context,out.propertyChanges,id,PROPERTY_DEPLETABLE_HEALTH,
                                          PROPERTY_VALUE_CURRENT,hp,false,immortal(id));
            }
            return;
        }
        if (owner(id).type!=ScriptConst::OBJECT_TYPE_PLACEABLE) return;
        if (out.placeableHealth.size()>=512 && !out.placeableHealth.count(id))
            throw UnsupportedScript("Placeable health change limit");
        auto &change=out.placeableHealth[id];
        if (maximum) {
            change.maximum=hp;
            return;
        }
        change.current=hp;
        if (hp>0) return;
        // CCPlaceable::SetCurrentHealth keeps nonempty containers lootable.
        // Neither later healing nor raising maximum HP restores interaction.
        const auto *items=context.inventoryOf(id);
        if (!items || items->list(id,0,0,{},false,&edits(*items)).empty()) {
            if (id==context.owner.id) out.interactive=false;
            else out.interactionChanges.emplace_back(id,false);
        }
        if (context.worksheets && context.appearance) {
            const auto appearance=context.appearance(id);
            change.clearCollision |= context.worksheets->number(0x5d,int(appearance),0x1deaa1ea).value_or(0)!=0;
        }
    }
    int health(unsigned id,bool maximum=false) const
    {
        if (creature(id)) {
            // CCCreature::GetHealth and GetMaxHealth truncate before the
            // script tests for death. A positive fraction can be dead.
            const auto hp = property(id,ScriptConst::PROPERTY_DEPLETABLE_HEALTH,
                maximum ? ScriptConst::PROPERTY_VALUE_TOTAL : ScriptConst::PROPERTY_VALUE_CURRENT);
            if (!std::isfinite(hp) || hp < std::numeric_limits<int>::min() ||
                double(hp) > std::numeric_limits<int>::max()) invalid();
            return int(hp);
        }
        if (id == ~0u || !ccObject(id) || owner(id).type != ScriptConst::OBJECT_TYPE_PLACEABLE)
            return -1;
        if (const auto it=out.placeableHealth.find(id); it!=out.placeableHealth.end()) {
            const auto value=maximum ? it->second.maximum : it->second.current;
            if (value) return *value;
        }
        // The live lookup can include a save overlay for the current
        // placeable too. A zero is an explicit destroyed state.
        auto row = context.lookupPlaceable ? context.lookupPlaceable(id) : std::nullopt;
        if (!row && id == context.owner.id) row = context.placeable;
        const auto result = row ? (maximum ? row->maxHealth : row->health) : std::nullopt;
        if (!result) throw UnsupportedScript("Missing placeable health");
        return *result;
    }
    bool beginConversation(int argc)
    {
        if (argc == 0) return false;
        if (argc != 3) invalid();
        auto target = object();
        const auto speaker = object();
        auto name = text(true);
        if (speaker == ~0u) return false;
        if (speaker == target) target = controlledActor();
        if (!activeObject(speaker)) return false;
        if (health(speaker) <= 0) return false;
        if (const auto pos = name.find('.'); pos != std::string::npos) name.resize(pos);
        if (name.empty()) name = defaultDialog(speaker);
        if (name.empty()) return false;
        if (!context.dialog) throw UnsupportedScript("Missing dialogue bank");
        auto graph = context.dialog(name);
        if (!graph) return false;
        if (out.beginDialog) throw UnsupportedScript("Overlapping dialogue requests");
        out.beginDialog = DialogRequest{speaker, target, std::move(graph)};
        return true;
    }
    const Worksheets &worksheets()
    {
        if (!context.worksheets) throw UnsupportedScript("Missing campaign worksheets");
        ++out.worksheetReads;
        return *context.worksheets;
    }
    int maxLevel()
    {
        // CCParty derives its cap from XP limits and progression rows.
        const auto &data = worksheets();
        const auto bits = data.number(0x62, 0x13, 0x61d4debf);
        if (!bits || !data.contains(0xa4)) throw UnsupportedScript("Missing level cap tables");
        float cap;
        std::memcpy(&cap, &*bits, sizeof(cap));
        if (!std::isfinite(cap) || double(cap) < std::numeric_limits<int>::min() ||
            double(cap) > std::numeric_limits<int>::max()) invalid();
        const auto &rows = data.rowIds(0xa4);
        int level = 0;
        for (auto row : rows) {
            const auto threshold = data.number(0xa4, row, 0xa0f02e99);
            if (!threshold || int(*threshold) > int(cap)) break;
            ++level;
        }
        return std::max(0, level - 1);
    }
    void table(int command, int argc)
    {
        if (!context.rowIds && !context.worksheets) throw UnsupportedScript("Missing campaign table resolver");
        const int table = integer();
        const int row = command == TableRowId ? integer() : -1;
        const int minimum = command == TableRowId ? 2 : 1;
        const auto name = argc > minimum ? text() : std::string{};
        const auto &ids = context.worksheets ?
            worksheets().rowIds(table == -1 ? context.worksheets->named(name) : table) :
            context.rowIds(table, name);
        if (command == TableRows) vm.StackPushInteger(int(ids.size()));
        else vm.StackPushInteger(std::size_t(row) < ids.size() ? ids[row] : -1);
    }
    void cell(int command, int argc)
    {
        const auto &data = worksheets();
        int table = integer();
        const auto hash = command == HashedTableInt ? unsigned(integer()) : worksheetHash(text());
        const int row = integer();
        if (argc == 4) {
            const auto name = text();
            if (table == -1) table = data.named(name);
        }
        if (command == TableString || command == TableResource) {
            const ECString value(data.text(table, row, hash).c_str());
            if (command == TableString) pushText(value);
            else vm.StackPushResource(&value);
        } else {
            const auto bits = data.number(table, row, hash).value_or(0);
            if (command == TableFloat) {
                float value;
                static_assert(sizeof(value) == sizeof(bits));
                std::memcpy(&value, &bits, sizeof(bits));
                vm.StackPushFloat(value);
            } else vm.StackPushInteger(int(bits));
        }
    }
    void popup(int argc)
    {
        PopupRequest request;
        request.message = integer();
        request.row = integer();
        request.object = object();
        if (argc >= 4) request.showInputBox = integer() != 0;
        if (argc >= 5) request.inputText = integer();
        if (!request.row) return;
        const auto &data = worksheets();
        if (!data.contains(0xcf)) return;
        // SHOWPOPUP reuses its output word across calls and installs
        // button callbacks only when all four cells exist.
        constexpr unsigned buttons[]{0x335f4422, 0x187217e1, 0x016926a0, 0x4e28b067};
        request.hasCallbacks = true;
        int value = 0;
        for (size_t i = 0; i < request.buttons.size(); ++i) {
            auto label = data.number(0xcf, request.row, buttons[i]);
            if (label) value = int(*label);
            else request.hasCallbacks = false;
            request.buttons[i] = value;
        }
        out.popups.push_back(request);
    }
    void random()
    {
        const int range = integer();
        unsigned value = 0;
        if (range != 0) {
            if (out.randomConsumed == context.random.size()) throw std::runtime_error("Missing random word");
            value = context.random[out.randomConsumed++] % unsigned(range);
            if (range < 0) value = -value;
        }
        vm.StackPushInteger(int(value));
    }
public:
    Commands(const Scripts &programs, const AreaContext &input, const AreaEvent &trigger)
        : ScriptCommands(&trigger), scripts(programs),
          creationInput(input.creation ? std::make_unique<AreaContext>(input) : nullptr),
          context(creationInput ? *creationInput : input), current(&trigger)
    {
        if (trigger.attachedEffect && (trigger.type == ScriptConst::EVENT_TYPE_APPLY_EFFECT ||
            trigger.type == ScriptConst::EVENT_TYPE_REMOVE_EFFECT)) {
            incoming = *trigger.attachedEffect;
            effectFrame = {input.owner.id,&*incoming};
        }
    }

    void *CopyGameDefinedStructure(int type, void *p) override
    {
        // ReserveSpace initializes an engine-structure local to null.
        // Events, effects and locations are immutable until the dispatch ends.
        if (!p && unsigned(type) <= 5) return nullptr;
        if (type != 0 && type != effectKind && type != detail::LocationValues::kind &&
            type != detail::CommandValues::kind) invalid();
        return p;
    }
    int CompareGameDefinedStructure(int type, void *left, void *right) override
    {
        if (!left || !right) return false;
        if (type == detail::LocationValues::kind)
            return *static_cast<const ScriptLocation *>(left) == *static_cast<const ScriptLocation *>(right);
        if (type == detail::CommandValues::kind)
            return *static_cast<const ActorCommand *>(left) == *static_cast<const ActorCommand *>(right);
        if (type == effectKind)
            return static_cast<const ScriptEffect *>(left)->id == static_cast<const ScriptEffect *>(right)->id;
        if (type != 0) invalid();
        const auto &a = *static_cast<const AreaEvent *>(left);
        const auto &b = *static_cast<const AreaEvent *>(right);
        return a.type == b.type && a.creator == b.creator && a.target == b.target &&
               a.integers == b.integers && a.objects == b.objects && a.strings == b.strings &&
               a.floats == b.floats;
    }

    AreaEffects finish()
    {
        out.commands = count;
        for (auto &[id,actor] : pendingAbilities)
            out.actorUpdates[id].abilities = std::move(actor.abilities);
        if (!applied.empty()) {
            out.applications.reserve(applied.size());
            for (auto &op : applied) out.applications.push_back(std::move(op));
        }
        return std::move(out);
    }

    AreaEffects releaseEffectPair(unsigned partner,unsigned creator,int ability)
    {
        if (!context.effects || !context.scriptEffects || !creature(context.owner.id))
            throw UnsupportedScript("Invalid paired effect input");
        EffectQuery source;
        source.creator = creator;
        source.ability = ability;
        if (creature(partner)) removeEffects(partner,source,false,true);
        removeEffects(context.owner.id,source,false,true);
        return finish();
    }
    AreaEffects conjuration(int ability,int visual,int durationMs)
    {
        const auto owner = context.owner.id;
        if (!context.effects || !context.scriptEffects || !creature(owner) ||
            ability <= 0 || visual <= 0 || durationMs < 0)
            throw UnsupportedScript("Invalid conjuration input");
        auto effect = makeEffect(4,owner);
        effect.durationType = ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY;
        effect.durationMs = durationMs;
        effect.ability = ability;
        effect.integers.push_back(visual);
        applyVisual(owner,std::move(effect),true);
        return finish();
    }
    AreaEffects interruptConjuration(int ability)
    {
        if (!context.effects || !context.scriptEffects || !creature(context.owner.id) || ability <= 0)
            throw UnsupportedScript("Invalid conjuration interruption");
        // UseAbilityEnd matches ability and actual VFX row together.
        // It does not remove unrelated effects created by the same spell.
        const auto visual = int(worksheets().number(1,ability,0x2b6bdc9f).value_or(0));
        EffectQuery query;
        query.ability = ability;
        if (visual) removeEffects(context.owner.id,query,false,false,visual);
        return finish();
    }
    AreaEffects deathblow(unsigned target,int row,bool placement)
    {
        if (!context.effects || !context.scriptEffects || !creature(context.owner.id) ||
            !creature(target) || row < 0)
            throw UnsupportedScript("Invalid deathblow input");
        // CSCommandHandler::DeathblowStart uses the selected paired row.
        // A miss in the selector requests row 1 of the unpaired table.
        auto effect = makeEffect(7,context.owner.id);
        effect.durationType = ScriptConst::EFFECT_DURATION_TYPE_DEATH;
        effect.integers = {row ? row : 1, row ? 1 : 0};
        if (placement) {
            auto engine = std::make_shared<EffectEngineData>();
            engine->integers = {0,0,0,1};
            effect.engine = std::move(engine);
        }
        applyDeath(target,std::move(effect));
        return finish();
    }

    AreaEffects expire(const std::vector<EffectRemoval> &due)
    {
        if (!context.effects || !context.scriptEffects) throw UnsupportedScript("Missing effect state");
        context.effects->validateRemovals(due);
        for (const auto &op : due) {
            const auto &effect=context.effects->byOwner.at(op.owner).at(op.index);
            if (effect.type<12 || effect.durationType!=ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY ||
                effect.elapsedMs<effect.durationMs || !creature(op.owner))
                throw UnsupportedScript("Invalid campaign effect expiry");
            endEffect(op,effect,true);
        }
        return finish();
    }

    AreaEffects run()
    {
        const bool module = context.owner.type == ScriptConst::OBJECT_TYPE_MODULE;
        if (context.owner.id == ~0u || (context.owner.id == context.module.id) != module ||
            (actor(context.owner.id) && context.owner.type != ScriptConst::OBJECT_TYPE_CREATURE) ||
            actor(context.module.id)) invalid();
        invoke(context.handler, context.owner.id);
        return finish();
    }

    AreaEffects regenerate(const std::vector<unsigned> &actors)
    {
        using namespace ScriptConst;
        if (!context.statistics) throw UnsupportedScript("Missing creature property definitions");
        // LoadDefinitions links each depletable to a rate property, not
        // an amount. Read each rate dynamically after equipment and buffs.
        for (unsigned actor : actors) {
            const auto *holder = context.holder(actor);
            if (!holder || !holder->plotObject) continue;
            const auto *attack = context.combat ? context.combat->find(actor) : nullptr;
            const bool fighting = attack && attack->combatState == 1;
            const auto *saved = context.actorData(actor);
            const float health = property(actor,PROPERTY_DEPLETABLE_HEALTH,PROPERTY_VALUE_CURRENT);
            if (health <= 0) continue;
            const auto protectedActor = immortal(actor);
            auto replenish = [&](int stat,float before) {
                const int rate = context.statistics->regenerationRate(stat,fighting,saved);
                if (rate <= 0) return before;
                const float amount = property(actor,rate,PROPERTY_VALUE_TOTAL);
                const auto count = out.propertyChanges.size();
                context.statistics->write(context,out.propertyChanges,actor,stat,
                                          PROPERTY_VALUE_CURRENT,amount,true,protectedActor);
                if (out.propertyChanges.size() == count) return before;
                const float next = out.propertyChanges.back().next.current;
                if (next == before) out.propertyChanges.pop_back();
                return next;
            };
            const float stamina = property(actor,PROPERTY_DEPLETABLE_MANA_STAMINA,PROPERTY_VALUE_CURRENT);
            const float hp = *holder->plotObject ? health : replenish(PROPERTY_DEPLETABLE_HEALTH,health);
            const float mp = replenish(PROPERTY_DEPLETABLE_MANA_STAMINA,stamina);
            // UpdateRegeneration notifies after both writes. A lethal drain
            // can dispatch an immediate effect that also reads stamina.
            if (context.scriptEffects) {
                if (hp != health) healthChanged(actor,health,hp,protectedActor);
                staminaChanged(actor,stamina,mp);
            }
        }
        return finish();
    }

    AreaEffects standalone(std::string name)
    {
        invoke(std::move(name),~0u,false);
        return finish();
    }

    AreaEffects converse(Conversation &state, const DialogTurn &input)
    {
        if (context.owner.id == ~0u) invalid();
        turn = &input;
        auto next = state;
        switch (input.kind) {
        case DialogTurn::Kind::begin: next.begin(*this, input.startString); break;
        case DialogTurn::Kind::choose: next.choose(*this, input.reply); break;
        case DialogTurn::Kind::finish: next.finish(*this); break;
        }
        state = std::move(next);
        return finish();
    }

    int ExecuteCommand(int id, int argc) override
    {
        ++count;
        if (context.observe) context.observe(id, argc);
        auto arity = [&](int n) { if (argc != n) invalid(); };
        auto placeable = [&] {
            if (object() != context.owner.id || context.owner.type != ScriptConst::OBJECT_TYPE_PLACEABLE)
                invalid();
        };
        const auto &p = context.placeable;
        switch (id) {
        case GetPackage: {
            arity(1);
            auto actor = object();
            if (!creature(actor)) vm.StackPushInteger(0);
            else if (context.creation && actor == context.creation->actor.id)
                vm.StackPushInteger(context.creation->package);
            else if (context.package) vm.StackPushInteger(context.package(actor));
            else throw UnsupportedScript("Missing actor package");
            break;
        }
        case SetEventScript: {
            arity(2);
            const auto target = object();
            auto handler = text(true);
            auto dot = handler.find('.');
            if (dot != std::string::npos) handler.resize(dot);
            if (target != ~0u && (target == context.module.id || target == context.area.id || ccObject(target)))
                out.actorUpdates[target].eventScript = std::move(handler);
            break;
        }
        case InitHeartbeat: case EndHeartbeat: {
            arity(id == InitHeartbeat ? 2 : 1);
            const auto target = object();
            const auto period = id == InitHeartbeat ? real() : 0.f;
            if (creature(target)) out.actorUpdates[target].heartbeat = period;
            break;
        }
        case AutoSave: arity(0); out.requestAutoSave = context.autoSaveEnabled; break;
        case SetCreatureRank: {
            if (context.creation) {
                characterCommand(id,argc);
                break;
            }
            arity(2);
            const auto target = object();
            const auto rank = integer();
            if (creature(target)) out.actorUpdates[target].rank = rank;
            break;
        }
        case SetRoamLocation: case SetRoamRadius: case GetRoamLocation: {
            const bool read = id == GetRoamLocation;
            arity(read ? 1 : 2);
            const auto target = object();
            const auto *location = id == SetRoamLocation ? locations.read(vm) : nullptr;
            const float radius = id == SetRoamRadius ? real() : 0;
            if (!creature(target)) {
                if (read) locations.push(vm,{});
                break;
            }
            const auto *holder = context.holder(target);
            if (!holder) throw UnsupportedScript("Missing creature roaming metadata");
            if (read) {
                const auto it = out.actorUpdates.find(target);
                const auto &roam = it != out.actorUpdates.end() && it->second.roam
                                   ? *it->second.roam : holder->roam;
                locations.push(vm,{areaOf(target,~0u),roam.center,{}});
            } else {
                auto &edit = out.actorUpdates[target].roam;
                if (!edit) edit = holder->roam;
                if (location) edit->center = location->position;
                else edit->radius = radius;
            }
            break;
        }
        case SetLookAtEnabled: case SetCreatureIsStatue: {
            if (argc != 1 && argc != 2) invalid();
            const auto target = object();
            const bool on = argc > 1 && integer() != 0;
            if (!creature(target)) break;
            if (id == SetLookAtEnabled) {
                out.actorUpdates[target].lookAtEnabled = on;
                break;
            }
            out.actorUpdates[target].statue = on;
            if (on) {
                const auto index = unsigned(out.clearCommands.size());
                out.commandEdits.emplace_back(false,index);
                out.clearIncludingStatic.push_back(index);
                out.clearCommands.emplace_back(target,true);
            }
            break;
        }
        case SetPlot: case SetImmortal: case SetAILevel: {
            arity(2);
            const auto target = object();
            const auto value = integer();
            if (!ccObject(target)) break;
            auto &change = out.actorUpdates[target];
            if (id == SetPlot) change.plot = value != 0;
            else if (id == SetImmortal) change.immortal = value != 0;
            else change.aiLevel = value;
            break;
        }
        case DestroyObject: {
            arity(2);
            auto target = object();
            int delay = integer();
            if (target == ~0u) break;
            if (!context.creation || delay != 0 || !context.creation->inventory.items.count(target))
                throw UnsupportedScript("Missing object destruction host");
            creation(context.creation->actor.id).destroyItem(target);
            break;
        }
        case CreateItemOnObject: {
            if (argc != 5 && argc != 6) invalid();
            auto name = key(text(true));
            if (name.size() > 4 && name.compare(name.size()-4,4,".uti") == 0) name.resize(name.size()-4);
            auto target = object();
            int count = integer();
            auto tag = text();
            integer(); // Silent acquisition flag
            bool droppable = argc < 6 || integer() != 0;
            unsigned result = ~0u;
            if (selfValid && count > 0 && target != ~0u && !name.empty()) {
                if (context.creation) {
                    if (!context.creationItem || count != 1 ||
                        (target != context.creation->actor.id && target != context.creation->inventory.party))
                        throw UnsupportedScript("Missing creation item template");
                    auto value = context.creationItem(name);
                    if (!tag.empty()) value.tag = std::move(tag);
                    value.droppable = droppable;
                    result = creation(context.creation->actor.id).addItem(std::move(value));
                } else result = createItems(target,name,tag,count,droppable);
            }
            vm.StackPushObject(int(result));
            break;
        }
        case GetTacticPreset: case AddTacticPreset: case SetTacticPreset: case SetTacticEntry: case SetNumTactics:
            editTactics(id,argc);
            break;
        case SetCreatureRace: case SetCreatureGender: case SetAppearance:
        case GetAbilityCount: case IsAbilityAvailable: case ClearAbilityList: case AddAbility:
        case RemoveAbility: case SetSoundSet: case SetName: case GetQuickslot: case SetQuickslot:
        case LoadItemsFromTemplate:
            characterCommand(id,argc);
            break;
        case CurrentEffect: {
            arity(0);
            if (effectFrame.effect && effectFrame.owner == selfId) pushEffect(*effectFrame.effect);
            else if (!vm.StackPushEngineStructure(effectKind,nullptr)) invalid();
            break;
        }
        case SetCurrentEffectValid: {
            arity(1);
            const bool valid = integer() != 0;
            if (effectFrame.effect && effectFrame.owner == selfId) {
                effectFrame.effect->invalid = !valid;
                if (incoming && effectFrame.effect == &*incoming) out.currentEffectValid = valid;
            }
            break;
        }
        case IsPackageLoaded: {
            arity(1);
            const auto name = key(text());
            if (!context.packages) throw UnsupportedScript("Missing loaded package list");
            const auto &names = *context.packages;
            vm.StackPushInteger(std::find(names.begin(),names.end(),name) != names.end());
            break;
        }
        case IsPerceivingHostile: case IsPartyPerceivingHostile: {
            arity(1);
            const auto observer = object();
            bool result = false;
            if (creature(observer)) {
                if (id == IsPerceivingHostile) result = perceivingHostile(observer);
                else result = std::any_of(activeParty().begin(),activeParty().end(),
                    [&](const Object &member) { return perceivingHostile(member.id); });
            }
            vm.StackPushInteger(result);
            break;
        }
        case PerceivedCreatures: case CreaturesInMeleeRing: {
            const bool ring = id == CreaturesInMeleeRing;
            if (ring && argc != 4 && argc != 5) invalid();
            if (!ring) arity(2);
            const auto observer = object();
            const auto start = ring ? real() : 0.f;
            const auto end = ring ? real() : 0.f;
            const int mode = integer();
            const auto index = argc == 5 ? unsigned(integer()) : 0u;
            ScriptArray::ObjectArray ids;
            if ((ring || mode == 0 || mode == 1) && creature(observer)) {
                if (!context.perception) throw UnsupportedScript("Missing observer perception state");
                std::set<unsigned> contacts;
                const auto it = context.perception->perceived.find(observer);
                if (it != context.perception->perceived.end()) contacts = it->second;
                for (const auto &edit : out.perception) {
                    if (edit.observer != observer) continue;
                    if (edit.clears()) contacts.clear();
                    else if (edit.remembered) contacts.insert(edit.target);
                }
                if (ring) {
                    for (auto it = contacts.begin(); it != contacts.end(); )
                        if (!creature(*it)) it = contacts.erase(it);
                        else ++it;
                    ++out.worksheetReads;
                    for (auto body : meleeBodiesInArc(context,out,observer,contacts,start,end,index))
                        if (mode != 1 || hostile(observer,body)) ids.push_back(body);
                } else {
                    for (auto body : contacts)
                        if (!mode || hostile(observer,body)) ids.push_back(body);
                }
            }
            ScriptArray result(&ids);
            if (!vm.StackPushArray(&result)) invalid();
            break;
        }
        case IsPerceiving: {
            arity(2);
            const auto observer = object(), target = object();
            vm.StackPushInteger(creature(observer) && perceived(observer,target));
            break;
        }
        case TriggerPerception: {
            arity(2);
            const auto observer = object(), target = object();
            vm.StackPushInteger(perceive(observer,target));
            break;
        }
        case ClearPerceptionList: {
            arity(1);
            const auto observer = object();
            if (creature(observer)) clearPerception(observer);
            break;
        }
        case GetActiveWeaponSet: {
            arity(1);
            const auto actor = object();
            if (!creature(actor)) vm.StackPushInteger(0);
            else vm.StackPushInteger(int(belongings(actor).holders.at(actor).activeSet));
            break;
        }
        case EffectVolume: {
            if (argc!=2 && argc!=3) invalid();
            auto value=makeEffect(5);
            value.integers={integer()};
            auto handler=key(text(true));
            const auto suffix=handler.find(".ncs");
            if (suffix!=handler.npos) handler.erase(suffix,4);
            value.strings.push_back(std::move(handler));
            const int extra=argc==3 ? integer() : 0;
            if (extra>0) {
                auto data=std::make_shared<EffectEngineData>();
                data->integers={0,0,extra};
                value.engine=std::move(data);
            }
            pushEffect(std::move(value));
            break;
        }
        case NewEffect: arity(1); pushEffect(makeEffect(integer())); break;
        case EffectModifyProperty: case EffectModifyPropertyHostile: {
            arity(6);
            auto effect = makeEffect(id == EffectModifyPropertyHostile ? 0x422 : 0x3f4);
            for (unsigned i = 0; i < 3; ++i) {
                const int stat = integer();
                const float amount = real();
                if (!i || (stat > 0 && effect.integers.size() == i)) {
                    effect.integers.push_back(stat);
                    effect.floats.push_back(amount);
                }
            }
            pushEffect(std::move(effect));
            break;
        }
        case ApplyEffectModifyProperty: case RemoveEffectModifyProperty:
            arity(1); modifyEffectProperties(id == RemoveEffectModifyProperty); break;
        case EffectDamage: case EffectImpact: {
            arity(id == EffectImpact ? 5 : 4);
            auto effect = makeEffect(id == EffectImpact ? 0x400 : 0x3f5);
            effect.floats.push_back(real());
            if (id == EffectImpact) effect.objects.push_back(object());
            effect.integers = {integer(),integer(),integer()};
            pushEffect(std::move(effect));
            break;
        }
        case GetWeaponRating: case GetWeaponDamage: case GetCreatureStrength:
        case GetWeaponStrength: case GetWeaponPenetration:
            arity(id == GetCreatureStrength ? 1 : id == GetWeaponPenetration ? 3 : 2);
            weaponStat(id);
            break;
        case AddCommand: actorOrder(argc); break;
        case GetCommandByIndex: {
            arity(2);
            const auto actor = object();
            // CCObject::GetCommandByIndex accepts an unsigned short.
            const auto index = std::uint16_t(integer());
            std::optional<ActorCommand> value;
            if (ccObject(actor)) {
                if (context.pendingCommand) value = context.pendingCommand(actor,index,out);
                else if (!out.commandEdits.empty() || !context.pendingCommandCount ||
                         index < context.pendingCommandCount(actor))
                    throw UnsupportedScript("Missing pending command lookup");
            }
            if (value) actionCommands.push(vm,std::move(*value));
            else if (!vm.StackPushEngineStructure(detail::CommandValues::kind,nullptr)) invalid();
            break;
        }
        case GetCommandQueueSize: {
            arity(1);
            const auto actor = object();
            unsigned count = 0;
            if (ccObject(actor)) {
                if (!context.pendingCommandCount)
                    throw UnsupportedScript("Missing pending command count");
                // Clear modes can remove existing commands and notify other
                // actors. A queued mutation needs a host preview before read.
                const bool added = std::any_of(out.orders.begin(),out.orders.end(),
                    [actor](const auto &op){ return op.actor == actor; });
                const bool cleared = std::any_of(out.clearCommands.begin(),out.clearCommands.end(),
                    [actor](const auto &op){ return op.first == actor; });
                if ((added || cleared) && context.previewPendingCount)
                    count = context.previewPendingCount(actor,out);
                else {
                    count = context.pendingCommandCount(actor);
                    // Clearing a queue that was empty cannot add commands.
                    if (added || (cleared && count))
                        throw UnsupportedScript("Missing staged pending command count");
                }
            }
            vm.StackPushInteger(int(count));
            break;
        }
        case IsImmortal: {
            arity(1);
            const auto actor = object();
            if (!ccObject(actor)) vm.StackPushInteger(0);
            else {
                const auto value = immortal(actor);
                if (!value) throw UnsupportedScript("Missing object immortality");
                vm.StackPushInteger(*value);
            }
            break;
        }
        case SpawnBodyBag: {
            if (argc != 1 && argc != 2) invalid();
            const auto target = object();
            spawnBodyBag(target,argc == 2 && integer() != 0);
            break;
        }
        case GetCreatureBodyBag:
            arity(1);
            vm.StackPushObject(int(creatureBodyBag(object())));
            break;
        case SetBodyBagDecayDelay: {
            if (argc!=1 && argc!=2) invalid();
            const auto actor=bodyBagOwner(object());
            const int delay=argc==2 ? integer() : 0;
            // SetObjectProperty redirects a body-bag placeable to the
            // creature whose inventory backs it. Other targets are ignored.
            if (actor!=~0u) out.actorUpdates[actor].decayDelayMs=delay;
            break;
        }
        case GetCanDiePermanently: {
            arity(1);
            const auto actor = object();
            if (!creature(actor) || poolMember(actor)) vm.StackPushInteger(0);
            else {
                const auto *holder = context.holder(actor);
                if (!holder) throw UnsupportedScript("Missing creature mortality");
                vm.StackPushInteger(!holder->noPermanentDeath);
            }
            break;
        }
        case HasDeathEffect: {
            if (argc != 1 && argc != 2) invalid();
            const auto actor = object();
            const bool flagged = argc > 1 && integer() > 0;
            const auto *top = creature(actor) ? topAnimation(actor) : nullptr;
            const bool dying = top && top->durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH;
            if (dying && flagged && !top->engine) throw UnsupportedScript("Missing death effect engine flag");
            vm.StackPushInteger(dying && (!flagged || top->engine->flag(3)));
            break;
        }
        case GetGameDifficulty: arity(0); vm.StackPushInteger(context.difficultyLevel); break;
        case DebugHelpers: arity(0); vm.StackPushInteger(0); break;
        case SetFrameResource:
            // FB_SETEFFECTRESOURCE and FB_SETEFFECTENABLED still consume
            // typed arguments when the renderer has no effect stack.
            arity(3); (void)text(); (void)text(); (void)real(); break;
        case SetFrameEnabled:
            arity(2); (void)text(); (void)integer(); break;
        case SetAtmosphere: {
            arity(2);
            const auto mode=unsigned(integer());
            const auto value=real();
            if (context.area.id==~0u) break;
            if (!AtmosphereOverrides::scalar(mode)) invalid();
            out.atmosphere.channels[mode]=value;
            break;
        }
        case SetAtmosphereColor: {
            arity(4);
            const int mode=integer();
            const ScriptVector rgb{real(),real(),real()};
            if (context.area.id==~0u) break;
            if (mode==23) out.atmosphere.fogColor=rgb;
            else {
                if (mode!=20 && mode!=21) invalid();
                // Sun and cloud RGB writes overlap the individual channel
                // commands. Fog color is only addressable as a triplet.
                const unsigned start=mode==20 ? 0u : 11u;
                out.atmosphere.channels[start]=rgb.x;
                out.atmosphere.channels[start+1]=rgb.y;
                out.atmosphere.channels[start+2]=rgb.z;
            }
            break;
        }
        case ResetAtmosphere:
            arity(0);
            if (context.area.id!=~0u) {
                out.resetAtmosphere=true;
                out.atmosphere={};
            }
            break;
        case CombatantType: case GetCreatureRank: case GetClassRank: {
            arity(id == GetClassRank ? 2 : 1);
            const auto actor = object();
            const auto classId = id == GetClassRank ? integer() : 0;
            if (!creature(actor)) vm.StackPushInteger(0);
            else {
                const auto *holder = context.holder(actor);
                if (!holder) throw UnsupportedScript("Missing creature metadata");
                const auto &record = *holder;
                if (id == CombatantType) {
                    if (!record.combatantType) throw UnsupportedScript("Missing creature combatant type");
                    vm.StackPushInteger(*record.combatantType);
                } else if (id == GetCreatureRank) {
                    auto change = out.actorUpdates.find(actor);
                    if (change != out.actorUpdates.end() && change->second.rank)
                        vm.StackPushInteger(*change->second.rank);
                    else if (record.rank) vm.StackPushInteger(*record.rank);
                    else throw UnsupportedScript("Missing creature rank");
                } else {
                    if (!record.classRanks) throw UnsupportedScript("Missing class ranks");
                    auto rank = record.classRanks->find(classId);
                    vm.StackPushInteger(rank == record.classRanks->end() ? 0 : rank->second);
                }
            }
            break;
        }
        case WeaponStyle: case IsHumanoid: {
            arity(1);
            const auto actor = object();
            if (!creature(actor)) vm.StackPushInteger(0);
            else {
                const auto setup = AttackSetup::load(context,actor);
                vm.StackPushInteger(id == WeaponStyle ? setup.style : int(setup.humanoid));
            }
            break;
        }
        case ThreatByObject: case ThreatByIndex: case GetThreatEnemy: case GetThreatSize: {
            arity(id == GetThreatSize ? 1 : 2);
            const auto actor = object();
            const auto *state = creature(actor) ? combatState(actor) : nullptr;
            const auto *table = state ? &state->threat : nullptr;
            const ThreatEntry *entry = nullptr;
            if (id == GetThreatSize) {
                vm.StackPushInteger(table ? int(table->entries.size()) : 0);
                break;
            }
            if (id == ThreatByObject) {
                const auto enemy = object();
                if (table) entry = table->find(enemy);
            } else {
                const unsigned index = unsigned(integer());
                if (table && index < table->entries.size()) entry = &table->entries[index];
            }
            if (id == GetThreatEnemy) vm.StackPushObject(entry ? entry->enemy : ~0u);
            else vm.StackPushFloat(entry ? entry->total() : 0.f);
            break;
        }
        case ClearThreatTable: case ClearEnemyThreat: case UpdateThreatTable: {
            arity(id == ClearThreatTable ? 1 : id == ClearEnemyThreat ? 2 : 3);
            const auto actor = object();
            const auto enemy = id == ClearThreatTable ? ~0u : object();
            const float amount = id == UpdateThreatTable ? real() : 0.f;
            if (creature(actor)) {
                auto &table = editCombat(actor).threat;
                if (id == ClearThreatTable) table.entries.clear();
                else if (id == ClearEnemyThreat) table.remove(enemy);
                else table.adjust(enemy,amount);
            }
            break;
        }
        case SetFacing: case SetFacingObject: case SetFacingPosition: case SetOrientation:
            setFacing(id,argc); break;
        case SetCooldown: case RemainingCooldown:
            cooldown(id,argc); break;
        case GetAutoPauseCombat: arity(0); vm.StackPushInteger(context.autoPauseCombat); break;
        case TogglePause:
            if (argc != 0 && argc != 1) invalid();
            out.pause = argc ? integer() != 0 : !out.pause.value_or(context.paused);
            break;
        case IsPartyAIEnabled: case GetNumTactics:
            arity(1); tacticsQuery(id); break;
        case IsTacticEnabled: case GetTacticTargetType: case GetTacticTargetObject:
        case GetTacticCondition: case GetTacticConditionObject: case GetTacticCommand:
        case GetTacticCommandParam: case GetTacticCommandItem:
            arity(2); tacticsQuery(id); break;
        case GetGore: {
            arity(1);
            const auto actor = object();
            float level = 0;
            if (context.showGore && creature(actor)) {
                const auto *state = context.combat ? combatState(actor) : nullptr;
                if (state && state->gore) level = *state->gore;
                else {
                    const auto *holder = context.holder(actor);
                    if (!holder || !holder->gore) throw UnsupportedScript("Missing actor appearance");
                    level = *holder->gore;
                }
            }
            vm.StackPushFloat(level);
            break;
        }
        case SetGore: {
            arity(2);
            const auto actor = object();
            const auto level = real();
            if (creature(actor)) editCombat(actor).gore = std::clamp(level,0.f,1.f);
            break;
        }
        case GetPackageAI: {
            arity(1);
            const auto actor = object();
            if (!creature(actor)) vm.StackPushInteger(0);
            else {
                const auto *holder = context.holder(actor);
                if (!holder || !holder->packageAI) throw UnsupportedScript("Missing AI package");
                vm.StackPushInteger(*holder->packageAI);
            }
            break;
        }
        case CanUseConditionedAbility: {
            arity(3);
            const auto actor = object();
            const int ability = integer(), mask = integer();
            vm.StackPushInteger(creature(actor) &&
                canUseConditionedAbility(context,actor,ability,mask,&out));
            break;
        }
        case GetConditionedAbilities: {
            arity(2);
            const auto actor = object();
            const int mask = integer();
            ScriptArray::IntArray rejected;
            if (creature(actor)) {
                const auto edit = out.actorUpdates.find(actor);
                const std::vector<int> *active = nullptr;
                if (edit != out.actorUpdates.end() && edit->second.activeModals)
                    active = &*edit->second.activeModals;
                else if (const auto *origin = context.actorData(actor); origin && origin->activeModals)
                    active = &*origin->activeModals;
                if (!active) throw UnsupportedScript("Missing active modal list");
                // ForScript_GetConditionedAbilities returns the currently
                // active abilities that no longer satisfy the chosen mask.
                for (int ability : *active)
                    if (!canUseConditionedAbility(context,actor,ability,mask,&out))
                        rejected.push_back(ability);
            }
            ScriptArray result(&rejected);
            if (!vm.StackPushArray(&result)) invalid();
            break;
        }
        case GetAllObjectsInShape: case FilterObjectsInShape:
            objectsInShape(argc,id==FilterObjectsInShape); break;
        case InTrigger: {
            arity(2);
            const auto actor=object();
            const auto trigger=object();
            if (!creature(actor) || trigger==~0u) vm.StackPushInteger(0);
            else {
                if (!context.inTrigger) throw UnsupportedScript("Missing creature trigger membership");
                vm.StackPushInteger(context.inTrigger(actor,trigger));
            }
            break;
        }
        case GetAbilitiesDueToAreas: {
            arity(1);
            const auto actor = object();
            ScriptArray::IntArray abilities;
            if (creature(actor)) {
                if (!context.areaAbilities) throw UnsupportedScript("Missing area effect trigger membership");
                const auto values = context.areaAbilities(actor);
                if (values.size() > 4096) throw std::runtime_error("Area effect ability limit");
                for (int value : values) if (value) abilities.push_back(value);
            }
            ScriptArray result(&abilities);
            if (!vm.StackPushArray(&result)) invalid();
            break;
        }
        case SetCombatState: {
            arity(2);
            const auto actor = object();
            const int next = integer();
            if (!creature(actor)) break;
            auto &entry = editCombat(actor);
            if (entry.combatState == next) break;
            if (out.combatTransitions.size() >= 256) throw std::runtime_error("Combat transition limit");
            const auto setup = AttackSetup::load(context,actor);
            out.combatTransitions.push_back({actor,entry.combatState,next,setup.humanoid});
            entry.combatState = next;
            if (next != 1) entry.target = ~0u;
            detail::postureChange(context,out,out.combatTransitions.back());
            break;
        }
        case GetCombatState: {
            arity(1);
            const auto actor = object();
            const auto *state = creature(actor) ? combatState(actor) : nullptr;
            vm.StackPushInteger(state ? state->combatState : 0);
            break;
        }
        case GetAttackTarget: {
            arity(1);
            const auto actor = object();
            const auto *state = creature(actor) ? combatState(actor) : nullptr;
            vm.StackPushObject(state ? int(state->target) : -1);
            break;
        }
        case SetAbilityResult: {
            if (argc != 2 && argc != 3) invalid();
            const auto caster = object();
            CastRecord value;
            value.result = integer();
            if (argc == 3) value.targetHook = integer();
            if (!creature(caster) || !context.actorCommand)
                throw UnsupportedScript("Missing ability command owner");
            const auto command = context.actorCommand(caster,false);
            if (!command) throw UnsupportedScript("Missing current ability command");
            // SETABILITYRESULT snapshots the current command, including
            // CDataArrays' zero vector and invalid object defaults.
            if (!command->integers.empty()) value.ability = command->integers[0];
            if (!command->objects.empty()) value.target = command->objects[0];
            if (command->objects.size() > 1) value.item = command->objects[1];
            if (!command->vectors.empty()) value.location = command->vectors[0];
            editCombat(caster).cast = value;
            break;
        }
        case SetCommandResult: {
            arity(2);
            const auto actor = object();
            const auto result = integer();
            if (ccObject(actor)) editCombat(actor).commandResult = result;
            break;
        }
        case SetAttackDuration: case SetAimLoopDuration: {
            arity(2);
            const auto actor = object();
            const int ms = detail::milliseconds(real());
            if (creature(actor)) {
                auto &state = editCombat(actor);
                if (id == SetAttackDuration) state.attackDurationMs = ms;
                else state.aimLoopMs = ms;
            }
            break;
        }
        case SetAttackResult: {
            arity(5);
            const auto actor = object();
            const int main = integer();
            const auto *primary = effectValue();
            const int off = integer();
            const auto *secondary = effectValue();
            if (creature(actor)) {
                const auto *state = combatState(actor);
                if (state && state->current) {
                    auto &writable = editCombat(actor);
                    writable.setHand(0,main,primary);
                    writable.setHand(1,off,secondary);
                }
            }
            break;
        }
        case RetrieveImpact: {
            arity(2);
            const auto actor = object();
            const auto key = unsigned(integer());
            std::optional<ScriptEffect> effect;
            if (creature(actor) && combatState(actor)) effect = editCombat(actor).takeImpact(key);
            if (effect) pushEffect(std::move(*effect));
            else if (!vm.StackPushEngineStructure(effectKind,nullptr)) invalid();
            break;
        }
        case PlayOverlayAnimation: {
            arity(3);
            const auto actor = object();
            const int animation = integer();
            const bool flag = integer() != 0;
            if (ccObject(actor)) {
                if (out.overlays.size() >= 512) throw std::runtime_error("Overlay animation limit");
                out.overlays.push_back({actor,animation,flag,5.f});
            }
            break;
        }
        case SignalDamage: {
            arity(2);
            const auto actor = object(), member = object();
            if (creature(actor) && partyContains(member)) {
                if (out.damageIndicators.size() >= 512) throw std::runtime_error("Damage indicator limit");
                out.damageIndicators.emplace_back(actor,member);
            }
            break;
        }
        case PlaySoundSet: {
            if (argc != 2 && argc != 3) invalid();
            const auto actor = object();
            const auto soundSet = integer();
            const auto volume = argc == 3 ? real() : 0.f;
            if (creature(actor)) {
                if (out.soundSets.size() >= 512) throw std::runtime_error("Creature sound limit");
                out.soundSets.push_back({actor,soundSet,volume});
            }
            break;
        }
        case PrintToScreen:
            // The retail VM consumes all three debug arguments without
            // forwarding the message to the player or the log.
            arity(3); (void)text(); (void)integer(); (void)real(); break;
        case SetPosition: arity(3); setPosition(); break;
        case GetCreatureTreasureCategory: case GetPlaceableTreasureCategory: case GetPlaceableTreasureRank: {
            arity(1);
            const auto target=object();
            const auto *holder=context.holder(target);
            const bool rank=id==GetPlaceableTreasureRank;
            int value=0;
            if (id==GetCreatureTreasureCategory) {
                if (holder && holder->type==ScriptConst::OBJECT_TYPE_CREATURE) value=holder->treasureCategory;
            } else if (holder && holder->type==ScriptConst::OBJECT_TYPE_PLACEABLE && (!rank || holder->rank)) {
                value=rank ? *holder->rank : holder->treasureCategory;
            } else if (target==context.owner.id || context.lookupPlaceable) {
                if (const auto placed=placeableFor(target))
                    value=rank ? placed->treasure.rank : placed->treasure.category;
            }
            vm.StackPushInteger(value);
            break;
        }
        case GetNameStrRef: {
            arity(1);
            const unsigned target = object();
            // An override replaces the display text but leaves its original
            // talk-table reference accessible to scripts.
            int reference = 0;
            if (const auto *entry = item(target)) reference = int(entry->nameId);
            else if (const auto *holder = context.holder(target)) reference = int(holder->nameId);
            vm.StackPushInteger(reference);
            break;
        }
        case GetName: {
            arity(1);
            const unsigned target = object();
            std::string value;
            if (target != ~0u) {
                unsigned reference = ~0u;
                if (const auto *entry = item(target)) {
                    value = entry->nameOverride;
                    reference = entry->nameId;
                } else if (const auto *holder = context.holder(target)) {
                    value = holder->nameOverride;
                    reference = holder->nameId;
                }
                if (value.empty() && reference != ~0u && context.localized) value = context.localized(reference);
                if (value.empty() && context.objectName) value = context.objectName(target);
            }
            pushText(value.c_str());
            break;
        }
        case SetTimeBeforeDecay: arity(1); out.timeBeforeDecay = integer(); break;
        case PlaySound: {
            arity(2);
            const auto target = object();
            auto name = text();
            if (!ccObject(target)) break;
            if (out.positionalSounds.size() >= 512) throw UnsupportedScript("Positional sound limit");
            const auto location = context.currentLocation(target,out);
            if (!location) throw UnsupportedScript("Missing positional sound location");
            out.positionalSounds.push_back({target,std::move(name),location->position});
            break;
        }
        case PlayMusic: case StopMusic:
            // The PC PlayOrStopMusic handler consumes the string and
            // obtains SoundManager. It issues no playback command.
            arity(1); (void)text(); break;
        case ActivateSound: case SetMusicVolume: {
            arity(2);
            auto tag = text();
            const int value = integer();
            if (controlledActor() == ~0u || context.area.id == ~0u) break;
            if (out.audio.size() >= 512) throw std::runtime_error("Area audio limit");
            using Kind = AreaAudioChange::Kind;
            out.audio.push_back({id == ActivateSound ? Kind::sound : Kind::musicVolume,
                                 context.area.id,std::move(tag),id == ActivateSound ? int(value != 0) : value});
            break;
        }
        case GetStringLength: case IsStringEmpty: {
            arity(1);
            ECString value;
            if (!vm.StackPopString(&value)) invalid();
            vm.StackPushInteger(id == IsStringEmpty ? int(value.empty()) : int(value.size()));
            break;
        }
        case GetBackpackSize: case SetBackpackSize: {
            const bool change = id == SetBackpackSize;
            arity(change ? 2 : 1);
            backpackSize(change);
            break;
        }
        case InventoryList: {
            if (argc != 4 && argc != 5) invalid();
            const auto target = object();
            const int mode = integer(), base = integer();
            const auto tag = text();
            const bool backpack = argc == 5 && integer() != 0;
            ScriptArray::ObjectArray ids;
            if (target != ~0u) {
                const auto &source = belongings(target);
                for (auto value : source.list(target,mode,base,tag,backpack,&edits(source)))
                    ids.push_back(value);
            }
            ScriptArray result(&ids);
            if (!vm.StackPushArray(&result)) invalid();
            break;
        }
        case ScaleEquippedItems: {
            arity(2);
            const auto target = object();
            const auto level = integer();
            if (creature(target) && !partyContains(target)) {
                const auto &source = belongings(target);
                const auto areaRow = context.area.id == ~0u ? 0 : localInt(context.area.id,"area_id");
                source.scaleEquipment(target,level,unsigned(areaRow),context,out,edits(source));
            }
            break;
        }
        case EquipItem: {
            arity(4);
            const auto target = object(), id = object();
            const int slot = integer(), set = integer();
            std::optional<WornItem> equipped;
            if (creature(target) && item(id)) {
                const auto &source = belongings(target);
                std::vector<EquipmentEffect> modifiers;
                equipped = source.equip(target,id,slot,set,context,out,edits(source),modifiers);
                const auto &holder = source.holders.at(target);
                if (equipped && equipped->set == holder.activeSet) {
                    for (const auto &property : modifiers) applyEquipmentEffect(target,id,property);
                    // Equipment::OnItemAdded delivers EQUIP synchronously.
                    // The nested program must see the pending slot.
                    equipmentEvent(target,*equipped,true);
                }
            }
            vm.StackPushInteger(equipped.has_value());
            break;
        }
        case UnequipItem: {
            arity(2);
            const auto actor=object(), id=object();
            vm.StackPushInteger(unequip(actor,id));
            break;
        }
        case ItemInSlot: {
            if (argc != 2 && argc != 3) invalid();
            const unsigned slot = unsigned(integer()), target = object();
            const unsigned set = argc == 3 ? unsigned(integer()) : ~0u;
            if (target == ~0u) vm.StackPushObject(-1);
            else {
                const auto &source = belongings(target);
                vm.StackPushObject(int(source.equipped(target,slot,set,&edits(source))));
            }
            break;
        }
        case CountItems: case ItemPossessed: {
            arity(2);
            const auto target = object();
            const auto tag = text();
            if (target == ~0u) {
                if (id == CountItems) vm.StackPushInteger(0);
                else vm.StackPushObject(-1);
                break;
            }
            const auto &source = belongings(target);
            if (id == CountItems) vm.StackPushInteger(source.count(target,tag,&edits(source)));
            else vm.StackPushObject(int(source.first(target,tag,&edits(source))));
            break;
        }
        case RemoveItemsByTag: removeItems(argc); break;
        case SetItemDroppable: {
            if (argc != 1 && argc != 2) invalid();
            const auto target = object();
            const bool value = argc == 2 && integer() != 0;
            if (item(target)) {
                const auto &source = inventory(target);
                source.setDroppable(target,value,edits(source));
            }
            break;
        }
        case SetItemMaterial: {
            arity(2);
            const auto target = object();
            const auto value = integer();
            if (target != ~0u) {
                const auto &source = inventory(target);
                source.setMaterial(target,value,edits(source),itemFlags(source),context.worksheets);
            }
            break;
        }
        case GetItemStat: {
            arity(2);
            const auto id = object();
            const auto stat = integer();
            const auto *entry = queryItem(id);
            if (entry && !context.worksheets) throw UnsupportedScript("Missing item stat worksheets");
            vm.StackPushFloat(entry ? entry->stat(*context.worksheets,stat) : 0.f);
            break;
        }
        case GetBaseItem: case GetItemMaterial: case GetItemValue: case GetItemAbility: case ItemDamaged: case GetItemEquipSlot:
        case ItemUnique: case ItemStealable: case MaterialProgression:
        case ItemDroppable: case ItemStack: case MaximumStack: case IsIndestructible:
            arity(1); itemProperty(id); break;
        case SetIndestructible: {
            arity(2);
            const auto target = object();
            const auto value = integer() != 0;
            if (target != ~0u) {
                const auto &source = inventory(target);
                if (source.find(target,&edits(source))) itemFlags(source).emplace_back(target,value);
            }
            break;
        }
        case GetResource: {
            arity(1);
            const auto target = object();
            const auto *saved = context.actorData(target);
            if (target == ~0u) pushText("");
            else if (const auto *entry = item(target)) pushText(entry->resource.c_str());
            else if (saved && !saved->resource.empty()) pushText(saved->resource.c_str());
            else throw UnsupportedScript("Missing object resource name");
            break;
        }
        case StringToFloat: {
            arity(1);
            // ECString::WideToFloat parses a double before narrowing.
            const auto value = float(std::strtod(text().c_str(),nullptr));
            if (!std::isfinite(value)) invalid();
            vm.StackPushFloat(value);
            break;
        }
        case StringToInt: case HexStringToInt: {
            arity(1);
            // Both names use ECString::WideToLongSigned (base zero).
            // Windows long is 32-bit, including overflow saturation.
            const long value = std::strtol(text().c_str(), nullptr, 0);
            vm.StackPushInteger(int(std::clamp(value, long(std::numeric_limits<int>::min()),
                                              long(std::numeric_limits<int>::max()))));
            break;
        }
        case GetCanLevelUp: case GetAutoLevel: {
            arity(1);
            const auto target = object();
            const auto state = creature(target) ? levelState(target) : LevelState{};
            vm.StackPushInteger(id == GetAutoLevel ? state.autoLevel.value_or(0) :
                                                    int(state.canLevelUp.value_or(false)));
            break;
        }
        case SetCanLevelUp: {
            if (argc != 1 && argc != 2) invalid();
            const auto target = object();
            if (argc == 2) (void)integer();
            updateCanLevel(target);
            break;
        }
        case SetAutoLevel: {
            arity(2);
            const auto target = object();
            const auto value = integer();
            if (creature(target)) {
                auto state = levelState(target);
                state.autoLevel = value;
                out.levelChanges.push_back({target,state});
            }
            break;
        }
        case SetTrainingMode: arity(1); trainingMode(integer()); break;
        case ShowTutorial:
            // The registered PC command consumes the argument only.
            arity(1); (void)integer(); break;
        case HighlightElement: {
            if (argc != 1 && argc != 2) invalid();
            const int index = integer(), argument = argc == 2 ? integer() : 0;
            const auto state = trainingState();
            auto &update = out.trainingUpdates.emplace_back();
            update.previous = update.mode = state.mode;
            update.highlight.emplace(index,argument);
            break;
        }
        case SetCameraZoom:
            arity(1); out.cameraZoomTarget = std::clamp(real(),0.f,1.f)*2.f - 1.f; break;
        case BeginTrainingStep: {
            if (argc != 2 && argc != 3) invalid();
            const int step = integer(), event = integer(), argument = argc == 3 ? integer() : 0;
            auto state = trainingState();
            out.trainingUpdates.push_back(state.begin(step,event,argument));
            out.training = state;
            break;
        }
        case ClearAllCommands: {
            arity(2);
            const auto target = object();
            const bool hard = integer() == 1;
            const bool success = ccObject(target);
            if (success) clearCommands(target,hard);
            vm.StackPushInteger(success);
            break;
        }
        case GetEffectsFlags: arity(1); vm.StackPushInteger(effectsFlags(object())); break;
        case RemoveEffectsByParameters: arity(4); removeEffects(); break;
        case RemoveEffectsByCreator: {
            arity(2);
            EffectQuery query;
            query.creator = object();
            query.ability = integer();
            // A creator can own effects applied to other objects. Follow
            // the same ordered area scan used for GetEffectsByCreator.
            for (const auto target : effectOwners(query.creator)) removeEffects(target,query,false);
            break;
        }
        case RemoveEffect: {
            arity(2);
            const auto target=object();
            const auto *value=effectValue();
            if (target!=~0u && value && value->id!=~0u && value->durationType!=5 &&
                value->durationType!=ScriptConst::EFFECT_DURATION_TYPE_DEATH) {
                EffectQuery query;
                query.id=value->id;
                removeEffects(target,query,false);
            }
            break;
        }
        case GetEffects: case HasEffect: case EffectsByCreator: queryEffects(id, argc); break;
        case EffectType: case EffectValid: case EffectId: case EffectFlags: case EffectAnimation:
        case EffectCreator: case EffectAbility: case EffectDurationType:
            arity(1); readEffect(id); break;
        case EffectInt: case EffectFloat: case EffectString: case EffectObject:
            arity(2); readEffect(id); break;
        case SetEffectFlags: case SetEffectAnimation: case SetEffectCreator: case SetEffectAbility:
            arity(2); writeEffect(id); break;
        case SetEngineInt: case SetEngineFloat:
        case SetEffectInt: case SetEffectFloat: case SetEffectString: case SetEffectObject:
            arity(3); writeEffect(id); break;
        case EffectVisual: {
            arity(6);
            const auto creator = object(), target = object();
            auto visual = makeEffect(4);
            visual.integers.push_back(integer());
            visual.durationType = int(std::uint8_t(integer()));
            visual.durationMs = detail::milliseconds(real());
            visual.ability = integer();
            visual.creator = effectCreator(creator);
            if (ccObject(target)) applyVisual(target,std::move(visual));
            break;
        }
        case ApplyAtLocation: case ApplyEffect:
            applyEffect(argc,id == ApplyAtLocation);
            break;
        case CurrentEvent:
            arity(0);
            vm.StackPushEngineStructure(0, const_cast<AreaEvent *>(current));
            break;
        case NewEvent: arity(1); publish({integer(), selfId, {}}); break;
        case EventValid: {
            arity(1);
            const auto *e = eventValue(true);
            vm.StackPushInteger(e && e->type != 0);
            break;
        }
        case EventType: arity(1); vm.StackPushInteger(eventValue()->type); break;
        case EventCreator: arity(1); vm.StackPushObject(int(eventValue()->creator)); break;
        case EventTarget: arity(1); vm.StackPushObject(int(eventValue()->target)); break;
        case EventInteger: case EventObject: case EventString: case EventFloat: case EventLocation: {
            arity(2);
            const auto &event = *eventValue();
            const auto index = std::size_t(integer());
            if (id == EventInteger)
                vm.StackPushInteger(index < event.integers.size() ? event.integers[index] : 0);
            else if (id == EventObject)
                vm.StackPushObject(index < event.objects.size() ? int(event.objects[index]) : -1);
            else if (id == EventFloat)
                vm.StackPushFloat(index < event.floats.size() ? event.floats[index] : 0.f);
            else if (id == EventLocation)
                locations.push(vm,{areaOf(event.creator,0),
                    index < event.vectors.size() ? event.vectors[index] : ScriptVector{},{}});
            else pushText(index < event.strings.size() ? event.strings[index].c_str() : "");
            break;
        }
        case SetCreator: case SetEventType: case SetInteger: case SetObject: case SetString: case SetEventFloat:
        case SetEventLocation:
            arity(id == SetCreator || id == SetEventType ? 2 : 3);
            updateEvent(id);
            break;
        case FireHomingProjectile: {
            arity(5);
            HomingProjectile projectile;
            projectile.row = integer();
            projectile.source = readVector();
            projectile.target = object();
            projectile.attachedVisual = integer();
            projectile.receiver = object();
            unsigned handle = ~0u;
            if (projectile.row) {
                handle = allocateObject();
                out.projectiles.emplace(handle,projectile);
            }
            vm.StackPushObject(int(handle));
            break;
        }
        case SetProjectileImpactEvent: {
            arity(2);
            const auto handle = object();
            const auto *ev = eventValue(true);
            const auto *live = context.lookupObject ? context.lookupObject(handle) : nullptr;
            if (ev && (out.projectiles.count(handle) ||
                       (live && live->type == ScriptConst::OBJECT_TYPE_PROJECTILE)))
                out.projectileEvents[handle] = *ev;
            break;
        }
        case SignalEvent: case DelayEvent: {
            const int minimum = id == SignalEvent ? 2 : 3;
            if (argc != minimum && argc != minimum+1) invalid();
            signal(id, argc);
            break;
        }
        case HandleEvent: {
            arity(2);
            auto *previous = current;
            current = eventValue();
            auto script = text(true);
            script = script.substr(0, script.find('.'));
            if (script.empty() && selfId != context.owner.id)
                throw UnsupportedScript("Missing actor event script");
            invoke(script.empty() ? context.handler : script, selfId);
            current = previous;
            break;
        }
        case CurrentScriptName: arity(0); pushText(vm.scripts[vm.nestingLevel].name); break;
        case IntToString: arity(1); pushText(std::to_string(integer()).c_str()); break;
        case IntToHexString: {
            arity(1);
            char value[11];
            std::snprintf(value,sizeof(value),"0x%08x",unsigned(integer()));
            pushText(value);
            break;
        }
        case FAbs: arity(1); vm.StackPushFloat(std::fabs(real())); break;
        case Sin: arity(1); vm.StackPushFloat(std::sin(real())); break;
        case Pow: {
            arity(2);
            const float base=real(), exponent=real();
            vm.StackPushFloat(base==0 && exponent<0 ? 0.f : std::pow(base,exponent));
            break;
        }
        case Abs: {
            arity(1);
            const auto n = integer();
            vm.StackPushInteger(n < 0 ? int(0u - unsigned(n)) : n);
            break;
        }
        case LogStoryEvent: {
            arity(1);
            const auto eventId = integer();
            if (eventId > 0 && context.progression) {
                // SaveGame appends each occurrence, even when another
                // story entry with the same title already exists.
                const auto seconds = std::max(0,context.worldSeconds.value_or(0));
                out.story.push_back({unsigned(eventId),unsigned(seconds)});
            }
            break;
        }
        case HasAchievementId: case UnlockAchievementId: case IncrementAchievement:
        case AchievementCount: case HasAchievement: case UnlockAchievement:
            achievement(id,argc); break;
        case GetTime:
            arity(0);
            if (!context.worldSeconds) throw UnsupportedScript("Missing world timer");
            vm.StackPushInteger(*context.worldSeconds);
            break;
        case FloatToString: {
            arity(3);
            const auto value = real();
            const auto width = std::clamp(integer(),0,18);
            const auto precision = std::clamp(integer(),0,9);
            formatted("%*.*f",width,precision,double(value));
            break;
        }
        case ObjectToString: arity(1); pushText(std::to_string(int(object())).c_str()); break;
        case VectorToString: {
            arity(1);
            const auto v = readVector();
            formatted("%f %f %f",double(v.x),double(v.y),double(v.z));
            break;
        }
        case ResourceToString: arity(1); pushText(text(true).c_str()); break;
        case GetLowResTimer:
            arity(0);
            vm.StackPushInteger(int(context.milliseconds ? *context.milliseconds : Clock::Microseconds()/1000));
            break;
        case StringUppercase: case StringLowercase: {
            arity(1);
            ECString value;
            if (!vm.StackPopString(&value)) invalid();
            // ECString case conversion affects ASCII letters only,
            // independent of the OS locale and the language of the TLK.
            for (auto &c : value) {
                if (id==StringUppercase && c>='a' && c<='z') c-='a'-'A';
                else if (id==StringLowercase && c>='A' && c<='Z') c+='a'-'A';
            }
            pushText(value);
            break;
        }
        case StringRight: case StringLeft: {
            arity(2);
            ECString source, result;
            if (!vm.StackPopString(&source)) invalid();
            // ECString takes an unsigned count and clamps it to the text length.
            const auto length = std::min<std::size_t>(unsigned(integer()),source.size());
            const auto offset = id == StringRight ? source.size()-length : 0;
            if (length) result.assign(source.c_str()+offset,length);
            pushText(result);
            break;
        }
        case Substring: {
            arity(3);
            ECString source, destination;
            if (!vm.StackPopString(&source)) invalid();
            const auto offset = unsigned(integer()), length = unsigned(integer());
            if (offset < source.size())
                destination.assign(source.c_str() + offset, std::min<std::size_t>(length, source.size()-offset));
            pushText(destination);
            break;
        }
        case FindSubstring: {
            arity(3);
            ECString source, target;
            if (!vm.StackPopString(&source) || !vm.StackPopString(&target)) invalid();
            const std::wstring_view haystack(source.c_str(), source.size());
            const std::wstring_view needle(target.c_str(), target.size());
            vm.StackPushInteger(int(haystack.find(needle, unsigned(integer()))));
            break;
        }
        case GetPrcEnabled: {
            arity(1);
            const auto uid = text();
            vm.StackPushInteger(context.addIn && context.addIn(uid).available());
            break;
        }
        case TakeScreenshot: {
            if (argc != 0 && argc != 5) invalid();
            StoryCapture request;
            if (argc) {
                request.hideInterface = integer() != 0;
                request.title = unsigned(integer());
                request.description = unsigned(integer());
                request.category = unsigned(integer());
                request.event = text();
            }
            if (context.autoScreenshots) out.captures.push_back(std::move(request));
            break;
        }
        case ShowAreaUnlocked: {
            if (argc!=1 && argc!=2) invalid();
            // Alert type 10 keeps a localized caption and an optional icon.
            // This is a notification only. Plot scripts own the actual unlock.
            if (out.floating.size()>=512) throw UnsupportedScript("Campaign message limit");
            FloatingText alert{controlledActor(),text(),0,0,0.f,FloatingText::Kind::areaUnlocked};
            if (argc==2) alert.icon=text();
            out.floating.push_back(std::move(alert));
            break;
        }
        case DisplayStatusMessage: case DisplayPortraitMessage: {
            const bool portrait = id == DisplayPortraitMessage;
            arity(portrait ? 3 : 2);
            const auto target = portrait ? object() : controlledActor();
            auto message = text();
            const int color = integer();
            if (out.floating.size() >= 512) throw UnsupportedScript("Campaign message limit");
            out.floating.push_back({target,std::move(message),0,color,0.f,
                portrait ? FloatingText::Kind::portrait : FloatingText::Kind::status});
            break;
        }
        case DisplayFloatyMessage: {
            if (argc != 4 && argc != 5) invalid();
            FloatingText request{object(), text(), integer(), integer(), 0};
            if (argc == 5 && (!vm.StackPopFloat(&request.duration) || !std::isfinite(request.duration)))
                invalid();
            // The UI accepts this request only for objects near camera focus.
            if (request.object != ~0u) out.floating.push_back(std::move(request));
            break;
        }
        case SetPlotGiver: {
            arity(2);
            const auto obj = object();
            const bool enabled = integer() != 0;
            if (obj != ~0u) out.plotGivers.emplace_back(obj, enabled);
            break;
        }
        case GetStringByStrId: {
            arity(1);
            const auto line = unsigned(integer());
            if (!context.localized) throw UnsupportedScript("Missing talk tables");
            pushText(context.localized(line).c_str());
            break;
        }
        case ReadIniEntry: {
            arity(2);
            const auto section = text(), name = text();
            if (section == "OnlineOptions") pushText("Access Denied");
            else if (context.startupCutsceneRequested && key(section) == "debugoptions" &&
                     key(name) == "skipchargen") pushText("1");
            else if (context.readSetting) pushText(context.readSetting(section, name).c_str());
            else throw UnsupportedScript("Missing campaign settings");
            break;
        }
        case ToString: arity(1); toString(); break;
        case IntToFloat: arity(1); vm.StackPushFloat(float(integer())); break;
        case AppearanceType: {
            arity(1);
            const auto obj = object();
            unsigned type = ~0u;
            if (obj != ~0u && (creature(obj) || owner(obj).type == ScriptConst::OBJECT_TYPE_PLACEABLE)) {
                if (!context.appearance) throw UnsupportedScript("Missing appearance lookup");
                type = context.appearance(obj);
            }
            vm.StackPushInteger(int(type));
            break;
        }
        case FloatToInt: {
            arity(1);
            float value;
            if (!vm.StackPopFloat(&value) || !std::isfinite(value) ||
                value < std::numeric_limits<int>::min() ||
                double(value) > std::numeric_limits<int>::max()) invalid();
            vm.StackPushInteger(int(value));
            break;
        }
        case ClearAmbientDialogs:
            arity(1); out.clearAmbient.push_back(object()); vm.StackPushInteger(1); break;
        case HasConversation:
            arity(1); vm.StackPushInteger(!defaultDialog(object()).empty()); break;
        case BeginConversation:
            vm.StackPushInteger(beginConversation(argc)); break;
        case SetHealth: case SetMaxHealth: {
            arity(2);
            const auto target=object();
            setHealth(target,integer(),id==SetMaxHealth);
            break;
        }
        case GetHealth: case GetMaxHealth: case IsDead: {
            arity(1);
            const auto target = object();
            if (id == IsDead) vm.StackPushInteger(ccObject(target) && health(target) <= 0);
            else vm.StackPushInteger(health(target,id == GetMaxHealth));
            break;
        }
        case CreatureProperty: case CreatureAttribute: {
            arity(3);
            const auto obj = object();
            const int stat = integer(), mode = integer();
            const float value = creature(obj) ? property(obj, stat, mode) : -1.f;
            if (id == CreatureProperty) vm.StackPushFloat(value);
            else {
                if (!std::isfinite(value) || double(value) < std::numeric_limits<int>::min() ||
                    double(value) > std::numeric_limits<int>::max()) invalid();
                vm.StackPushInteger(int(value));
            }
            break;
        }
        case CreaturePropertyType: {
            arity(2);
            const auto obj = object();
            const int stat = integer();
            if (!creature(obj)) vm.StackPushInteger(0);
            else if (context.statistics) vm.StackPushInteger(context.statistics->type(stat));
            else throw UnsupportedScript("Missing creature property definitions");
            break;
        }
        case SetCreatureProperty: case UpdateCreatureProperty: {
            arity(4);
            const auto obj = object();
            const int stat = integer();
            float value;
            if (!vm.StackPopFloat(&value) || !std::isfinite(value)) invalid();
            const int mode = integer();
            if (!creature(obj)) break;
            changeProperty(obj,stat,mode,value,id == UpdateCreatureProperty);
            break;
        }
        case SetTeamId: case GetTeamId: {
            arity(id == SetTeamId ? 2 : 1);
            const auto obj = object();
            if (!context.teams) throw UnsupportedScript("Missing area teams");
            if (id == SetTeamId) context.teams->assign(obj, integer(), out.teamChanges);
            else vm.StackPushInteger(context.teams->get(obj, out.teamChanges));
            break;
        }
        case GetTeam: {
            if (argc != 1 && argc != 2) invalid();
            const int team = integer();
            unsigned mask = ScriptConst::OBJECT_TYPE_CREATURE;
            if (argc == 2) {
                // GETTEAM uses the highest set bit to choose one engine
                // type rather than matching a union of object masks.
                mask = unsigned(integer());
                if (!mask || int(mask) < 0) throw UnsupportedScript("Invalid script team type");
                while (mask & (mask - 1)) mask &= mask - 1;
            }
            ScriptArray::ObjectArray ids;
            if (team != -1) {
                if (!context.teams) throw UnsupportedScript("Missing area teams");
                for (auto obj : context.teams->members(team, mask, out.teamChanges))
                    ids.push_back(obj);
            }
            ScriptArray results(&ids);
            if (!vm.StackPushArray(&results)) invalid();
            break;
        }
        case GetParty: arity(1); object(); vm.StackPushObject(-1); break;
        case PartySize: arity(1); object(); vm.StackPushInteger(int(activeParty().size())); break;
        case GetApproval: case AdjustApproval: case EnableApproval: case DescribeApproval:
            approval(id,argc); break;
        case GetPartyList: case GetPartyPool: {
            ScriptArray::ObjectArray ids;
            if (id == GetPartyList) {
                arity(1);
                object();
                for (auto &member : activeParty()) ids.push_back(member.id);
            } else {
                arity(0);
                if (!followerPool()) throw UnsupportedScript("Missing party pool");
                for (auto &member : *followerPool()) ids.push_back(member.id);
            }
            ScriptArray parties(&ids);
            vm.StackPushArray(&parties);
            break;
        }
        case SetFollowerState: case SetFollowerSubstate: case SetFollowerLocked: case SetFollowLeader: {
            arity(2);
            const auto target = object();
            const int value = integer();
            if (id == SetFollowerState) setFollowerState(target,value);
            else followerFlag(id,target,value);
            break;
        }
        case FollowerState: case FollowerSubstate: case IsFollowerLocked: case GetFollowLeader: {
            arity(1);
            if (!followerPool()) throw UnsupportedScript("Missing follower state");
            const auto *member = poolMember(object());
            if (id == GetFollowLeader) vm.StackPushInteger(!member || member->followLeader);
            else if (id == IsFollowerLocked) vm.StackPushInteger(member && member->locked);
            else if (id == FollowerSubstate) vm.StackPushInteger(member ? member->substate : 0);
            else vm.StackPushInteger(member ? member->followerState : 0);
            break;
        }
        case GetMaxLevel: arity(0); vm.StackPushInteger(maxLevel()); break;
        case AddGold: case SetGold: {
            arity(3);
            const int amount = integer();
            const auto obj = object();
            const bool notify = integer() != 0;
            if (creature(obj)) {
                const bool active = std::any_of(activeParty().begin(), activeParty().end(),
                                                [obj](const Object &v) { return obj == v.id; });
                out.moneyChanges.push_back({obj, amount, actor(obj) != nullptr, id == SetGold, active && notify});
            }
            break;
        }
        case GetGold: {
            arity(1);
            const auto obj = object();
            vm.StackPushInteger(creature(obj) ? currentMoney(obj) : 0);
            break;
        }
        case GetArraySize: {
            arity(1);
            ScriptStackValue value;
            if (!vm.StackPopValue(&value)) invalid();
            const bool array = (value.tag >= Scripting::ScriptType::IntArray &&
                                value.tag <= Scripting::ScriptType::ResourceArray) ||
                               value.tag == Scripting::ScriptType::EngineStructureArray + effectKind ||
                               value.tag == Scripting::ScriptType::EngineStructureArray + detail::LocationValues::kind;
            vm.StackPushInteger(array ? value.value.array->Size() : 0);
            break;
        }
        case GetControlled: arity(0); vm.StackPushObject(int(controlledActor())); break;
        case GetPartyLeader: arity(0); vm.StackPushObject(int(partyLeader())); break;
        case GetHero: arity(0); vm.StackPushObject(int(context.hero)); break;
        case IsHero: arity(1); vm.StackPushInteger(object() == context.hero); break;
        case IsFollower: arity(1); vm.StackPushInteger(partyContains(object())); break;
        case GetCreatureGender: case GetRace: case GetStealthEnabled: {
            arity(1);
            const auto obj = object();
            int value = id == GetStealthEnabled ? 0 : -1;
            if (creature(obj)) {
                const Actor *saved = context.actorData(obj);
                if (!saved) throw UnsupportedScript("Missing creature traits");
                if (id == GetCreatureGender) value = saved->gender;
                else if (id == GetRace) value = saved->race;
                else if (saved->stealth) value = *saved->stealth;
                else throw UnsupportedScript("Missing creature stealth state");
                if (value < 0) throw UnsupportedScript("Missing saved creature trait");
            }
            vm.StackPushInteger(value);
            break;
        }
        case HasAbility: {
            if (argc != 2 && argc != 3) invalid();
            const auto obj = object();
            const auto ability = integer();
            if (argc == 3) integer();
            const bool check = ability > 0 && creature(obj);
            vm.StackPushInteger(check && hasAbility(obj, ability));
            break;
        }
        case SetModalAbility: {
            arity(3);
            const auto target = object();
            const int ability = integer();
            setModal(target,ability,integer() != 0);
            break;
        }
        case IsConjuring: {
            arity(1);
            const auto id=object();
            const bool valid=creature(id);
            if (valid && !context.isConjuring) throw UnsupportedScript("Missing actor subaction state");
            vm.StackPushInteger(valid && context.isConjuring(id));
            break;
        }
        case IsModalActive: {
            arity(2);
            const auto obj = object();
            const int ability = integer();
            vm.StackPushInteger(creature(obj) && hasAbility(obj, ability,true));
            break;
        }
        case SetControllable: {
            arity(2);
            const auto id = object();
            setControl(id,integer() != 0,false);
            break;
        }
        case SetPrimaryControlled: arity(1); setControl(object(),true,true); break;
        case IsControlled: {
            arity(1);
            const auto &v = selectedParty();
            vm.StackPushInteger(std::find(v.begin(), v.end(), object()) != v.end());
            break;
        }
        case GetTag: {
            arity(1);
            auto obj = object();
            if (obj == ~0u) pushText("");
            else if (auto member = actor(obj)) pushText(member->tag.c_str());
            else if (auto *entry = item(obj)) pushText(entry->tag.c_str());
            else {
                const auto *ref = obj==context.owner.id || obj==context.area.id || obj==context.module.id
                    ? &owner(obj) : context.lookupObject ? context.lookupObject(obj) : nullptr;
                // A spawned loot proxy may still be part of this dispatch.
                // The PC's gen_ip_bodybag template carries its own tag.
                if (!ref && bodyBagOwner(obj)!=~0u) pushText("gen_ip_bodybag");
                else if (!ref && !context.lookupObject) throw UnsupportedScript("Missing object tag lookup");
                else pushText(ref && ref->type!=ScriptConst::OBJECT_TYPE_MAP ? ref->tag.c_str() : "");
            }
            break;
        }
        case IsObjectValid: {
            arity(1);
            const auto obj = object();
            const bool known = obj == context.owner.id || obj == context.module.id ||
                               obj == context.area.id || out.projectiles.count(obj) || actor(obj) || item(obj);
            const bool found = known || (obj != ~0u && context.lookupObject && context.lookupObject(obj)) ||
                               bodyBagOwner(obj) != ~0u;
            if (obj != ~0u && !found && !context.lookupObject)
                throw UnsupportedScript("Missing live object directory");
            vm.StackPushInteger(obj != ~0u && found);
            break;
        }
        case GetSingleNearestByTag: case GetNearestByTag: case GetNearest:
        case GetNearestByGroup: case GetNearestByHostility: {
            const bool single=id==GetSingleNearestByTag;
            const int required = id == GetNearest ? 5 : 6;
            if (single ? argc!=3 : (argc!=required && argc!=required+1)) invalid();
            if (!context.nearest) throw UnsupportedScript("Missing area search");
            NearestQuery query;
            query.source=object();
            if (single || id == GetNearestByTag) query.tag=text();
            if (id == GetNearestByGroup) {
                const int group = integer();
                if (group != -1) query.relation = [this,group](unsigned target) {
                    return membership(target).group == unsigned(group);
                };
            }
            if (id == GetNearestByHostility && integer()) {
                query.relation = [this,source = query.source](unsigned target) {
                    return hostile(target,source);
                };
            }
            if (!single) {
                query.types=unsigned(integer());
                query.count=unsigned(std::max(1,integer()));
                query.living=integer()!=0;
                query.perceived=integer()!=0;
                if (query.perceived && context.perception)
                    query.seen = [this,source = query.source](unsigned target) {
                        return perceived(source,target);
                    };
            }
            if (single || argc==required+1) query.includeSource=integer()!=0;
            const auto hits=context.nearest(query);
            if (hits.size()>query.count) invalid();
            if (single) vm.StackPushObject(hits.empty() ? -1 : int(hits.front()));
            else {
                ScriptArray::ObjectArray ids;
                for (auto value : hits) ids.push_back(value);
                ScriptArray results(&ids);
                if (!vm.StackPushArray(&results)) invalid();
            }
            break;
        }
        case GetObjectByTag: {
            arity(2);
            if (!context.byTag) throw UnsupportedScript("Missing module tag index");
            const auto tag = text();
            const auto index = integer();
            vm.StackPushObject(int(context.byTag(std::string_view(tag).substr(0, 64), index)));
            break;
        }
        case GetGroupId: {
            arity(1);
            const auto target = object();
            vm.StackPushInteger(ccObject(target) ? int(membership(target).group) : -1);
            break;
        }
        case SetGroupId: case SetReactionOverride: case ResetReaction: {
            arity(id == ResetReaction ? 1 : 2);
            const auto target = object();
            changeMembership(id, target, id == ResetReaction ? 0 : integer());
            break;
        }
        case GetGroupHostility: case SetGroupHostility: {
            arity(id == GetGroupHostility ? 2 : 3);
            const unsigned first = unsigned(integer()), second = unsigned(integer());
            if (id == SetGroupHostility) changeGroups(first, second, integer());
            else vm.StackPushInteger(groups().get(first, second));
            break;
        }
        case IsHostile: {
            arity(2);
            const auto first = object(), second = object();
            vm.StackPushInteger(hostile(first, second));
            break;
        }
        case GetObjectType: {
            arity(1);
            auto obj = object();
            vm.StackPushInteger(out.projectiles.count(obj) ? ScriptConst::OBJECT_TYPE_PROJECTILE :
                                actor(obj) ? ScriptConst::OBJECT_TYPE_CREATURE :
                                item(obj) ? ScriptConst::OBJECT_TYPE_ITEM :
                                bodyBagOwner(obj) != ~0u ? ScriptConst::OBJECT_TYPE_PLACEABLE :
                                obj == ~0u ? 0 : owner(obj).type);
            break;
        }
        case GetActive: arity(1); vm.StackPushInteger(activeObject(object())); break;
        case SetActive: {
            if (argc < 2 || argc > 4) invalid();
            const auto obj = object();
            const auto enabled = integer() != 0;
            const int animation = argc >= 3 ? integer() : 0;
            const int visual = argc >= 4 ? integer() : 0;
            if (!ccObject(obj) || activeObject(obj) == enabled) break;
            if (animation && !topAnimation(obj)) {
                if (out.activationAnimations.size() >= 1024) throw std::runtime_error("Activation animation limit");
                out.activationAnimations.push_back({obj,enabled,animation,visual});
                // Disable interaction immediately. PLAY_ANIMATION finishes
                // deactivation later, whereas enabling precedes PLAY + WAIT.
                if (!enabled) {
                    if (obj == context.owner.id && context.owner.type == ScriptConst::OBJECT_TYPE_PLACEABLE)
                        out.interactive = false;
                    else out.interactionChanges.emplace_back(obj,false);
                    break;
                }
            }
            // CCCreature::SetActive protects members of the active party.
            if (!enabled && std::any_of(activeParty().begin(),activeParty().end(),
                [=](const auto &member) { return member.id == obj; })) break;
            if (out.activeChanges.size() >= 1024) throw std::runtime_error("Activation limit");
            out.activeChanges.emplace_back(obj,enabled);
            break;
        }
        case GetArea: {
            arity(1);
            vm.StackPushObject(int(areaOf(object(),~0u)));
            break;
        }
        case GetModule: arity(0); vm.StackPushObject(int(context.module.id)); break;
        case GetGameMode:
            arity(0);
            vm.StackPushInteger(context.gameMode == ScriptConst::GM_FLYCAM
                                ? context.previousGameMode : context.gameMode);
            break;
        case SetDeathHint: {
            if (argc != 1 && argc != 2) invalid();
            const int row = integer();
            const int table = argc == 2 ? integer() : 0xcd;
            if (auto hint = worksheets().number(table,row,0x406341be)) out.deathHint = *hint;
            break;
        }
        case ShowDeathScreen: case SetGameMode: {
            arity(1);
            // The argument indicates capture. Both outcomes enter GM_DEAD
            // through the controller's ordinary non-base mode queue.
            int mode = integer();
            if (id == ShowDeathScreen) {
                out.capturedOnDeath = mode == 1;
                mode = ScriptConst::GM_DEAD;
            }
            if (mode < ScriptConst::GM_INVALID || mode > ScriptConst::GM_PARTYPICKER) invalid();
            if (mode == ScriptConst::GM_INVALID || mode == ScriptConst::GM_EXPLORE ||
                mode == ScriptConst::GM_COMBAT || mode == ScriptConst::GM_FIXED)
                out.requestedGameMode = mode;
            else {
                if (out.queuedGameModes.size() >= 64) throw std::runtime_error("Game mode request limit");
                out.queuedGameModes.push_back(mode);
            }
            break;
        }
        case OpenStore: {
            arity(1);
            const auto id = object();
            if (id == ~0u) break;
            bool store = false;
            if (auto *holder = context.holder(id)) store = holder->type == ScriptConst::OBJECT_TYPE_STORE;
            else if (context.lookupObject) {
                const auto *obj = context.lookupObject(id);
                store = obj && obj->type == ScriptConst::OBJECT_TYPE_STORE;
            } else throw UnsupportedScript("Missing store directory");
            if (store) {
                if (out.openStores.size() >= 64) throw std::runtime_error("Store request limit");
                out.openStores.push_back(id);
            }
            break;
        }
        case GetLocalInt: case GetLocalString: case GetLocalResource:
        case GetLocalObject: case GetLocalFloat: case SetLocalInt: case SetLocalString: case SetLocalFloat:
        case SetLocalObject: {
            arity(id == SetLocalInt || id == SetLocalString || id == SetLocalFloat || id == SetLocalObject ? 3 : 2);
            const auto target = object();
            auto name = key(text());
            const auto *table = target == ~0u ? nullptr : resolveOwner(target);
            if (!table) {
                // A queued inventory removal can outlive its item. With no
                // ScriptVariableTable, reads return the type's default and
                // writes consume the value without creating a new object.
                if (id == GetLocalInt) vm.StackPushInteger(0);
                if (id == GetLocalFloat) vm.StackPushFloat(0);
                if (id == GetLocalString) pushText("");
                if (id == GetLocalObject) vm.StackPushObject(-1);
                if (id == GetLocalResource) {
                    ECString empty;
                    vm.StackPushResource(&empty);
                }
                if (id == SetLocalInt) integer();
                if (id == SetLocalFloat) real();
                if (id == SetLocalString) text();
                if (id == SetLocalObject) object();
                break;
            }
            const auto &obj = *table;
            if (id == GetLocalInt) vm.StackPushInteger(localInt(obj.id, name));
            if (id == GetLocalString) pushText(localString(obj.id, name).c_str());
            if (id == GetLocalFloat) vm.StackPushFloat(localFloat(obj.id, name));
            if (id == GetLocalObject) vm.StackPushObject(int(localObject(obj.id,name)));
            if (id == GetLocalResource) {
                ECString resource(lookup(obj.locals.resources, name).c_str());
                vm.StackPushResource(&resource);
            }
            if (id == SetLocalInt) out.locals.push_back({obj.id, std::move(name), integer()});
            if (id == SetLocalFloat) out.reals.push_back({obj.id, std::move(name), real()});
            if (id == SetLocalString) out.strings.push_back({obj.id, std::move(name), text()});
            if (id == SetLocalObject) out.objectLocals.push_back({obj.id, std::move(name), object()});
            break;
        }
        case GetBaseType: arity(1); placeable(); vm.StackPushInteger(p.baseType); break;
        case GetAutoRemoveKey: arity(1); placeable(); vm.StackPushInteger(p.autoRemoveKey); break;
        case GetKeyRequired: arity(1); placeable(); vm.StackPushInteger(p.keyRequired); break;
        case GetKeyTag: arity(1); placeable(); pushText(p.keyName.c_str()); break;
        case GetPickLockLevel: arity(1); placeable(); vm.StackPushInteger(p.pickLock); break;
        case GetPlaceableAction: arity(1); placeable(); vm.StackPushInteger(out.action ? 0 : p.action); break;
        case GetPlaceablePopupText: {
            arity(1);
            const auto row = placeableFor(object());
            const auto *popup = row ? row->popup : nullptr;
            if (!popup || !popup->literal.empty()) pushText(popup ? popup->literal.c_str() : "");
            else {
                if (!context.localized) throw UnsupportedScript("Missing talk tables");
                pushText(context.localized(popup->ref).c_str());
            }
            break;
        }
        case GetPlaceableState: {
            arity(1);
            const auto target = object();
            const auto row = placeableFor(target);
            vm.StackPushInteger(row ? placeableState(target,*row) : -1);
            break;
        }
        case SetTrapDetected: {
            arity(2);
            const auto id=object();
            const int value=integer();
            if (placeableFor(id)) out.trapDetections[id]=value;
            break;
        }
        case SetPlaceableState: {
            arity(2);
            const auto target = object();
            const int value = integer();
            if (auto row = placeableFor(target)) setState(target,*row,value);
            break;
        }
        case SetInteractive: {
            arity(2);
            const auto obj = object();
            const bool enabled = integer() != 0;
            if (obj == ~0u) break;
            if (!actor(obj)) owner(obj);
            if (obj == context.owner.id && context.owner.type == ScriptConst::OBJECT_TYPE_PLACEABLE)
                out.interactive = enabled;
            else out.interactionChanges.emplace_back(obj, enabled);
            break;
        }
        case GetInteractive: {
            arity(1);
            const auto obj = object();
            bool enabled = false;
            if (obj == context.owner.id && context.owner.type == ScriptConst::OBJECT_TYPE_PLACEABLE)
                enabled = out.interactive.value_or(p.interactive);
            else if (obj != ~0u) {
                auto it = std::find_if(out.interactionChanges.rbegin(), out.interactionChanges.rend(),
                                       [obj](auto &op) { return op.first == obj; });
                if (it != out.interactionChanges.rend()) enabled = it->second;
                else if (context.interactive) enabled = context.interactive(obj);
                else throw UnsupportedScript("Missing object interaction state");
            }
            vm.StackPushInteger(enabled);
            break;
        }
        case IsPlot: {
            arity(1);
            const auto target = object();
            auto change = out.actorUpdates.find(target);
            if (target == ~0u) vm.StackPushInteger(0);
            else if (change != out.actorUpdates.end() && change->second.plot)
                vm.StackPushInteger(*change->second.plot);
            else if (target == context.owner.id && context.owner.type == ScriptConst::OBJECT_TYPE_PLACEABLE)
                vm.StackPushInteger(p.plot);
            else if (auto *entry = item(target)) vm.StackPushInteger(entry->plot);
            else if (auto *holder = context.holder(target); holder && holder->plotObject)
                vm.StackPushInteger(*holder->plotObject);
            else throw UnsupportedScript("Missing object plot status");
            break;
        }
        case SetActionResult:
            arity(4);
            placeable();
            actionResult();
            break;
        case GetPlotResRef: case GetPlotName: case GetPlotGuid: arity(1); plotInfo(id); break;
        case GetPlotReward: case GetPlotFlagName: arity(2); plotInfo(id); break;
        case DialogParameter: arity(0); vm.StackPushInteger(parameter); break;
        case DialogIsAmbient: arity(0); vm.StackPushInteger(ambient); break;
        case GetPartyPlotFlag: case SetPartyPlotFlag: {
            const int args = id == GetPartyPlotFlag ? 3 : 4;
            if (argc != args && argc != args+1) invalid();
            object(); // The active party owns its plot manager.
            const auto name = text();
            const int flag = integer();
            const bool value = id == SetPartyPlotFlag && integer();
            const bool run = argc > args && integer();
            if (id == GetPartyPlotFlag) vm.StackPushInteger(getFlag(name, flag, run, selfId));
            else setFlag(name, flag, value, run, selfId);
            break;
        }
        case AreaTransition: arity(2); transition(); break;
        case LoadCutscene: arity(6); loadCutscene(); break;
        case PreloadCharacterCreation: arity(0); out.preloadCharacterCreation = true; break;
        case StartCharacterCreation: {
            arity(3);
            const auto actor = object();
            const int mode = integer();
            const bool import = integer() != 0;
            if (mode == 0 && (context.startupCutsceneRequested ||
                (context.readSetting && context.readSetting("DebugOptions","SkipCharGen") == "1"))) break;
            if (!creature(actor)) break;
            if (mode == 1) {
                const auto level = levelState(actor);
                if (!level.autoLevel || *level.autoLevel)
                    throw UnsupportedScript("Automatic level-up requires a host");
            }
            if (out.characterCreation) throw UnsupportedScript("Concurrent character creation");
            out.characterCreation = CharacterCreation{actor,mode,import};
            break;
        }
        case SetPartyPicker: arity(1); out.partyPickerStatus = integer(); break;
        case ShowPartyPicker: arity(0); out.showPartyPicker = true; break;
        case RevealCurrentMap: {
            arity(0);
            const auto area = areaOf(controlledActor(),~0u);
            if (area != ~0u) out.revealArea = area;
            break;
        }
        case LinkAreaMinimaps:
            arity(2);
            out.minimapLinks.push_back({text(), text()});
            vm.StackPushInteger(1);
            break;
        case SetSharedStage: arity(2); out.stage = StageSelection{text(), text()}; break;
        case StartTravelling:
            if ((argc!=2 && argc!=3) || out.journey) invalid();
            out.journey = Journey{text(), text(), argc==3 ? object() : ~0u};
            break;
        case CompleteEncounter: arity(0); out.map.push_back({MapChange::Kind::completeEncounter}); break;
        case MapGui: arity(1); out.map.push_back({MapChange::Kind::gui, ~0u, ~0u, integer()}); break;
        case MapStatus:
            if (argc != 2 && argc != 3) invalid();
            out.map.push_back({MapChange::Kind::status, object(), ~0u, integer(), argc == 3 && integer()});
            break;
        case MapPlayer: arity(2); out.map.push_back({MapChange::Kind::player, object(), object()}); break;
        case MapPrimary: arity(1); out.map.push_back({MapChange::Kind::primary, object()}); break;
        case MapSecondary: arity(1); out.map.push_back({MapChange::Kind::secondary, object()}); break;
        case OpenWorldMap: arity(0); out.map.push_back({MapChange::Kind::open}); break;
        case CloseWorldMap: arity(0); out.map.push_back({MapChange::Kind::close}); break;
        case SetLoadHint:
            if (argc != 1 && argc != 2) invalid();
            out.hint = LoadHint{integer(), argc == 2 ? integer() : 0xce};
            break;
        case TableRows: case TableRowId:
            if (argc != (id == TableRowId ? 2 : 1) && argc != (id == TableRowId ? 3 : 2)) invalid();
            table(id, argc);
            break;
        case TableColumns: arity(1); vm.StackPushInteger(int(worksheets().columns(integer()))); break;
        case HashedTableInt: arity(3); cell(id, argc); break;
        case TableString: case TableResource: case TableFloat: case TableInt:
            if (argc != 3 && argc != 4) invalid();
            cell(id, argc);
            break;
        case ShowPopup:
            if (argc < 3 || argc > 5) invalid();
            popup(argc);
            break;
        case Random: arity(1); random(); break;
        case RandomFloat: {
            arity(0);
            const auto seed = out.floatSeed.value_or(context.floatSeed) * 0x343fdu + 0x269ec3u;
            out.floatSeed = seed;
            vm.StackPushFloat(float((seed >> 16) & 0x7fff) * (1.f / 32767.f));
            break;
        }
        // Diagnostics consume arguments but never write to disk or a service.
        case LogTrace: arity(3); integer(); text(); object(); break;
        case SendRunText: case SetLoadImage: case Warning:
            arity(1); text(); break; // ScriptCommand.cpp registers IgnoreString.
        case SendRunEvent:
            // The campaign command consumes its optional eighth string and
            // returns success without recording a world or database effect.
            if (argc != 7 && argc != 8) invalid();
            integer(); object(); object(); integer(); integer(); text(); text();
            if (argc == 8) text();
            break;
        default:
            if (!locations.execute(vm,context,out,id,argc) &&
                !actionCommands.execute(vm,context,out,locations,id,argc))
                throw UnsupportedScript("Unimplemented area script command " + std::to_string(id));
        }
        return Scripting::VMError::Success;
    }
};
} // namespace

void AreaEffects::applyLocals(unsigned object, Locals &target) const
{
    for (auto &op : locals) if (op.object == object) target.integers[op.name] = op.value;
    for (auto &op : strings) if (op.object == object) target.strings[op.name] = op.value;
    for (auto &op : reals) if (op.object == object) target.reals[op.name] = op.value;
    for (auto &op : objectLocals) if (op.object == object) target.objects[op.name] = op.value;
}

void Scripts::add(std::string name, std::vector<std::uint8_t> ncs)
{
    name = key(std::move(name));
    if (name.empty() || name.size() > 28 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")
        != std::string::npos) throw std::runtime_error("Invalid area script resource name");
    detail::checkAreaCode(ncs);
    if (!programs_.emplace(std::move(name), std::move(ncs)).second)
        throw std::runtime_error("Duplicate area script");
}
const std::vector<std::uint8_t> &Scripts::find(std::string name) const
{
    const auto it = programs_.find(key(std::move(name)));
    if (it == programs_.end()) throw std::runtime_error("Missing area script");
    return it->second;
}
AreaEffects Scripts::dispatch(const AreaContext &context, const AreaEvent &event) const
{
    return std::make_unique<Commands>(*this, context, event)->run();
}
AreaEffects Scripts::regenerate(const AreaContext &context,const std::vector<unsigned> &actors) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->regenerate(actors);
}
AreaEffects Scripts::releaseEffectPair(const AreaContext &context,unsigned partner,unsigned creator,int ability) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->releaseEffectPair(partner,creator,ability);
}
AreaEffects Scripts::conjuration(const AreaContext &context,int ability,int visual,int durationMs) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->conjuration(ability,visual,durationMs);
}
AreaEffects Scripts::interruptConjuration(const AreaContext &context,int ability) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->interruptConjuration(ability);
}
AreaEffects Scripts::deathblow(const AreaContext &context,unsigned target,int row,bool placement) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->deathblow(target,row,placement);
}
AreaEffects Scripts::expire(const AreaContext &context,const std::vector<EffectRemoval> &due) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->expire(due);
}
AreaEffects Scripts::standalone(const AreaContext &context, std::string name) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this,context,empty)->standalone(std::move(name));
}
AreaEffects Scripts::converse(const AreaContext &context, Conversation &state, const DialogTurn &turn) const
{
    AreaEvent empty;
    empty.type = -1;
    return std::make_unique<Commands>(*this, context, empty)->converse(state, turn);
}
} // namespace dao::vita::campaign
