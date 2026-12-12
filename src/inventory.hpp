#pragma once

#include <stdint.h>

struct Inventory {
    int16_t clay;
    int16_t bullets;
    int16_t meat;

    void operator+=(const Inventory&);
    void operator-=(const Inventory&);

    inline bool containsAtLeast(const Inventory other) const {
        return clay >= other.clay && bullets >= other.bullets && meat >= other.meat;
    }
}; // The idea is that the inventory can be dropped (as CHEST) and picked up by the player
