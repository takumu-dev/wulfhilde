#include "light_views.hpp"

#include <wulfhilde/core/rigid_transform.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/light.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/wall.hpp>
#include <wulfhilde/world/wall_face.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace wulfhilde::detail {

namespace {

// How far a point lies from a wall's opening: a convex polygon in the wall's upright plane, which
// a point within it is as far from as from the plane, and any other point as far as from its
// nearest edge.
float distance_to_opening(const Wall& wall, std::span<const Vector3> opening,
                          const Vector3& point) {
    const auto along = normalize(wall.end - wall.start);
    // A point in the wall's plane, as its distance along the wall from its start and its height.
    const auto in_plane = [&](const Vector3& corner) {
        return Vector2{
            .x = dot(Vector2{.x = corner.x, .y = corner.y} - wall.start, along),
            .y = corner.z,
        };
    };
    const auto off_plane = perp_dot(along, Vector2{.x = point.x, .y = point.y} - wall.start);
    const auto seen = in_plane(point);
    auto nearest_squared = std::numeric_limits<float>::infinity();
    auto left_of_every_edge = true;
    auto right_of_every_edge = true;
    auto from = in_plane(opening.back());
    for (const auto& corner : opening) {
        const auto to = in_plane(corner);
        const auto edge = to - from;
        const auto side = perp_dot(edge, seen - from);
        left_of_every_edge = left_of_every_edge && side >= 0.0F;
        right_of_every_edge = right_of_every_edge && side <= 0.0F;
        const auto at = std::clamp(dot(seen - from, edge) / dot(edge, edge), 0.0F, 1.0F);
        nearest_squared = std::min(nearest_squared, length_squared(seen - (from + (edge * at))));
        from = to;
    }
    if (left_of_every_edge || right_of_every_edge) {
        nearest_squared = 0.0F;
    }
    return std::sqrt((off_plane * off_plane) + nearest_squared);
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
                const auto face = map.face(wall_id);
                if (!wall.link || face.opening.empty()) {
                    continue;
                }
                const auto far = map.wall(wall.link->wall).sector;
                // The wall faces its sector, to its left.
                const auto in_front = perp_dot(wall.end - wall.start,
                                               Vector2{.x = point.x, .y = point.y} - wall.start);
                // A transformed portal, or a sector that shares space with another, would start a
                // light view of its own.
                if (reached.at(far.index()) || wall.link->transform != RigidTransform::identity() ||
                    !map.overlapping(far).empty() || in_front <= 0.0F ||
                    distance_to_opening(wall, face.opening, point) >= light.range) {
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
