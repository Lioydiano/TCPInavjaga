#include "wall_breach.hpp"
#include <array>
#include <set>
#include <stack>


/** @brief Finds a breach in the wall and returns it
 * @note Uses DFS starting from wall
 * @param wall The coordinates to start the search from,
 *             assuming them to be free or to be freed
 * @param width The width of the field, typically WIDTH
 * @param tunnelUnit The width of a belt of walls, typically TUNNEL_UNIT
 * @param isOutOfBounds Function evaluating whether coordinates passed to it
 *                      are out of bounds
 * @param blocksBreach Function evaluating whether coordinates are occupied
 *                     by an entity that blocks the path of a breach, typically
 *                     a Wall or a Portal
 * @return The breach lower entry's coordinates, if any
 */
std::optional<sista::Coordinates> findWallBreach(
    sista::Coordinates wall, int width, int tunnelUnit,
    const std::function<bool(sista::Coordinates)>& isOutOfBounds,
    const std::function<bool(sista::Coordinates)>& blocksBreach
) {
    std::stack<sista::Coordinates> pending;
    static const std::array<sista::Coordinates, 4> directions = {
        sista::Coordinates{static_cast<unsigned short>(-1), 0},
        sista::Coordinates{0, static_cast<unsigned short>(-1)},
        sista::Coordinates{1, 0},
        sista::Coordinates{0, 1}
    };
    for (auto direction : directions)
        pending.push(wall + direction);

    std::set<sista::Coordinates> visited{wall};
    sista::Coordinates breach;
    bool foundBelow = false;
    bool foundAbove = false;

    while (!pending.empty() && !(foundBelow && foundAbove)) {
        auto coords = pending.top();
        pending.pop();
        if (isOutOfBounds(coords) || visited.count(coords)) continue;
        visited.insert(coords);
        if (blocksBreach(coords)) continue;

        if (coords.y % (tunnelUnit * 3) == 0) {
            foundBelow = true;
            breach = coords + directions[0];
        }
        if (coords.y % (tunnelUnit * 3) < tunnelUnit * 2) {
            foundAbove = true;
            continue;
        }
        // If the exploration goes out of the walls' belt...
        if (coords.x < tunnelUnit * 2
            && (coords.y / tunnelUnit / 3) % 2 == 0) continue;
        if (coords.x >= width - tunnelUnit * 2
            && (coords.y / tunnelUnit / 3) % 2 == 1) continue;

        for (auto direction : directions)
            pending.push(coords + direction);
    }

    if (foundBelow && foundAbove) return breach;
    return std::nullopt;
}
