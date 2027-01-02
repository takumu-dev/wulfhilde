#include "portal_openings.hpp"

#include <wulfhilde/core/assertion.hpp>
#include <wulfhilde/core/plane.hpp>
#include <wulfhilde/core/rigid_transform.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/wall.hpp>

namespace wulfhilde::detail {

bool starts_view(const Map& map, const Wall& wall) {
    WULFHILDE_DEBUG_ASSERT(wall.link.has_value(), "the wall is a side of a portal");
    return wall.link->transform != RigidTransform::identity() ||
           !map.overlapping(map.wall(wall.link->wall).sector).empty();
}

Plane plane_beyond(const Wall& wall) {
    constexpr float margin = 0.001F;
    const auto along = normalize(wall.end - wall.start);
    const Vector3 normal{.x = along.y, .y = -along.x};
    return {
        .normal = normal,
        .distance = dot(normal, Vector3{.x = wall.start.x, .y = wall.start.y}) - margin,
    };
}

} // namespace wulfhilde::detail
