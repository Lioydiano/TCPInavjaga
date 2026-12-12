#include "entity.hpp"
#include <random>
#include <memory>
#include <stdint.h>
#pragma once

class Wall : public Entity {
public:
    static sista::ANSISettings wallStyle;
    static std::vector<std::shared_ptr<Wall>> walls;
    static std::vector<std::shared_ptr<Wall>>* entities;
    static std::bernoulli_distribution wearing;
    int16_t strength;

    Wall(sista::Coordinates, int16_t);
    void remove() override;

    bool takeHit();
};
