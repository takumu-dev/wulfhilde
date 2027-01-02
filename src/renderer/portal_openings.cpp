#include "portal_openings.hpp"

#include <wulfhilde/core/assertion.hpp>
#include <wulfhilde/core/plane.hpp>
#include <wulfhilde/core/rigid_transform.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/wall.hpp>

#include <algorithm>
#include <limits>
#include <span>

namespace wulfhilde::detail {

namespace {

// How far before a portal's plane what starts there is clipped, in metres.
constexpr float margin = 0.001F;

} // namespace

bool starts_view(const Map& map, const Wall& wall) {
    WULFHILDE_DEBUG_ASSERT(wall.link.has_value(), "the wall is a side of a portal");
    return wall.link->transform != RigidTransform::identity() ||
           !map.overlapping(map.wall(wall.link->wall).sector).empty();
}

Plane plane_beyond(const Wall& wall) {
    const auto along = normalize(wall.end - wall.start);
    const Vector3 normal{.x = along.y, .y = -along.x};
    return {
        .normal = normal,
        .distance = dot(normal, Vector3{.x = wall.start.x, .y = wall.start.y}) - margin,
    };
}

bool reaches_beyond(const Plane& start, std::span<const Vector3> opening) {
    // A transform may carry the plane up to 2 mm off its match, and near the map's bounds rounding
    // adds as much again and more.
    constexpr float tolerance = 0.008F;
    float nearest = std::numeric_limits<float>::max();
    float farthest = std::numeric_limits<float>::lowest();
    for (const auto& corner : opening) {
        const auto beyond_portal = signed_distance(start, corner) - margin;
        nearest = std::min(nearest, beyond_portal);
        farthest = std::max(farthest, beyond_portal);
    }
    // An opening that lies along the plane may be the way out of a sector that is no deeper than
    // the tolerance.
    return farthest > tolerance || nearest > -tolerance;
}

} // namespace wulfhilde::detail
