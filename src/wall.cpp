#include "wall.hpp"
#include "constants.hpp"
#include "wall_breach.hpp"
#include <map>

extern std::map<int, std::vector<int>> breaches; // Central breaches, "holes"
extern std::shared_ptr<sista::SwappableField> field;

Wall::Wall(sista::Coordinates coordinates, short int strength) :
    Entity('#', coordinates, wallStyle, Type::WALL), strength(strength) {
    // ownership moved to creator via std::shared_ptr; do not push here
}
void Wall::remove() {
    [[maybe_unused]] auto keepAlive = Entity::keepAliveFrom(Wall::walls, this);
    field->erasePawn(this);
    Entity::removeOwner(Wall::walls, this);
}
/** @brief Process a single hit, worth 1hp
 * @note alters the global status "breaches"
 * @retval true when the wall was destroyed
 * @retval false when the wall was not destroyed
 */
bool Wall::takeHit() {
    if (--strength <= 0) {
        std::optional<sista::Coordinates> breach = findWallBreach(
            coordinates, WIDTH, TUNNEL_UNIT,
            [](sista::Coordinates coords) { return field->isOutOfBounds(coords); },
            [](sista::Coordinates coords) {
                if (!field->isOccupied(coords)) return false;
                auto entity = static_cast<Entity*>(field->getPawn(coords));
                return entity->type == Type::WALL || entity->type == Type::PORTAL;
            }
        );
        if (breach) {
            breaches[breach->y].push_back(breach->x);
        }
        this->remove();
        return true;
    }
    return false;
}

std::vector<std::shared_ptr<Wall>>* Wall::entities = &Wall::walls;
std::bernoulli_distribution Wall::wearing(WALL_WEARING_PROBABILITY);
sista::ANSISettings Wall::wallStyle = {
    RGB_ROCKS_FOREGROUND,
    RGB_ROCKS_BACKGROUND,
    sista::Attribute::BRIGHT
};
