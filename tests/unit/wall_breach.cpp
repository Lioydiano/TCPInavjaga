#include "../../src/wall_breach.hpp"
#include <cassert>
#include <set>

using Coordinates = sista::Coordinates;

// Meaning the walls are at y [6,8] [15,17] [24,26]
const int kWidth = 18;
const int kHeight = 27;
const int kTunnelUnit = 3;

bool isOutsideBoard(Coordinates coords) {
    return coords.y >= kHeight || coords.x >= kWidth;
}

bool isWallBelt(Coordinates coords) {
    if (coords.y % (kTunnelUnit * 3) < kTunnelUnit * 2) return false;

    const bool evenBelt = (coords.y / (kTunnelUnit * 3)) % 2 == 0;
    return evenBelt ? coords.x >= kTunnelUnit * 2
                    : coords.x < kWidth - kTunnelUnit * 2;
}

void hitCompletingAThreeRowGapCreatesABreach() {
    // TUNNEL_UNIT=3. # is an intact wall, X is hit, and . is open.
    // The two gaps align; removing X connects the tunnels.
    //       x=8 9 10
    // y=5    . . .  upper tunnel
    //   6    # . #
    //   7    # X #  three-row wall belt
    //   8    # . #
    //   9    . . .  lower tunnel
    const Coordinates wall{7, 9};
    const std::set<Coordinates> gaps = {{6, 9}, {8, 9}};
    auto blocksBreach = [&gaps](Coordinates coords) {
        return isWallBelt(coords) && gaps.count(coords) == 0;
    };
    auto breach = findWallBreach(
        wall, kWidth, kTunnelUnit, isOutsideBoard, blocksBreach
    );

    assert(breach.has_value());
    assert(breach.value() == Coordinates(8, 9));
}

void isolatedHitDoesNotBreachAnIntactBelt() {
    // All cells around X remain walls, so the adjacent tunnels stay separate.
    //       x=8 9 10
    // y=6    # # #
    //   7    # X #
    //   8    # # #
    const Coordinates wall{7, 9};
    auto breach = findWallBreach(
        wall, kWidth, kTunnelUnit, isOutsideBoard, isWallBelt
    );

    assert(!breach.has_value());
}

void reachingOnlyTheLowerTunnelIsNotABreach() {
    // The lower gap is open, but the upper side of the belt remains sealed.
    // Reaching the lower tunnel alone must not count as connecting both sides.
    //      x=8 9 10
    // y=5    . . .  upper tunnel
    //   6    # # #
    //   7    # X #  three-row wall belt
    //   8    # . #
    //   9    . . .  lower tunnel
    const Coordinates wall{7, 9};
    const std::set<Coordinates> gaps = {{8, 9}};
    auto blocksBreach = [&gaps](Coordinates coords) {
        return isWallBelt(coords) && gaps.count(coords) == 0;
    };
    auto breach = findWallBreach(
        wall, kWidth, kTunnelUnit, isOutsideBoard, blocksBreach
    );

    assert(!breach.has_value());
}

void searchesAroundABlockedDirectExit() {
    // X is hit; O blocks the direct upper gap. Two nearby gaps still connect
    // around O through the belt.
    //      x=8 9 10
    // y=5    . . .
    //   6    . O #
    //   7    . X #
    //   8    # . #
    //   9    . . .
    const Coordinates wall{7, 9};
    const std::set<Coordinates> gaps = {{6, 8}, {7, 8}, {8, 9}};
    const std::set<Coordinates> extraBlocks = {{6, 9}};
    auto blocksBreach = [&gaps, &extraBlocks](Coordinates coords) {
        return (isWallBelt(coords) && gaps.count(coords) == 0)
            || extraBlocks.count(coords) != 0;
    };
    auto breach = findWallBreach(
        wall, kWidth, kTunnelUnit, isOutsideBoard, blocksBreach
    );

    assert(breach.has_value());
    assert(breach.value() == Coordinates(8, 9));
}

void ignoresOutOfBoundsCellsAtTheBoardCorner() {
    // At (0,0), up and left are outside the board; the remaining neighbors
    // are blocked. The search must not wrap around the unsigned coordinates.
    //      x=0 1
    // y=0    X #
    //   1    # .
    const Coordinates wall{0, 0};
    auto blocksBreach = [](Coordinates coords) {
        return coords == Coordinates{0, 1} || coords == Coordinates{1, 0};
    };
    auto breach = findWallBreach(
        wall, kWidth, kTunnelUnit, isOutsideBoard, blocksBreach
    );

    assert(!breach.has_value());
}

int main() {
    hitCompletingAThreeRowGapCreatesABreach();
    isolatedHitDoesNotBreachAnIntactBelt();
    reachingOnlyTheLowerTunnelIsNotABreach();
    searchesAroundABlockedDirectExit();
    ignoresOutOfBoundsCellsAtTheBoardCorner();
}
