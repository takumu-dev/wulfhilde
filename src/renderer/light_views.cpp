#include "light_views.hpp"

#include "portal_openings.hpp"
#include <wulfhilde/core/plane.hpp>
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
#include <optional>
#include <ranges>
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

// A polygon in a map's coordinates.
using Polygon = std::vector<Vector3>;

// The area of a convex polygon, in square metres.
float area_of(const Polygon& polygon) {
    Vector3 doubled;
    for (std::size_t corner = 2; corner < polygon.size(); ++corner) {
        doubled +=
            cross(polygon.at(corner - 1) - polygon.front(), polygon.at(corner) - polygon.front());
    }
    return length(doubled) / 2.0F;
}

// What a light view's light comes through of an opening that lies beyond the one it starts at: the
// part that straight lines from the light reach through both, given where the light is.
Polygon reached_through(const LightView& view, const Vector3& point, Polygon opening) {
    if (!view.clip) {
        return opening;
    }
    opening = clip(opening, [&](const Vector3& p) { return signed_distance(*view.clip, p); });
    // The light and each edge of the view's opening span a plane that bounds its light, whose
    // inside is where the rest of the opening lies.
    Vector3 middle;
    for (const auto& corner : view.opening) {
        middle += corner / static_cast<float>(view.opening.size());
    }
    auto from = view.opening.back();
    for (const auto& to : view.opening) {
        const auto across = cross(from - point, to - point);
        const auto inward = dot(across, middle - point) < 0.0F ? -across : across;
        opening = clip(opening, [&](const Vector3& p) { return dot(inward, p - point); });
        from = to;
    }
    return opening;
}

// Whether any light of a light view, given where the light is, goes out of a sector it reaches
// through the opening of one of the sector's walls.
bool goes_out_through(const LightView& view, const Vector3& point, float range, const Wall& wall,
                      std::span<const Vector3> opening) {
    // The wall faces its sector, to its left.
    const auto in_front =
        perp_dot(wall.end - wall.start, Vector2{.x = point.x, .y = point.y} - wall.start);
    if (opening.empty() || in_front <= 0.0F || distance_to_opening(wall, opening, point) >= range) {
        return false;
    }
    // The light has come through the portal that the light view starts at, so it never reaches what
    // lies before that portal's plane.
    return !view.clip || reaches_beyond(*view.clip, opening);
}

// A light view to flood, with the wall of its first sector that the light comes in by, which leads
// back into the light view it is nested in, or nothing for the one that the light itself is in.
struct LightViewStart {
    LightView view;
    std::optional<WallId> entrance{};
    std::size_t depth = 0;
};

// Floods a light view from its first sector, and returns where those nested in it start.
std::vector<LightViewStart> flood(const Map& map, const Light& light, LightViewStart& start) {
    // Less light than comes through a square millimetre isn't worth a light view.
    constexpr float least_area = 1e-6F;
    auto& sectors = start.view.sectors;
    const auto point = transform_point(start.view.from_light, light.location.point);
    std::vector<LightViewStart> nested;
    std::vector<bool> reached(map.sectors().size(), false);
    reached.at(sectors.front().index()) = true;
    for (std::size_t next = 0; next < sectors.size(); ++next) {
        for (const auto wall_id : map.sector(sectors.at(next)).loops | std::views::join) {
            const auto& wall = map.wall(wall_id);
            if (!wall.link || wall_id == start.entrance) {
                continue;
            }
            const auto opening = map.face(wall_id).opening;
            if (!goes_out_through(start.view, point, light.range, wall, opening)) {
                continue;
            }
            const auto beyond = map.wall(wall.link->wall).sector;
            if (!starts_view(map, wall)) {
                if (!reached.at(beyond.index())) {
                    reached.at(beyond.index()) = true;
                    sectors.push_back(beyond);
                }
                continue;
            }
            auto through = reached_through(start.view, point, opening);
            if (area_of(through) < least_area) {
                continue;
            }
            const auto& carry = wall.link->transform;
            for (auto& corner : through) {
                corner = transform_point(carry, corner);
            }
            nested.push_back({
                .view =
                    {
                        .light = start.view.light,
                        .from_light = carry * start.view.from_light,
                        .clip = transform(carry, plane_beyond(wall)),
                        .opening = std::move(through),
                        .sectors = {beyond},
                    },
                .entrance = wall.link->wall,
                .depth = start.depth + 1,
            });
        }
    }
    std::ranges::sort(sectors);
    return nested;
}

} // namespace

std::vector<LightView> flood_light(const Map& map, LightId id, std::size_t nested_limit) {
    const auto& light = map.light(id);
    std::vector<LightView> views;
    std::vector<LightViewStart> starts;
    starts.push_back({.view = {.light = id, .sectors = {light.location.sector}}});
    for (std::size_t next = 0; next < starts.size(); ++next) {
        auto start = std::move(starts.at(next));
        auto nested = flood(map, light, start);
        if (start.depth < nested_limit) {
            for (auto& child : nested) {
                child.view.places_after_parent = starts.size() - next;
                starts.push_back(std::move(child));
            }
        }
        views.push_back(std::move(start.view));
    }
    return views;
}

} // namespace wulfhilde::detail
