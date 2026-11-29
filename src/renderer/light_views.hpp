// What each of a map's point and spot lights reaches: its light view, found on the CPU by flooding
// from the light's sector through the ordinary portals within its range.
#pragma once

#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/map.hpp>

#include <vector>

namespace wulfhilde::detail {

/// What one point or spot light reaches as a single unit: the sectors its light falls in.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init): it has no default, as its light has none
struct LightView {
    /// The light.
    LightId light;

    /// The sectors it reaches, in order of their IDs: its own, and each beyond the openings it
    /// floods through.
    std::vector<SectorId> sectors;
};

/// Finds a light's own light view.
///
/// The light floods from its sector through each opening of a wall whose front its point lies in
/// front of, and some of which lies within its range, into the sector beyond, and from there on in
/// the same way. Light travels straight, so it never comes back out through an opening it lies
/// behind. A transformed portal, or an opening into a sector that shares space with another, would
/// start a light view of its own there, so the light stops at it.
///
/// \param map The map.
/// \param id The light's ID, which the map issued.
[[nodiscard]] LightView flood_light(const Map& map, LightId id);

} // namespace wulfhilde::detail
