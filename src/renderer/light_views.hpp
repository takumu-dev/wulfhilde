// What each of a map's point and spot lights reaches: its light views, found on the CPU by flooding
// from the light's sector through the portals within its range.
#pragma once

#include <wulfhilde/core/id.hpp>
#include <wulfhilde/core/plane.hpp>
#include <wulfhilde/core/rigid_transform.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/map.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace wulfhilde::detail {

/// The ID of one of the light views of a map's lights: its index among them.
using LightViewId = Id<struct LightViewTag>;

/// What one point or spot light reaches as a single unit: the sectors its light falls in, either
/// from where it is, or beyond a portal that its light comes through. Beyond a transformed one, it
/// shines as a virtual light: its image under the portal transform.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init): it has no default, as its light has none
struct LightView {
    /// The light.
    LightId light;

    /// From the coordinates of the light's own sector into those of the sectors it reaches here.
    RigidTransform from_light{};

    /// The plane of the portal it starts at, facing beyond it, where its light falls: nothing for
    /// the light view that the light itself is in.
    std::optional<Plane> clip{};

    /// The corners of what its light comes through of the portal's opening, a convex polygon, in
    /// the coordinates of the sectors it reaches: none for the light view that the light itself is
    /// in.
    std::vector<Vector3> opening{};

    /// How many places before it among the light's light views the one it is nested in lies:
    /// nothing for the light view that the light itself is in.
    std::optional<std::size_t> places_after_parent{};

    /// The sectors it reaches, in order of their IDs: the one it starts in, and each beyond the
    /// openings it floods through.
    std::vector<SectorId> sectors{};
};

/// Finds a light's light views: the one that the light itself is in, and then those nested in it.
///
/// The light floods from its sector through each opening of a wall whose front its point lies in
/// front of, and some of which lies within its range, into the sector beyond, and from there on in
/// the same way. Light travels straight, so it never comes back out through an opening it lies
/// behind. Where a camera's view would start, at a transformed portal or an opening into a sector
/// that shares space with another, a light view of its own starts instead, which floods on from
/// there in the same way, from the light carried through the portal, through the openings that lie
/// beyond the portal's plane, if only in part. One nested in another starts only where the light
/// comes through both their openings.
///
/// \param map The map.
/// \param id The light's ID, which the map issued.
/// \param nested_limit How deep light views nest in the light's own at most: past it, the light
///                     stops.
[[nodiscard]] std::vector<LightView> flood_light(const Map& map, LightId id,
                                                 std::size_t nested_limit);

} // namespace wulfhilde::detail
