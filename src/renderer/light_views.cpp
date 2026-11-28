#include "light_views.hpp"

#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/light.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/opening.hpp>
#include <wulfhilde/world/wall.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace wulfhilde::detail {

namespace {

// How far a point lies from a wall's opening: the part of the wall between the opening's bottom
// and top.
float distance_to_opening(const Wall& wall, const Opening& opening, const Vector3& point) {
    const auto along = wall.end - wall.start;
    const Vector2 plan{.x = point.x, .y = point.y};
    const auto at = std::clamp(dot(plan - wall.start, along) / dot(along, along), 0.0F, 1.0F);
    const auto nearest = wall.start + (along * at);
    return length(Vector3{
        .x = point.x - nearest.x,
        .y = point.y - nearest.y,
        .z = point.z - std::clamp(point.z, opening.bottom, opening.top),
    });
}

} // namespace

LightView flood_light(const Map& map, LightId id) {
    const auto& light = map.light(id);
    const auto& point = light.location.point;
    std::vector<bool> reached(map.sectors().size(), false);
    reached.at(light.location.sector.index()) = true;
    std::vector<SectorId> sectors{light.location.sector};
    for (std::size_t next = 0; next < sectors.size(); ++next) {
        for (const auto& loop : map.sector(sectors.at(next)).loops) {
            for (const auto wall_id : loop) {
                const auto& wall = map.wall(wall_id);
                const auto opening = map.opening(wall_id);
                if (!wall.link || !opening || opening->top <= opening->bottom) {
                    continue;
                }
                const auto far = map.wall(wall.link->wall).sector;
                // The wall faces its sector, to its left.
                const auto in_front = perp_dot(wall.end - wall.start,
                                               Vector2{.x = point.x, .y = point.y} - wall.start);
                if (reached.at(far.index()) || !map.overlapping(far).empty() || in_front <= 0.0F ||
                    distance_to_opening(wall, *opening, point) >= light.range) {
                    continue;
                }
                reached.at(far.index()) = true;
                sectors.push_back(far);
            }
        }
    }
    std::ranges::sort(sectors);
    return {.light = id, .sectors = std::move(sectors)};
}

} // namespace wulfhilde::detail
