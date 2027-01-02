// Which shadow maps an atlas holds, and where: a tile for each, kept from frame to frame until its
// place is needed for a light view that is wanted more.
#pragma once

#include "light_views.hpp"
#include <wulfhilde/renderer/extent.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace wulfhilde::detail {

/// How many faces a point light's shadow map has, which an atlas holds in as many layers, in tiles
/// at one place.
inline constexpr std::size_t cube_faces = 6;

/// How large a shadow map is: how many texels each side of a face is, and how many faces it has, 1
/// or `cube_faces`.
struct ShadowMapSize {
    std::size_t side = 0;
    std::size_t faces = 1;
};

/// How many bytes an atlas takes at least, whose largest shadow maps have a number of texels on a
/// side: one tile in each of its layers, at 4 bytes a texel.
[[nodiscard]] constexpr std::size_t smallest_shadow_atlas(std::size_t largest_side) noexcept {
    return cube_faces * largest_side * largest_side * 4;
}

/// Where a shadow map lies in an atlas: the texel its faces' tiles start at, and the layer of its
/// first face, with the others in the layers after it.
struct ShadowPlace {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t layer = 0;

    /// Compares two places exactly.
    bool operator==(const ShadowPlace&) const = default;
};

/// An atlas of `cube_faces` layers, divided among the shadow maps of the light views of a map's
/// lights.
///
/// Each light view that is wanted is noted as it is, and when the atlas is full, a shadow map takes
/// the place of those wanted least recently.
class ShadowAtlas {
  public:
    /// Divides an atlas of the largest size that fits in a number of bytes, at 4 bytes a texel,
    /// among shadow maps of two sides, each a power of two.
    ///
    /// \param budget How many bytes the atlas may take, at least `smallest_shadow_atlas` of the
    ///               larger of the sides.
    /// \param first_side How many texels a side of some of the maps is.
    /// \param second_side How many texels a side of the others is.
    ShadowAtlas(std::size_t budget, std::size_t first_side, std::size_t second_side);

    /// The size of each of its layers, in texels.
    [[nodiscard]] Extent extent() const noexcept { return extent_; }

    /// Empties it, for a number of light views.
    void reset(std::size_t view_count);

    /// Notes that a light view is wanted, more than every one noted before it.
    void want(LightViewId view);

    /// Where a light view's shadow map lies, if the atlas holds one.
    [[nodiscard]] std::optional<ShadowPlace> find(LightViewId view) const;

    /// Gives the shadow map of a light view without one a place, taking it from the maps there, if
    /// the light view is wanted more than each of theirs: an empty place where there is one, or
    /// else that of the maps whose light views were wanted least recently. Of empty places, it
    /// takes one where no larger map fits first.
    ///
    /// \return The place, or nothing if each place the map may take holds some of a map whose light
    ///         view is wanted more.
    [[nodiscard]] std::optional<ShadowPlace> place(LightViewId view, ShadowMapSize size);

  private:
    // A shadow map that the atlas holds.
    struct Held {
        ShadowPlace place;
        ShadowMapSize size;
    };

    // Whether a place lies where one of the larger maps fits.
    [[nodiscard]] bool fits_larger(const ShadowPlace& place) const;

    // How many texels a side of the larger maps is.
    std::size_t largest_side_;
    Extent extent_;
    // The shadow map of each light view, if the atlas holds it, by the light view's index.
    std::vector<std::optional<Held>> held_;
    // When each light view was last wanted, counted in those noted since the atlas was emptied: 0
    // for one never wanted.
    std::vector<std::uint64_t> wanted_;
    std::uint64_t noted_ = 0;
};

} // namespace wulfhilde::detail
