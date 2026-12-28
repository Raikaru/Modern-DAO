// Generate only synthetic geometry. The GPU test receives rectangle coordinates,
// never the player's movies, the game executable or any decoder libraries.
#include "Port/Movie.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

int main()
{
    using namespace dao::port::movie;
    constexpr Size source{1280, 720};
    constexpr Size displays[] = {
        {640, 480}, {1024, 768}, {1280, 720}, {1280, 800}, {1366, 768},
        {1920, 1080}, {1920, 1200}, {2560, 1440}, {2560, 1600}, {3440, 1440},
        {3840, 2160}, {5120, 1440}, {7680, 4320}, {720, 1280}, {1237, 877}
    };
    std::puts("[");
    bool first = true;
    for (const auto display : displays)
    {
        for (int crop = 0; crop < 2; ++crop)
        {
            const auto p = layout(display, source, crop != 0);
            // Compute the far two edges exactly as the movie quad does.
            const float x1 = p.x + source.width * p.scaleX;
            const float y1 = p.y + source.height * p.scaleY;
            const double sx = static_cast<double>(display.width) / source.width;
            const double sy = static_cast<double>(display.height) / source.height;
            const double scale = crop ? std::max(sx, sy) : std::min(sx, sy);
            const double x0 = (display.width - scale * source.width) / 2;
            const double y0 = (display.height - scale * source.height) / 2;
            const auto close = [](double x, double y) { return std::abs(x - y) <= 0.001; };
            if (!close(p.x, x0) || !close(p.y, y0) ||
                !close(x1, display.width - x0) || !close(y1, display.height - y0))
            {
                std::fprintf(stderr, "Invalid movie rectangle for %u by %u, crop %d\n",
                             display.width, display.height, crop);
                return 1;
            }
            std::printf("%s[%u,%u,%u,%u,%d,%.9g,%.9g,%.9g,%.9g]", first ? "" : ",\n",
                        display.width, display.height, source.width, source.height,
                        crop, p.x, p.y, x1, y1);
            first = false;
        }
    }
    std::puts("\n]");
}
