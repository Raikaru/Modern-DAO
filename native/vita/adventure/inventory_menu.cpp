#include "session.h"
#include "Game/ScriptConstants.h"

#include <utility>

namespace dao::vita::adventure {
namespace {
// Two shared lists precede the equipment pages in the party's saved order.
constexpr std::size_t backpack=0, plot=1, firstActor=2;

std::string slotName(unsigned slot)
{
    using namespace ScriptConst;
    switch (slot) {
    case INVENTORY_SLOT_MAIN: return "Main hand";
    case INVENTORY_SLOT_OFFHAND: return "Off hand";
    case INVENTORY_SLOT_RANGEDAMMO: return "Ammunition";
    case INVENTORY_SLOT_CHEST: return "Chest";
    case INVENTORY_SLOT_HEAD: return "Head";
    case INVENTORY_SLOT_BOOTS: return "Feet";
    case INVENTORY_SLOT_GLOVES: return "Hands";
    case INVENTORY_SLOT_CLOAK: return "Cloak";
    case INVENTORY_SLOT_RING1: return "First ring";
    case INVENTORY_SLOT_RING2: return "Second ring";
    case INVENTORY_SLOT_NECK: return "Neck";
    case INVENTORY_SLOT_BELT: return "Belt";
    case INVENTORY_SLOT_BITE: return "Bite";
    case INVENTORY_SLOT_SHALE_SHOULDERS: return "Shoulders";
    case INVENTORY_SLOT_SHALE_CHEST: return "Chest";
    case INVENTORY_SLOT_SHALE_RIGHTARM: return "Right arm";
    case INVENTORY_SLOT_SHALE_LEFTARM: return "Left arm";
    case INVENTORY_SLOT_DOG_WARPAINT: return "War paint";
    case INVENTORY_SLOT_DOG_COLLAR: return "Collar";
    default: return "Slot "+std::to_string(slot);
    }
}

std::string memberName(const campaign::Snapshot &party,std::size_t index)
{
    if (!index) return "Hero";
    const auto &name=party.party.at(index).tag;
    return name.empty() ? "Companion "+std::to_string(index) : name;
}

std::string wornAt(const campaign::WornItem &item,unsigned active)
{
    auto name=slotName(item.slot);
    if (item.slot<=ScriptConst::INVENTORY_SLOT_RANGEDAMMO && item.set<2) {
        name+="  /  Set "+std::to_string(item.set+1);
        if (item.set==active) name+="  /  Active";
    }
    return name;
}

std::string itemCount(std::size_t n)
{
    return std::to_string(n)+(n==1 ? " item" : " items");
}
} // namespace

std::string Session::itemName(const campaign::InventoryItem &item) const
{
    if (!item.nameOverride.empty()) return item.nameOverride;
    return label(item.nameId,item.resource.empty() ? "Unnamed item" : item.resource);
}

void Session::inventoryMenu(std::size_t selected)
{
    const auto &state=*inventory();
    const auto &bag=state.holders.at(state.party);
    std::string slots=std::to_string(bag.backpack.size());
    if (bag.capacity>0) slots+=" / "+std::to_string(bag.capacity);
    std::vector<ui::Panel::Choice> rows;
    rows.push_back({"Backpack",true,slots+" slots occupied"});
    rows.push_back({"Quest items",true,itemCount(bag.plot.size())});
    for (std::size_t i=0;i<files.party.party.size();++i) {
        const auto &owner=state.holders.at(files.party.party[i].id);
        rows.push_back({memberName(files.party,i),true,itemCount(owner.equipped.size())+" equipped"});
    }
    std::string heading="Inventory";
    if (const auto coins=balance(); coins && *coins>=0) {
        heading+="   "+std::to_string(*coins/10000)+"g "+std::to_string(*coins/100%100)+"s "+
                 std::to_string(*coins%100)+"c";
    }
    menu=Menu::inventoryIndex;
    panel.openList(heading,std::move(rows),selected);
}

void Session::itemList(std::size_t page,std::size_t selected)
{
    const auto &state=*inventory();
    std::string title;
    std::vector<ui::Panel::Choice> rows;
    choices.clear();
    auto append=[&](unsigned id,std::string source) {
        const auto &entry=state.items.at(id);
        auto name=itemName(entry);
        if (entry.quantity()>1) name+=" x"+std::to_string(entry.quantity());
        choices.push_back(id);
        rows.push_back({std::move(name),true,std::move(source)});
    };
    if (page<firstActor) {
        const auto &bag=state.holders.at(state.party);
        title=page==backpack ? "Backpack" : "Quest items";
        for (auto id : page==backpack ? bag.backpack : bag.plot) append(id,title);
    } else {
        const auto i=page-firstActor;
        title=memberName(files.party,i);
        const auto &owner=state.holders.at(files.party.party.at(i).id);
        for (const auto &entry : owner.equipped) append(entry.id,wornAt(entry,owner.activeSet));
    }
    if (rows.empty()) rows.push_back({"Empty",false,"No items here"});
    bagPage=page;
    menu=Menu::inventoryList;
    panel.openList(title,std::move(rows),selected);
}

void Session::itemDetails(std::size_t selected)
{
    const auto &state=*inventory();
    const auto &item=state.items.at(choices.at(selected));
    std::string text=itemName(item)+"\n\n";
    if (bagPage>=firstActor) {
        const auto i=bagPage-firstActor;
        const auto &owner=state.holders.at(files.party.party.at(i).id);
        text+=memberName(files.party,i)+"  /  "+wornAt(owner.equipped.at(selected),owner.activeSet);
    } else text+=bagPage==plot ? "Quest items" : "Backpack";
    text+="\nQuantity   "+std::to_string(item.quantity());
    if (item.damaged) text+="\nDamaged";
    if (item.plot) text+="\nQuest item";
    if (!item.droppable) text+="\nCannot be dropped";
    if (item.indestructible) text+="\nIndestructible";
    bagSelection=selected;
    menu=Menu::inventoryDetail;
    panel.openText("Item",text);
}
} // namespace dao::vita::adventure
