// Host-only fixture builder. Search a private scene with the actual
// collision capsule, then replay quantized inputs through Session to check
// they work. No path, position or simulation state is copied into gameplay.
#include "engagement.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <queue>
#include <utility>

namespace dao::vita::adventure::engagement {
namespace {
class Sink final : public Renderer {
public:
    void upload(const Upload &) override {}
    void resize(unsigned,unsigned) override {}
    gfx::Usage usage() const override { return {}; }
    gfx::Timing render(const Frame &,gfx::Image *) override { return {}; }
};

struct Node {
    float priority,cost;
    int x,y,parent;
    Vec3 feet;
    bool operator<(const Node &other) const { return priority>other.priority; }
};

std::deque<Vec3> route(const Scene &scene,Vec3 target)
{
    const auto &h=scene.pack().header;
    const auto capsule=port::physics::creatureCapsule(h.height,h.radius,true);
    const auto &world=scene.physics();
    const auto origin=world.feet();
    constexpr float cell=.6f;
    auto estimate=[&](Vec3 p) { return std::hypot(target.x-p.x,target.y-p.y); };
    std::map<std::pair<int,int>,float> costs;
    std::priority_queue<Node> queue;
    std::vector<Node> visited;
    queue.push({estimate(origin),0,0,0,-1,origin});
    costs[{0,0}]=0;
    int best=-1;
    // Weighted A* is only a guide for the recording. A route may finish
    // short of the target once the real controller has line of sight.
    while (!queue.empty() && visited.size()<12000) {
        const auto n=queue.top();
        queue.pop();
        if (costs.at({n.x,n.y})<n.cost) continue;
        const int parent=int(visited.size());
        visited.push_back(n);
        if (best<0 || estimate(n.feet)<estimate(visited[best].feet)) best=parent;
        if (estimate(n.feet)<2.f) break;
        for (int i=-1;i<=1;++i) for (int j=-1;j<=1;++j) {
            if (!i && !j) continue;
            const int x=n.x+i,y=n.y+j;
            const auto key=std::make_pair(x,y);
            const float cost=n.cost+cell*(i && j ? 1.4142f : 1.f);
            if (auto it=costs.find(key);it!=costs.end() && it->second<=cost) continue;
            const float dx=origin.x+x*cell-n.feet.x,dy=origin.y+y*cell-n.feet.y;
            auto point=n.feet;
            bool ok=true;
            for (int k=0;k<3;++k) {
                const auto step=world.stepFrom(point,capsule,dx/3.f,dy/3.f);
                if (!step.accepted) { ok=false; break; }
                point=step.feet;
            }
            if (!ok || std::hypot(point.x-origin.x-x*cell,point.y-origin.y-y*cell)>.08f) continue;
            costs[key]=cost;
            queue.push({cost+1.23f*estimate(point),cost,x,y,parent,point});
        }
    }
    std::deque<Vec3> path;
    for (int k=best;k>0;k=visited[k].parent) path.push_front(visited[k].feet);
    return path;
}

void record(const std::string &folder,const std::string &output)
{
    if (std::filesystem::exists(output)) throw std::runtime_error("Refusing to overwrite fixture");
    Sink sink;
    Session game(Files::read(folder,8u<<20));
    if (!game.finish(sink)) throw std::runtime_error("Cannot start scene");
    const auto initial=game.opponents();
    if (initial.empty()) throw std::runtime_error("No opponents in the scene");
    const auto index=initial.front().index;
    const auto target=game.speakerPosition(index);
    if (!target) throw std::runtime_error("Opponent unavailable");
    auto path=initial.front().visible ? std::deque<Vec3>{} : route(game.scene(),*target);
    std::vector<Stick> inputs;
    unsigned row=~0u;
    for (unsigned tick=0;tick<=1800;++tick) {
        requireActive(game);
        const auto choices=game.opponents();
        const auto found=std::find_if(choices.begin(),choices.end(),[&](const auto &t){ return t.index==index; });
        if (found==choices.end()) throw std::runtime_error("Opponent disappeared");
        if (found->visible) {
            row=unsigned(found-choices.begin());
            select(game,row);
            break;
        }
        const auto p=game.scene().physics().feet();
        while (!path.empty() && std::hypot(p.x-path.front().x,p.y-path.front().y)<.21f) path.pop_front();
        const auto goal=path.empty() ? *target : path.front();
        const auto angle=std::atan2(goal.x-p.x,goal.y-p.y)-game.scene().heading();
        const Stick stick{std::int16_t(std::lround(1000*std::sin(angle))),
                          std::int16_t(std::lround(1000*std::cos(angle)))};
        inputs.push_back(stick);
        game.tick(stick.input());
    }
    if (row==~0u) throw std::runtime_error("Could not walk to an encounter");
    for (unsigned i=0;i<900;++i) {
        game.tick({});
        requireActive(game);
    }
    const auto &p=game.stats();
    if (p.impacts<=p.npcImpacts || !p.npcAttacks || !p.npcImpacts ||
        !p.npcMoves || !p.healthDrops || p.ordersDeferred)
        throw std::runtime_error("Encounter did not exercise two-sided combat");
    std::ofstream out(output,std::ios::binary);
    out<<"DAO-ENGAGEMENT-1 "<<row<<'\n';
    for (const auto &s : inputs) out<<s.right<<' '<<s.forward<<'\n';
    out.close();
    if (!out) throw std::runtime_error("Cannot write fixture");
    std::printf("inputs=%zu row=%u shots=%u npc_moves=%u npc_attacks=%u impacts=%u npc_impacts=%u "
                "hp_drops=%u hp_lost=%.4f scripts=%u events=%u random=%u errors=%u deferred=%u\n",
        inputs.size(),row,p.shots,p.npcMoves,p.npcAttacks,p.impacts,p.npcImpacts,p.healthDrops,p.healthLost,
        p.instructions,p.actorEvents,p.randomWords,p.eventErrors,p.ordersDeferred);
}
} // namespace
} // namespace dao::vita::adventure::engagement

int main(int argc,char **argv) try
{
    if (argc!=3) throw std::runtime_error("Usage: dao_record_encounter CAMPAIGN OUTPUT");
    dao::vita::adventure::engagement::record(argv[1],argv[2]);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
