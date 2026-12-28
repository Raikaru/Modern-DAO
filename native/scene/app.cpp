#include "scene.h"
#include "physics/world.h"

#ifdef DAO_SDL
#include <SDL.h>
#include <SDL_vulkan.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace {
using namespace dao;
using namespace std::chrono;
using Clock = steady_clock;
using glm::vec3;
using data::fs::path;

struct Options {
    path root, save, output;
    bool headless = false, compress = true, check = false, batch = true;
    unsigned width = 1280, height = 800, frames = 0;

    Options(int argc, char **argv)
    {
        if (argc < 3) throw std::runtime_error(
            "Usage: dao_scene INSTALLATION savegame.das [--headless] [--check] [--frames N] "
            "[--size W H] [--capture NEW.ppm] [--rgba] [--no-batch]");
        root = argv[1];
        save = argv[2];
        for (int i = 3; i < argc; ++i) {
            const std::string key = argv[i];
            if (key=="--headless") headless = true;
            else if (key=="--check") check = true;
            else if (key=="--no-batch") batch = false;
            else if (key=="--rgba") compress = false;
            else if (key=="--frames" && i+1<argc) frames = std::stoul(argv[++i]);
            else if (key=="--capture" && i+1<argc) output = argv[++i];
            else if (key=="--size" && i+2<argc) {
                width = std::stoul(argv[++i]);
                height = std::stoul(argv[++i]);
            } else throw std::runtime_error("Unknown or incomplete argument "+key);
        }
#ifndef DAO_SDL
        headless = true;
#endif
        if (!width || !height || width>8192 || height>8192 || frames>1000000)
            throw std::runtime_error("Invalid size or frame count");
        if (check) frames = std::max(frames, 12u);
        if (headless && !frames) frames = 1;
        if (!frames && !output.empty()) throw std::runtime_error("Use --headless or --frames to capture");
    }
};

// This scene test never modifies a save or profile. Captures require an
// explicit destination, opened exclusively even when the path is a symlink.
void capture(const path &dest, const gfx::Image &image)
{
    auto close = [](FILE *stream) { std::fclose(stream); };
    std::unique_ptr<FILE,decltype(close)> file(std::fopen(dest.c_str(),"wbx"), close);
    if (!file) throw std::runtime_error("Capture needs a new writable path");
    std::fprintf(file.get(), "P6\n%u %u\n255\n", image.width, image.height);
    std::vector<uint8_t> row(3*image.width);
    for (unsigned y = 0; y < image.height; ++y) {
        for (unsigned x = 0; x < image.width; ++x)
            std::copy_n(&image.rgba[4*(y*image.width+x)], 3, &row[3*x]);
        if (std::fwrite(row.data(), 1, row.size(), file.get()) != row.size())
            throw std::runtime_error("Short capture write");
    }
    if (std::fclose(file.release())) throw std::runtime_error("Failed to flush capture");
}

struct Walk {
    const data::Party initial;
    data::Party party;
    collision::World world;
    float pitch = -.12f;
    unsigned steps = 0, hits = 0;
    double travelled = 0;

    Walk(const data::Installation &game, const path &save)
        : initial(data::readParty(game,save)), party(initial), world(data::readCollision(game,party.layout)) {}
    data::Character &active() { return party.characters.at(party.selected); }
    void reset() { party = initial; pitch = -.12f; }
    void select(size_t slot)
    {
        if (slot < party.characters.size()) party.selected = slot;
    }
    void next() { select((party.selected+1) % party.characters.size()); }

    vec3 eye()
    {
        const auto &c = active();
        return {c.feet.x, c.feet.y, c.feet.z + .93f*c.height};
    }
    vec3 direction()
    {
        const float yaw = active().yaw;
        return {-std::sin(yaw)*std::cos(pitch), std::cos(yaw)*std::cos(pitch), std::sin(pitch)};
    }
    void turn(float x, float y)
    {
        active().yaw = std::remainder(active().yaw+x, 6.2831853f);
        pitch = std::clamp(pitch+y, -1.45f, 1.45f);
    }
    void move(float forward, float right, float distance)
    {
        auto &c = active();
        const auto capsule = port::physics::creatureCapsule(c.height,c.radius,true);
        const float length = std::hypot(forward,right);
        if (!length || !distance) return;
        const float dx = (right*std::cos(c.yaw) - forward*std::sin(c.yaw)) / length;
        const float dy = (forward*std::cos(c.yaw) + right*std::sin(c.yaw)) / length;
        const int slices = std::max(1, int(std::ceil(distance / .0625f)));
        for (int i = 0; i < slices; ++i) {
            auto pos = c.feet;
            pos.z += capsule.centerAboveFeet;
            const auto result = world.move(capsule,pos,dx*distance/slices,dy*distance/slices);
            ++steps;
            hits += result.side;
            // Keep the player on supported ground. There is no jumping,
            // falling state or module transition in the scene test.
            if (!result.ground || result.ceiling || std::abs(result.center.z-pos.z) > 1) break;
            travelled += std::hypot(result.center.x-pos.x,result.center.y-pos.y);
            c.feet = result.center;
            c.feet.z -= capsule.centerAboveFeet;
        }
    }
};

struct Display {
    SDL_Window *window = nullptr;
    explicit Display(const Options &options)
    {
#ifdef DAO_SDL
        if (!options.headless) {
            if (SDL_Init(SDL_INIT_VIDEO) < 0) throw std::runtime_error(SDL_GetError());
            window = SDL_CreateWindow("Modern DAO | Native scene", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                      int(options.width), int(options.height),
                                      SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_ALLOW_HIGHDPI);
            if (!window) {
                std::string why = SDL_GetError();
                SDL_Quit();
                throw std::runtime_error(why);
            }
        }
#else
        (void)options;
#endif
    }
    ~Display()
    {
#ifdef DAO_SDL
        if (window) { SDL_DestroyWindow(window); SDL_Quit(); }
#endif
    }
#ifdef DAO_SDL
    bool events(Walk &walk, float dt, bool &resize)
    {
        SDL_Event e{};
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return false;
            if (e.type == SDL_WINDOWEVENT) {
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) resize = true;
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) SDL_SetRelativeMouseMode(SDL_FALSE);
            }
            if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) &&
                e.button.button == SDL_BUTTON_RIGHT)
                SDL_SetRelativeMouseMode(e.type==SDL_MOUSEBUTTONDOWN ? SDL_TRUE : SDL_FALSE);
            if (e.type == SDL_MOUSEMOTION && SDL_GetRelativeMouseMode())
                walk.turn(-e.motion.xrel*.003f, -e.motion.yrel*.003f);
            if (e.type != SDL_KEYDOWN || e.key.repeat) continue;
            const auto key = e.key.keysym.sym;
            if (key == SDLK_ESCAPE) return false;
            if (key == SDLK_r) walk.reset();
            if (key == SDLK_TAB) walk.next();
            if (key>=SDLK_F1 && key<=SDLK_F4) walk.select(size_t(key-SDLK_F1));
        }
        if (SDL_GetKeyboardFocus() != window) return true;
        const auto *keys = SDL_GetKeyboardState(nullptr);
        walk.turn(1.7f*dt*(keys[SDL_SCANCODE_LEFT]-keys[SDL_SCANCODE_RIGHT]),
                  1.3f*dt*(keys[SDL_SCANCODE_UP]-keys[SDL_SCANCODE_DOWN]));
        walk.move(keys[SDL_SCANCODE_W]-keys[SDL_SCANCODE_S],keys[SDL_SCANCODE_D]-keys[SDL_SCANCODE_A],
                  dt*(keys[SDL_SCANCODE_LSHIFT] ? 5.5f : 2.8f));
        return true;
    }
#endif
};

struct Profile {
    std::vector<double> frame, gpu;
    gfx::Timing last;
    unsigned long long draws = 0, triangles = 0;
    void consume(const std::vector<gfx::Timing> &samples)
    {
        for (const auto &t : samples) {
            if (t.serial > last.serial) last = t;
            draws += t.draws;
            triangles += t.triangles;
            if (t.gpuMs >= 0) gpu.push_back(t.gpuMs);
        }
    }

    void print()
    {
        if (frame.empty()) return;
        const size_t n = frame.size();
        std::sort(frame.begin(),frame.end());
        std::sort(gpu.begin(),gpu.end());
        const auto low = [&](size_t k) {
            const auto start = frame.end()-std::ptrdiff_t(k);
            return 1000.*k / std::accumulate(start,frame.end(),0.);
        };
        std::cout << "frames=" << n << " mean_draws=" << draws/n << " mean_triangles=" << triangles/n
                  << " loop_p50_ms=" << frame[n/2] << " loop_p95_ms=" << frame[95*n/100];
        if (!gpu.empty()) std::cout << " gpu_p50_ms=" << gpu[gpu.size()/2];
        if (n >= 100) std::cout << " loop_low_1pct=" << low(n/100);
        if (n >= 1000) std::cout << " loop_low_0.1pct=" << low(n/1000);
        std::cout << std::endl;
        frame.clear();
        gpu.clear();
        draws = triangles = 0;
    }
};

bool varied(const gfx::Image &image)
{
    int min = 255, max = 0;
    for (size_t i = 0; i < image.rgba.size(); i += 4) {
        min = std::min(min, int(image.rgba[i+1]));
        max = std::max(max, int(image.rgba[i+1]));
    }
    return max-min > 8;
}

int run(const Options &options)
{
    Display display(options);
    auto width = options.width, height = options.height;
    gfx::Renderer renderer(width,height,display.window);
    std::cout << "adapter=" << renderer.deviceName() << " hardware=" << renderer.hardware() << std::endl;
    const data::Installation game(options.root);
    Walk walk(game, options.save);
    auto level = scene::load(game, walk.party.layout, options.compress && renderer.supportsBC());
    std::cout << "rooms=" << level.rooms << " models=" << level.models << " trees=" << level.trees
              << " skipped=" << level.skipped << " objects=" << level.objects.size()
              << " textures=" << level.geometry.textures.size() << " vertices=" << level.geometry.vertices.size()
              << " party=" << walk.party.characters.size() << std::endl;
    renderer.upload(level.geometry);
    level.geometry = {}; // Retain only the renderer's copies after staging.
    const auto usage = renderer.usage();
    std::cout << "geometry_bytes=" << usage.geometryBytes << " texture_bytes=" << usage.textureBytes
              << " bc_textures=" << usage.compressedTextures << " mip_levels=" << usage.mipLevels
              << " target_bytes=" << usage.targetBytes << " pipeline_ms=" << usage.pipelineMs << std::endl;
    Profile profile;
    [[maybe_unused]] bool resize = false;
    auto last = Clock::now();
    unsigned shown = 0;
    std::vector<uint8_t> initial;
    while (!options.frames || shown < options.frames) {
        const auto now = Clock::now();
        const auto dt = std::min(.125f,duration<float>(now-last).count());
        last = now;
#ifdef DAO_SDL
        if (display.window) {
            if (!display.events(walk, dt, resize)) break;
            if (resize) {
                int w, h;
                SDL_Vulkan_GetDrawableSize(display.window,&w,&h);
                if (w<=0 || h<=0) { SDL_Delay(20); continue; }
                width = unsigned(w);
                height = unsigned(h);
                renderer.resize(width,height);
                resize = false;
            }
        }
#else
        (void)dt;
#endif
        const bool final = shown+1 == options.frames;
        if (options.check && shown) {
            if (final) walk.reset();
            else {
                if (shown==5) walk.next();
                walk.turn(.23f, 0);
                walk.move(1, .25f, .25f);
            }
        }
        auto frame = level.view(walk.eye(),walk.direction(),float(width)/height);
        frame.batch = options.batch;
        const bool read = (final && !options.output.empty()) || (options.check && (!shown || shown==4 || final));
        gfx::Image image{};
        if (!renderer.render(frame, read ? &image : nullptr)) {
            resize = true;
            continue;
        }
        if (options.check && read) {
            if (frame.draws.empty() || !varied(image)) throw std::runtime_error("Empty scene");
            if (!shown) initial = image.rgba;
            else if (!final && initial == image.rgba) throw std::runtime_error("View did not change");
            else if (final && initial != image.rgba) throw std::runtime_error("Reset view mismatch");
        }
        if (final && !options.output.empty()) capture(options.output,image);
        profile.consume(renderer.takeTimings(final));
        profile.frame.push_back(duration<double,std::milli>(Clock::now()-now).count());
        ++shown;
#ifdef DAO_SDL
        if (display.window && (shown==1 || shown%12 == 0)) {
            char title[192];
            std::snprintf(title,sizeof(title),
                "Modern DAO | Party %zu/%zu  |  %u draws  %.2f GPU ms  |  WASD  Arrows  Tab  R  Esc",
                walk.party.selected+1,walk.party.characters.size(),profile.last.draws,profile.last.gpuMs);
            SDL_SetWindowTitle(display.window,title);
        }
#endif
        if (profile.frame.size() >= 6000) profile.print();
    }
    profile.consume(renderer.takeTimings(true));
    profile.print();
    std::cout << "shown=" << shown << " moves=" << walk.steps << " side_hits=" << walk.hits
              << " travelled=" << walk.travelled << " selected_slot=" << walk.party.selected+1 << std::endl;
    if (options.check && (shown < options.frames || walk.travelled < .05 ||
                          walk.party.selected != walk.initial.selected))
        throw std::runtime_error("Incomplete movement check");
    return 0;
}
} // namespace

int main(int argc, char **argv) try
{
    return run(Options(argc,argv));
} catch (const std::exception &e) {
    std::cerr << "dao_scene: " << e.what() << '\n';
    return 1;
}
