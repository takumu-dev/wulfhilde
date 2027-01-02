#include "surface_culling.hpp"

#include "portal_traversal.hpp"
#include "sector_geometry.hpp"
#include <wulfhilde/core/matrix4.hpp>
#include <wulfhilde/core/vector4.hpp>

#include <array>
#include <span>
#include <vector>

namespace wulfhilde::detail {

namespace {

// Whether any of the box that holds a surface lies within what a view sees through a window. It
// doesn't when every corner lies beyond one plane of those that bound it: the near plane, nearer
// than which depth passes 1, or one of the four through the eye and the window's edges.
bool in_sight(const Matrix4& view_projection, const SurfaceTriangles& surface,
              const ScreenWindow& window) {
    bool all_near = true;
    bool all_left = true;
    bool all_right = true;
    bool all_above = true;
    bool all_below = true;
    for (const auto x : std::array{surface.lowest.x, surface.highest.x}) {
        for (const auto y : std::array{surface.lowest.y, surface.highest.y}) {
            for (const auto z : std::array{surface.lowest.z, surface.highest.z}) {
                const auto corner = view_projection * Vector4{.x = x, .y = y, .z = z, .w = 1.0F};
                all_near = all_near && corner.z > corner.w;
                all_left = all_left && corner.x < window.min.x * corner.w;
                all_right = all_right && corner.x > window.max.x * corner.w;
                all_above = all_above && corner.y < window.min.y * corner.w;
                all_below = all_below && corner.y > window.max.y * corner.w;
            }
        }
    }
    return !(all_near || all_left || all_right || all_above || all_below);
}

} // namespace

std::vector<std::vector<Range>> surfaces_in_sight(const PortalTraversal& traversal,
                                                  std::span<const SurfaceTriangles> surfaces,
                                                  std::span<const Range> sectors) {
    std::vector<std::vector<Range>> seen(traversal.views.size());
    for (const auto& record : traversal.sectors) {
        const auto& view_projection = traversal.views.at(record.view).view_projection;
        const auto& range = sectors.subspan(record.sector.index(), 1).front();
        for (const auto& surface : surfaces.subspan(range.first, range.count)) {
            if (in_sight(view_projection, surface, record.window)) {
                seen.at(record.view).push_back(surface.vertices);
            }
        }
    }
    return seen;
}

} // namespace wulfhilde::detail
