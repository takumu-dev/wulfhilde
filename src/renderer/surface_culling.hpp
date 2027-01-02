// Which surfaces each of a frame's views draws: those of the sectors it sees that lie within what
// it sees of them.
#pragma once

#include "portal_traversal.hpp"
#include "sector_geometry.hpp"

#include <span>
#include <vector>

namespace wulfhilde::detail {

/// Finds the surfaces that each view of a frame sees, as runs of vertices to draw.
///
/// A surface is left out when the box that holds it lies wholly beyond one side of the window its
/// sector is seen through, or wholly nearer the eye than the near plane. One that stays may still
/// be out of sight, behind another or past a corner of the window.
///
/// \param traversal The frame's views, and the sectors seen in each.
/// \param surfaces The surfaces of the whole map.
/// \param sectors Each sector's surfaces among them, by the sector's ID.
/// \return The vertices of each surface in sight, view by view, in the order of the sectors seen in
///         the view and then of the sector's surfaces.
[[nodiscard]] std::vector<std::vector<Range>>
surfaces_in_sight(const PortalTraversal& traversal, std::span<const SurfaceTriangles> surfaces,
                  std::span<const Range> sectors);

} // namespace wulfhilde::detail
