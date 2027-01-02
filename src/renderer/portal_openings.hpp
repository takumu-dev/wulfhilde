// What the walks through a map's portals share, the camera's and the lights' alike: where a view
// starts, the plane it starts at, and how polygons are cut.
#pragma once

#include <wulfhilde/core/plane.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/wall.hpp>

#include <span>
#include <vector>

namespace wulfhilde::detail {

/// A plane that every point lies beyond, for what starts at no portal.
inline constexpr Plane everything_beyond{.distance = -1.0F};

/// Whether a view, or a light view, starts beyond a wall's opening: one of a transformed portal,
/// whose far side lies in coordinates of its own, or one into a sector that shares space with
/// another, which depth can't tell apart from it.
///
/// \param map The map.
/// \param wall One of its walls that is a side of a portal.
[[nodiscard]] bool starts_view(const Map& map, const Wall& wall);

/// The plane of a wall that is a side of a portal, facing the sector beyond it, moved a millimetre
/// the other way so that rounding never clips what the sector beyond holds on the plane itself.
[[nodiscard]] Plane plane_beyond(const Wall& wall);

/// Whether any of an opening lies beyond the plane that a view, or a light view, starts at, so that
/// a straight line which has come through that plane may go on through the opening. One that lies
/// along the plane counts. One that comes up to it from before it doesn't, even where a portal's
/// tolerance or rounding carries it past the plane, by up to 8 mm.
///
/// \param start The plane, as `plane_beyond` gives it, in the coordinates of the opening.
/// \param opening The opening's corners.
[[nodiscard]] bool reaches_beyond(const Plane& start, std::span<const Vector3> opening);

/// Keeps the part of a convex polygon where a linear function of its points is 0 or more.
template <typename Point, typename Distance>
[[nodiscard]] std::vector<Point> clip(const std::vector<Point>& polygon, Distance distance) {
    std::vector<Point> kept;
    if (polygon.empty()) {
        return kept;
    }
    auto from = polygon.back();
    auto from_distance = distance(from);
    for (const auto& to : polygon) {
        const auto to_distance = distance(to);
        if ((from_distance >= 0.0F) != (to_distance >= 0.0F)) {
            kept.push_back(lerp(from, to, from_distance / (from_distance - to_distance)));
        }
        if (to_distance >= 0.0F) {
            kept.push_back(to);
        }
        from = to;
        from_distance = to_distance;
    }
    return kept;
}

} // namespace wulfhilde::detail
