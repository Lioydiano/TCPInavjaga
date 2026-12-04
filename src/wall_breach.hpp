#pragma once

#include <functional>
#include <optional>
#include <sista/coordinates.hpp>

std::optional<sista::Coordinates> findWallBreach(
    sista::Coordinates wall,
    int width,
    int tunnelUnit,
    const std::function<bool(sista::Coordinates)>& isOutOfBounds,
    const std::function<bool(sista::Coordinates)>& blocksBreach
);
