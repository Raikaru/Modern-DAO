#include "play.h"
#include "checkpoint/identity.h"

#include <cstdio>
#include <filesystem>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
namespace cp=checkpoint;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}
struct Display final : Renderer {
    unsigned uploads{};
    void upload(const Upload &data) override
    {
        check(data.vertices && data.header.instances,"Missing scene data");
        ++uploads;
    }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

// The source is an untouched private, post-travel slot. All mutations
// below are written into a newly created test directory.
void exercise(const std::string &root,const std::string &source,unsigned slot,const std::string &out)
{
    check(std::filesystem::create_directories(out),"Use a fresh output directory");
    auto content=[&] { return Files::read(root,8u<<20); };
    cp::Store original(source),scratch(out);
    auto saved=original.load(slot,cp::identify(content(),Play::revision));
    auto image=original.arrival(slot,saved);
    const auto total=saved.journal.ticks();
    check(image && image->ticks && image->events && image->ticks<=total,"Missing arrival image");

    Display display;
    Play play(content(),out);
    auto restore=[&](const cp::Arrival *entry,unsigned skipped) {
        scratch.save(1,saved.journal,saved.finalStamp,entry);
        const auto before=display.uploads;
        play.load(1,display);
        check(cp::snapshot(play.game())==saved.finalStamp,"Restored state mismatch");
        check(play.lastLoadReplayedTicks()==total-skipped && play.cachedTicks()==skipped,
              "Unexpected number of skipped steps");
        check(display.uploads==before+1,"An unverified scene was uploaded");
        check(play.events()==saved.journal.events(),"Journal shortened");
    };
    restore(&*image,image->ticks);
    bool cancelled=false;
    const auto before=display.uploads;
    try {
        play.load(1,display,false,[&](unsigned done,unsigned) {
            if (done) {
                check(!cancelled,"Cancellation triggered a replay");
                cancelled=true;
                throw std::logic_error("Cancelled");
            }
        });
    } catch (const std::logic_error &) {}
    check(cancelled && before==display.uploads && cp::snapshot(play.game())==saved.finalStamp,
          "Cancelled load affected the live session");

    // Each bad image has a fresh valid file checksum. Reject the data on
    // its own merits and reconstruct from the unmodified journal instead.
    image->stamp^=1;
    restore(&*image,0);
    image->stamp^=1;
    image->data.pop_back();
    restore(&*image,0);
    restore(nullptr,0);
    std::printf("Equivalent fast and complete restores. Skipped %u of %u steps.\n",image->ticks,total);
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==5 && argv[3][0]>='0' && argv[3][0]<='7' && !argv[3][1],
          "Expected campaign, private slot directory, slot number and new test directory");
    exercise(argv[1],argv[2],unsigned(argv[3][0]-'0'),argv[4]);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
