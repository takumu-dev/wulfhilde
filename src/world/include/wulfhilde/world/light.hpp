/// \file
/// A point or spot light of a map, as the map holds it.

#pragma once

#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/color.hpp>
#include <wulfhilde/world/location.hpp>

#include <optional>
#include <string>

namespace wulfhilde {

/// The cone a spot light shines within: its axis, and how far from it the light reaches.
struct SpotCone {
    /// How far the axis turns left from +X, anticlockwise seen from above.
    Angle yaw{};

    /// How far the axis tilts up from the horizontal.
    Angle pitch{};

    /// The angle from the axis within which the light shines at its full level.
    Angle inner{};

    /// The angle from the axis beyond which the light gives none, wider than `inner`. The light
    /// fades between the two.
    Angle outer{};

    /// Compares two cones exactly.
    constexpr bool operator==(const SpotCone&) const noexcept = default;
};

/// A point or spot light of a map, placed as map content.
///
/// It shines from its location, through the portals of its sector into the sectors beyond, as far
/// as its range. Its light falls off as the inverse square of the distance, windowed so that it
/// reaches 0 at its range.
struct Light {
    /// Where it shines from: a point inside its sector.
    Location location;

    /// The luminous flux it gives out, in lumens. A spot light gives out the light of a point light
    /// of the same lumens within its cone.
    float lumens = 0.0F;

    /// How far its light reaches, in metres.
    float range = 0.0F;

    /// Its colour in linear Rec.709, which multiplies its light level: the colour its description
    /// gives, or that of a black body at its temperature, at the luminance of white.
    Color color{};

    /// Whether it casts shadows. Without them, its light reaches every surface that faces it within
    /// its range in the sectors it floods, even behind a wall.
    bool shadows = true;

    /// The cone a spot light shines within, or nothing for a point light, which shines every way.
    std::optional<SpotCone> cone{};

    /// Game-defined data that the engine keeps and ignores: the JSON text of an object, or empty
    /// for none.
    std::string properties{};
};

} // namespace wulfhilde
