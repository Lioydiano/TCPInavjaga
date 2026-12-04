#include "../../src/wall_breach.hpp"
#include <array>
#include <cassert>

int main() {
    const sista::Coordinates wall{3, 3};
    auto inBounds = [](sista::Coordinates coords) {
        return coords.y >= 6 || coords.x >= 6;
    };
    auto breach = findWallBreach(wall, 6, 1, inBounds, [](auto) { return false; });
    assert((breach == sista::Coordinates{2, 4}));
}
