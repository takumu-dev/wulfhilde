#include "map_checks.hpp"

#include "height_plane.hpp"
#include "plan_geometry.hpp"
#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/color.hpp>
#include <wulfhilde/core/rotation.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/ambient_light.hpp>
#include <wulfhilde/world/asset_path.hpp>
#include <wulfhilde/world/exposure.hpp>
#include <wulfhilde/world/map_description.hpp>
#include <wulfhilde/world/map_problem.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wulfhilde::detail {
namespace {

/// How far from the origin a coordinate may lie on each axis, in metres. Within it, a float's
/// spacing is at most half a millimetre.
constexpr float coordinate_bound = 4096.0F;

/// The problems found so far, each at the JSON pointer of the value it lies in.
class Problems {
  public:
    /// Adds a problem.
    void add(MapProblemCode code, std::string pointer, std::string message) {
        problems_.push_back(
            {.code = code, .message = std::move(message), .pointer = std::move(pointer)});
    }

    /// Returns how many problems have been found so far.
    [[nodiscard]] std::size_t size() const noexcept { return problems_.size(); }

    /// Returns the problems, in the order they were found.
    [[nodiscard]] std::vector<MapProblem> take() && { return std::move(problems_); }

  private:
    std::vector<MapProblem> problems_;
};

/// Returns the JSON pointer of a value within another: an object's member or an array's element.
template <typename Key> [[nodiscard]] std::string child(std::string_view pointer, const Key& key) {
    return std::format("{}/{}", pointer, key);
}

/// Checks that a coordinate lies within the map's bounds, which a value that isn't a number
/// doesn't.
///
/// \return Whether it does.
bool check_coordinate(Problems& problems, std::string pointer, float value) {
    if (std::abs(value) <= coordinate_bound) {
        return true;
    }
    problems.add(
        MapProblemCode::coordinate_out_of_range, std::move(pointer),
        std::format("{} is beyond the map's bounds, 4,096 m either side of the origin", value));
    return false;
}

/// Checks that each coordinate of a point seen from above lies within the map's bounds.
///
/// \return Whether they all do.
bool check_point(Problems& problems, std::string_view pointer, const Vector2& point) {
    const auto x = check_coordinate(problems, child(pointer, 0), point.x);
    const auto y = check_coordinate(problems, child(pointer, 1), point.y);
    return x && y;
}

/// Checks that each coordinate of a point lies within the map's bounds.
///
/// \return Whether they all do.
bool check_point(Problems& problems, std::string_view pointer, const Vector3& point) {
    const auto x = check_coordinate(problems, child(pointer, 0), point.x);
    const auto y = check_coordinate(problems, child(pointer, 1), point.y);
    const auto z = check_coordinate(problems, child(pointer, 2), point.z);
    return x && y && z;
}

/// Returns a point seen from above as a message writes it, `(x, y)`.
[[nodiscard]] std::string point_text(const Vector2& point) {
    return std::format("({}, {})", point.x, point.y);
}

/// Checks that a string is an asset path.
void check_asset_path(Problems& problems, std::string pointer, std::string_view path) {
    if (!is_asset_path(path)) {
        problems.add(MapProblemCode::invalid_asset_path, std::move(pointer),
                     std::format(R"("{}" isn't an asset path, which is segments of a-z, 0-9, _ )"
                                 "and - separated by / and without an extension",
                                 path));
    }
}

/// Checks that a light's colour filters white, each component from 0 to 1.
void check_color(Problems& problems, std::string_view pointer, const Color& color) {
    for (std::size_t i = 0; const auto component : {color.r, color.g, color.b}) {
        if (std::isnan(component) || component < 0.0F || component > 1.0F) {
            problems.add(
                MapProblemCode::color_out_of_range, child(pointer, i),
                std::format("{} is outside a colour component's range, 0 to 1", component));
        }
        ++i;
    }
}

/// Checks that an ambient light's colour filters white, each component from 0 to 1, and that its
/// light level is a finite number, 0 or more.
void check_ambient(Problems& problems, std::string_view pointer,
                   const std::optional<AmbientLight>& ambient) {
    if (!ambient) {
        return;
    }
    check_color(problems, child(pointer, "color"), ambient->color);
    if (!std::isfinite(ambient->lux) || ambient->lux < 0.0F) {
        problems.add(MapProblemCode::light_level_out_of_range, child(pointer, "lux"),
                     std::format("{} lux isn't a light level, which is 0 or more", ambient->lux));
    }
}

/// Checks that each of an exposure's values is a finite number, and that its range's minimum is no
/// higher than its maximum.
void check_exposure(Problems& problems, const Exposure& exposure) {
    bool finite = true;
    for (const auto& [name, value] : {
             std::pair{"min", exposure.min},
             std::pair{"max", exposure.max},
             std::pair{"compensation", exposure.compensation},
         }) {
        if (!std::isfinite(value)) {
            problems.add(MapProblemCode::exposure_out_of_range, child("/exposure", name),
                         std::format("{} isn't an exposure, which is a finite number", value));
            finite = false;
        }
    }
    if (finite && exposure.min > exposure.max) {
        problems.add(MapProblemCode::exposure_out_of_range, "/exposure/min",
                     std::format("the exposure range's minimum, {} EV100, is above its maximum, "
                                 "{} EV100",
                                 exposure.min, exposure.max));
    }
}

/// Checks that nits, if there are any, are a light level: a finite number, 0 or more.
void check_nits(Problems& problems, std::string pointer, std::optional<float> nits) {
    if (nits && (!std::isfinite(*nits) || *nits < 0.0F)) {
        problems.add(MapProblemCode::light_level_out_of_range, std::move(pointer),
                     std::format("{} nits isn't a light level, which is 0 or more", *nits));
    }
}

/// Checks that a floor's or ceiling's height lies within the map's bounds, and that its material is
/// an asset path, with nits that are a light level, or its sky's backdrop, with the same.
void check_floor_or_ceiling(Problems& problems, std::string_view pointer,
                            const FloorOrCeilingDescription& floor_or_ceiling) {
    check_coordinate(problems, child(pointer, "height"), floor_or_ceiling.height);
    if (!floor_or_ceiling.sky) {
        check_asset_path(problems, child(pointer, "material"), floor_or_ceiling.material);
        check_nits(problems, child(pointer, "nits"), floor_or_ceiling.nits);
        return;
    }
    const auto sky_pointer = child(pointer, "sky");
    check_asset_path(problems, child(sky_pointer, "backdrop"), floor_or_ceiling.sky->backdrop);
    check_nits(problems, child(sky_pointer, "nits"), floor_or_ceiling.sky->nits);
}

/// Checks that a sector's loop of at least three walls is a shape it can be bounded by: its walls
/// each of some length, not crossing or touching each other, and running anticlockwise for the
/// outer loop or clockwise for an inner loop.
///
/// \return The loop's walls, unless they are of no length or cross or touch, so that the loop's
///         shape means nothing.
std::optional<std::vector<PlanSegment>> check_loop_shape(Problems& problems,
                                                         std::string_view pointer,
                                                         std::span<const Vector2> starts,
                                                         bool outer) {
    auto walls = loop_segments(starts);
    auto simple = true;
    for (std::size_t i = 0; const auto& wall : walls) {
        if (wall.start.x == wall.end.x && wall.start.y == wall.end.y) {
            problems.add(MapProblemCode::zero_length_wall, child(pointer, i),
                         "the wall has no length, since it starts where the next wall starts");
            simple = false;
        }
        ++i;
    }
    // Walls of no length would meet both their neighbours.
    if (!simple) {
        return std::nullopt;
    }

    // Each wall shares a corner with the walls on either side of it, which it meets only by
    // folding back over one of them. The last wall's corners are with the one before it and the
    // first.
    const auto last = walls.size() - 1;
    for (std::size_t j = 0; const auto& later : walls) {
        for (std::size_t i = 0; const auto& earlier : walls) {
            if (i == j) {
                break;
            }
            bool meet = false;
            if (j == i + 1) {
                meet = folds_back(earlier.start, earlier.end, later.end);
            } else if (i == 0 && j == last) {
                meet = folds_back(later.start, later.end, earlier.end);
            } else {
                meet = segments_meet(earlier.start, earlier.end, later.start, later.end);
            }
            if (meet) {
                problems.add(MapProblemCode::self_intersecting_loop, child(pointer, j),
                             std::format("the wall crosses or touches {}, another wall of its loop",
                                         child(pointer, i)));
                simple = false;
            }
            ++i;
        }
        ++j;
    }
    // A loop that crosses itself runs both ways at once.
    if (!simple) {
        return std::nullopt;
    }
    if (outer && twice_signed_area(walls) < 0.0) {
        problems.add(MapProblemCode::wrong_winding, std::string{pointer},
                     "the outer loop runs clockwise seen from above, but must run anticlockwise");
    } else if (!outer && twice_signed_area(walls) > 0.0) {
        problems.add(MapProblemCode::wrong_winding, std::string{pointer},
                     "the inner loop runs anticlockwise seen from above, but must run clockwise");
    }
    return walls;
}

/// A wall that has an id, as the checks of portals look it up by it.
struct NamedWall {
    /// The wall's JSON pointer.
    std::string pointer;

    /// Where the wall starts and ends, seen from above.
    Vector2 start{};
    Vector2 end{};

    /// Whether both its ends lie within the map's bounds, so that they are numbers.
    bool in_bounds = false;

    /// The sector whose loop the wall is in.
    const SectorDescription* sector = nullptr;

    /// The member that sets a surface for one of the wall's strips, `upper` or `lower`, or empty if
    /// it sets none.
    std::string_view strip{};
};

/// The walls that have ids, by their ids. Of walls with the same id, the first is kept.
using NamedWalls = std::unordered_map<std::string_view, NamedWall>;

/// Returns the member of a wall that sets a surface for one of its strips, `upper` or `lower`, or
/// empty if it sets none.
[[nodiscard]] std::string_view strip_member(const WallDescription& wall) {
    if (wall.upper) {
        return "upper";
    }
    if (wall.lower) {
        return "lower";
    }
    return {};
}

/// Checks a sector's loop: its walls' ids, points and surfaces, and its shape.
///
/// \param outer Whether it is the sector's outer loop, rather than an inner loop.
/// \return The loop's walls, if its shape means something.
std::optional<std::vector<PlanSegment>> check_loop(Problems& problems, std::string_view pointer,
                                                   const SectorDescription& sector,
                                                   const std::vector<WallDescription>& walls,
                                                   bool outer, NamedWalls& named_walls) {
    auto in_bounds = true;
    std::vector<Vector2> starts;
    std::vector<bool> starts_in_bounds;
    // The entry of each wall that is the first with its id, or null. The map's nodes stay put.
    std::vector<NamedWall*> named;
    for (std::size_t i = 0; const auto& wall : walls) {
        const auto wall_pointer = child(pointer, i++);
        named.push_back(nullptr);
        if (wall.id) {
            const auto [first, inserted] =
                named_walls.try_emplace(*wall.id, NamedWall{
                                                      .pointer = wall_pointer,
                                                      .sector = &sector,
                                                      .strip = strip_member(wall),
                                                  });
            if (inserted) {
                named.back() = &first->second;
            } else {
                problems.add(MapProblemCode::duplicate_wall_id, child(wall_pointer, "id"),
                             std::format(R"(wall {} already has the id "{}")",
                                         first->second.pointer, *wall.id));
            }
        }
        const auto start_in_bounds =
            check_point(problems, child(wall_pointer, "start"), wall.start);
        in_bounds = start_in_bounds && in_bounds;
        starts_in_bounds.push_back(start_in_bounds);
        for (const auto& [name, surface] : {
                 std::pair{"surface", std::optional(wall.surface)},
                 std::pair{"upper", wall.upper},
                 std::pair{"lower", wall.lower},
             }) {
            if (surface) {
                const auto surface_pointer = child(wall_pointer, name);
                check_asset_path(problems, child(surface_pointer, "material"), surface->material);
                check_nits(problems, child(surface_pointer, "nits"), surface->nits);
            }
        }
        starts.push_back(wall.start);
    }

    // Each wall ends where the next one starts.
    const auto ends = loop_ends(starts);
    for (std::size_t i = 0; i < walls.size(); ++i) {
        if (auto* const wall = named.at(i)) {
            wall->start = starts.at(i);
            wall->end = ends.at(i);
            wall->in_bounds = starts_in_bounds.at(i) && starts_in_bounds.at((i + 1) % walls.size());
        }
    }
    if (walls.size() < 3) {
        problems.add(MapProblemCode::too_few_walls, std::string{pointer},
                     std::format("the loop has {} wall{}, but a loop needs at least 3",
                                 walls.size(), walls.size() == 1 ? "" : "s"));
        return std::nullopt;
    }
    // A point beyond the bounds may not be a number, so its shape would mean nothing.
    if (!in_bounds) {
        return std::nullopt;
    }
    return check_loop_shape(problems, pointer, starts, outer);
}

/// The walls of each of a sector's loops, by its index, or nothing for a loop whose shape means
/// nothing.
using LoopWalls = std::vector<std::optional<std::vector<PlanSegment>>>;

/// Checks that no wall of a sector's loop crosses or touches a wall of an earlier loop.
///
/// \param later The loop's index.
/// \param later_walls The loop's walls.
/// \return Whether the loop crosses or touches each earlier loop, by its index.
std::vector<bool> check_loop_crossings(Problems& problems, std::string_view pointer,
                                       const LoopWalls& loops, std::size_t later,
                                       const std::vector<PlanSegment>& later_walls) {
    const auto later_pointer = child(pointer, later);
    std::vector<bool> crossed(later, false);
    for (std::size_t j = 0; const auto& wall : later_walls) {
        for (std::size_t earlier = 0; earlier < later; ++earlier) {
            const auto& earlier_walls = loops.at(earlier);
            if (!earlier_walls) {
                continue;
            }
            for (std::size_t i = 0; const auto& other : *earlier_walls) {
                if (segments_meet(wall.start, wall.end, other.start, other.end)) {
                    problems.add(MapProblemCode::crossing_loops, child(later_pointer, j),
                                 std::format("the wall crosses or touches {}, a wall of another "
                                             "loop of its sector",
                                             child(child(pointer, earlier), i)));
                    crossed.at(earlier) = true;
                }
                ++i;
            }
        }
        ++j;
    }
    return crossed;
}

/// Checks that an inner loop lies inside its sector's outer loop, or that of two inner loops,
/// neither lies inside the other, given that they neither cross nor touch.
///
/// Loops that neither cross nor touch lie each wholly inside or outside the other, so one corner of
/// each tells which.
///
/// \param earlier The index of the earlier loop.
/// \param earlier_walls The earlier loop's walls.
/// \param later The index of the later loop, an inner loop.
/// \param later_walls The later loop's walls.
void check_loop_placement(Problems& problems, std::string_view pointer, std::size_t earlier,
                          const std::vector<PlanSegment>& earlier_walls, std::size_t later,
                          const std::vector<PlanSegment>& later_walls) {
    const auto earlier_pointer = child(pointer, earlier);
    const auto later_pointer = child(pointer, later);
    const auto inside = [&problems](const std::string& inner, const std::string& outer) {
        problems.add(
            MapProblemCode::misplaced_inner_loop, inner,
            std::format("the inner loop lies inside {}, another inner loop of its sector", outer));
    };
    if (earlier == 0) {
        if (!encloses(earlier_walls, later_walls.front().start)) {
            problems.add(MapProblemCode::misplaced_inner_loop, later_pointer,
                         std::format("the inner loop lies outside {}, its sector's outer loop",
                                     earlier_pointer));
        }
    } else if (encloses(earlier_walls, later_walls.front().start)) {
        inside(later_pointer, earlier_pointer);
    } else if (encloses(later_walls, earlier_walls.front().start)) {
        inside(earlier_pointer, later_pointer);
    }
}

/// Checks that no two of a sector's loops cross or touch, that each inner loop lies inside the
/// outer loop, and that none lies inside another. A loop whose shape means nothing is left out.
void check_loops_apart(Problems& problems, std::string_view pointer, const LoopWalls& loops) {
    for (std::size_t later = 1; later < loops.size(); ++later) {
        const auto& later_walls = loops.at(later);
        if (!later_walls) {
            continue;
        }
        const auto crossed = check_loop_crossings(problems, pointer, loops, later, *later_walls);
        for (std::size_t earlier = 0; earlier < later; ++earlier) {
            const auto& earlier_walls = loops.at(earlier);
            if (earlier_walls && !crossed.at(earlier)) {
                check_loop_placement(problems, pointer, earlier, *earlier_walls, later,
                                     *later_walls);
            }
        }
    }
}

/// Finds the first wall with an id in any sector, returning its sector's index and its JSON
/// pointer.
[[nodiscard]] std::optional<std::pair<std::size_t, std::string>>
find_wall(const MapDescription& description, std::string_view id) {
    for (std::size_t s = 0; const auto& sector : description.sectors) {
        for (std::size_t l = 0; const auto& loop : sector.loops) {
            for (std::size_t w = 0; const auto& wall : loop) {
                if (wall.id == id) {
                    return std::pair{
                        s,
                        child(child(child(child("/sectors", s), "loops"), l), w),
                    };
                }
                ++w;
            }
            ++l;
        }
        ++s;
    }
    return std::nullopt;
}

/// Checks a floor's or ceiling's slope: that its hinge is a wall of its own sector, and that its
/// gradient keeps it within the map's bounds at each of the sector's corners. Corners beyond the
/// bounds may not be numbers, so a sector with any isn't checked for the second.
void check_slope(Problems& problems, std::string_view pointer, std::string_view noun,
                 const FloorOrCeilingDescription& floor_or_ceiling, std::size_t sector_index,
                 const MapDescription& description) {
    if (!floor_or_ceiling.slope) {
        return;
    }
    const auto& slope = *floor_or_ceiling.slope;
    const auto slope_pointer = child(pointer, "slope");
    const auto& sector = description.sectors.at(sector_index);
    std::optional<PlanSegment> hinge;
    for (const auto& loop : sector.loops) {
        const auto starts =
            loop | std::views::transform(&WallDescription::start) | std::ranges::to<std::vector>();
        for (const auto& [wall, segment] : std::views::zip(loop, loop_segments(starts))) {
            if (!hinge && wall.id == slope.hinge) {
                hinge = segment;
            }
        }
    }
    if (!hinge) {
        if (const auto found = find_wall(description, slope.hinge)) {
            problems.add(MapProblemCode::hinge_outside_sector, child(slope_pointer, "hinge"),
                         std::format("the hinge, wall {}, isn't a wall of this sector, but of {}",
                                     found->second, child("/sectors", found->first)));
        } else {
            problems.add(MapProblemCode::unknown_wall, child(slope_pointer, "hinge"),
                         std::format(R"(no wall has the id "{}")", slope.hinge));
        }
        return;
    }

    const auto gradient_pointer = child(slope_pointer, "gradient");
    if (!std::isfinite(slope.gradient)) {
        problems.add(MapProblemCode::coordinate_out_of_range, gradient_pointer,
                     std::format("{} isn't a gradient, which is a finite number", slope.gradient));
        return;
    }
    const auto in_bounds = [](float value) { return std::abs(value) <= coordinate_bound; };
    const auto corners =
        sector.loops | std::views::join | std::views::transform(&WallDescription::start);
    const auto length = std::hypot(hinge->end.x - hinge->start.x, hinge->end.y - hinge->start.y);
    if (!in_bounds(floor_or_ceiling.height) || length == 0.0 ||
        !std::ranges::all_of(corners, [&](const Vector2& corner) {
            return in_bounds(corner.x) && in_bounds(corner.y);
        })) {
        return;
    }
    for (const auto& corner : corners) {
        const auto rise = static_cast<double>(slope.gradient) *
                          turn(hinge->start, hinge->end, to_plan(corner)) / length;
        const auto height = static_cast<double>(floor_or_ceiling.height) + rise;
        if (std::abs(height) > static_cast<double>(coordinate_bound)) {
            problems.add(MapProblemCode::coordinate_out_of_range, gradient_pointer,
                         std::format("the slope takes the {} to {} m at the corner {}, beyond the "
                                     "map's bounds, 4,096 m either side of the origin",
                                     noun, height, point_text(corner)));
            return;
        }
    }
}

void check_sector(Problems& problems, std::string_view pointer, const MapDescription& description,
                  std::size_t index, NamedWalls& named_walls) {
    const auto& sector = description.sectors.at(index);
    check_floor_or_ceiling(problems, child(pointer, "floor"), sector.floor);
    check_floor_or_ceiling(problems, child(pointer, "ceiling"), sector.ceiling);
    check_ambient(problems, child(pointer, "ambient"), sector.ambient);
    const auto loops_pointer = child(pointer, "loops");
    if (sector.loops.empty()) {
        problems.add(MapProblemCode::missing_outer_loop, loops_pointer,
                     "the sector has no loops, but needs its outer loop");
        return;
    }
    LoopWalls loops;
    for (std::size_t i = 0; const auto& loop : sector.loops) {
        loops.push_back(
            check_loop(problems, child(loops_pointer, i), sector, loop, i == 0, named_walls));
        ++i;
    }
    check_loops_apart(problems, loops_pointer, loops);
    check_slope(problems, child(pointer, "floor"), "floor", sector.floor, index, description);
    check_slope(problems, child(pointer, "ceiling"), "ceiling", sector.ceiling, index, description);
}

/// Returns the name of a kind of portal side, as the file writes it.
[[nodiscard]] std::string_view kind_name(PortalSideKind kind) noexcept {
    switch (kind) {
    case PortalSideKind::wall:
        return "wall";
    case PortalSideKind::floor:
        return "floor";
    case PortalSideKind::ceiling:
        return "ceiling";
    }
    return "wall";
}

/// How far a transformed wall portal's transform may carry a corner of side a's wall from its
/// match on side b's, in metres: enough for an author's rounding, as an odd-angled portal's ends
/// written to the millimetre are up to 1.7 mm out.
constexpr double transform_tolerance = 0.002;

/// A rotation as a matrix of doubles, by its columns, for the check of a portal's transform.
struct PreciseRotation {
    std::array<std::array<double, 3>, 3> columns{};

    /// Returns the rotation that turns by a yaw, a pitch and a roll, in that order, as everywhere
    /// in the engine.
    static PreciseRotation from(const YawPitchRoll& turn) {
        const auto yaw = static_cast<double>(turn.yaw.in_radians());
        const auto pitch = static_cast<double>(turn.pitch.in_radians());
        const auto roll = static_cast<double>(turn.roll.in_radians());
        const auto [cy, sy] = std::pair{std::cos(yaw), std::sin(yaw)};
        const auto [cp, sp] = std::pair{std::cos(pitch), std::sin(pitch)};
        const auto [cr, sr] = std::pair{std::cos(roll), std::sin(roll)};
        // The yaw about Z, times the pitch about -Y, times the roll about X.
        PreciseRotation rotation;
        rotation.columns.at(0) = {cy * cp, sy * cp, sp};
        rotation.columns.at(1) = {(-sy * cr) - (cy * sp * sr), (cy * cr) - (sy * sp * sr), cp * sr};
        rotation.columns.at(2) = {(sy * sr) - (cy * sp * cr), (-cy * sr) - (sy * sp * cr), cp * cr};
        return rotation;
    }

    /// Returns a point turned by the rotation.
    [[nodiscard]] std::array<double, 3> turn(const std::array<double, 3>& p) const {
        std::array<double, 3> turned{};
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) {
                turned.at(row) += columns.at(column).at(row) * p.at(column);
            }
        }
        return turned;
    }
};

/// Returns how far, at most, a portal's transform carries a corner of side a's wall from its match
/// on side b's, seen from above, in metres, in double, so that only the author's rounding counts.
///
/// A corner is the upright line through an end of the wall, from its sector's floor to its ceiling,
/// so it is measured at both. An end's match is the other wall's other end, unless the transform
/// turns the wall upside down, which turns it end for end too.
[[nodiscard]] double transform_mismatch(const PortalTransformDescription& transform,
                                        const NamedWall& a, const NamedWall& b) {
    const auto rotation = PreciseRotation::from(transform.rotation);
    const auto upside_down = rotation.columns.at(2).at(2) < 0.0;
    const auto to_double = [](float value) { return static_cast<double>(value); };
    auto farthest = 0.0;
    for (const auto& [end, match] : {
             std::pair{a.start, upside_down ? b.start : b.end},
             std::pair{a.end, upside_down ? b.end : b.start},
         }) {
        for (const auto height : {a.sector->floor.height, a.sector->ceiling.height}) {
            const auto turned =
                rotation.turn({to_double(end.x), to_double(end.y), to_double(height)});
            const auto apart =
                std::hypot(turned.at(0) + to_double(transform.translation.x) - to_double(match.x),
                           turned.at(1) + to_double(transform.translation.y) - to_double(match.y));
            // A transform that isn't made of numbers carries no corner anywhere near its match.
            if (std::isnan(apart)) {
                return apart;
            }
            farthest = std::max(farthest, apart);
        }
    }
    return farthest;
}

/// Checks that a wall portal's walls meet: an ordinary portal's run between the same corners in
/// opposite directions, and a transformed portal's transform carries each corner of side a's wall
/// to within 2 mm of its match on side b's, neither setting surfaces for strips.
///
/// \param walls Side a's wall and side b's, each null where the side names no wall.
void check_portal_walls(Problems& problems, const std::string& pointer,
                        const PortalDescription& portal,
                        const std::array<const NamedWall*, 2>& walls) {
    const auto [a, b] = walls;
    for (const auto* const wall : walls) {
        if (portal.transform && wall != nullptr && !wall->strip.empty()) {
            problems.add(MapProblemCode::strips_on_transformed_side,
                         child(wall->pointer, wall->strip),
                         "the wall is a side of a transformed portal, which has no strips, so its "
                         "surface covers all of it but the opening");
        }
    }
    // Corners beyond the bounds may not be numbers, so comparing them would mean nothing.
    if (a == nullptr || b == nullptr || !a->in_bounds || !b->in_bounds) {
        return;
    }
    if (portal.transform) {
        if (const auto mismatch = transform_mismatch(*portal.transform, *a, *b);
            !(mismatch <= transform_tolerance)) {
            problems.add(MapProblemCode::mismatched_portal_walls, pointer,
                         std::format("the portal's transform must carry each corner of {} to "
                                     "within 2 mm of its match on {}, but carries one {:.1f} mm "
                                     "from it",
                                     a->pointer, b->pointer, mismatch * 1000.0));
        }
    } else if (a->start != b->end || a->end != b->start) {
        problems.add(MapProblemCode::mismatched_portal_walls, pointer,
                     std::format("the portal's walls must run between the same corners in "
                                 "opposite directions, but {} runs from {} to {}, and {} from {} "
                                 "to {}",
                                 a->pointer, point_text(a->start), point_text(a->end), b->pointer,
                                 point_text(b->start), point_text(b->end)));
    }
}

/// Checks that each portal's sides name walls or sectors that exist, that it links like with like,
/// that no wall is a side of two portals, and that a wall portal's walls meet: an ordinary portal's
/// run between the same corners in opposite directions, and a transformed portal's transform
/// carries each corner of side a's wall to within 2 mm of its match on side b's.
void check_portals(Problems& problems, const std::vector<PortalDescription>& portals,
                   const NamedWalls& named_walls,
                   const std::unordered_map<std::string_view, std::size_t>& sectors_by_id) {
    // The JSON pointer of the portal that each wall is a side of, by the wall's id.
    std::unordered_map<std::string_view, std::size_t> portal_of_wall;
    for (std::size_t i = 0; const auto& portal : portals) {
        const auto pointer = child("/portals", i);
        std::array<const NamedWall*, 2> walls{};
        for (auto&& [name, side, wall] :
             std::views::zip(std::array{"a", "b"}, std::array{&portal.a, &portal.b}, walls)) {
            const auto side_pointer = child(child(pointer, name), kind_name(side->kind));
            if (side->kind != PortalSideKind::wall) {
                if (!sectors_by_id.contains(side->id)) {
                    problems.add(MapProblemCode::unknown_sector, side_pointer,
                                 std::format(R"(no sector has the id "{}")", side->id));
                }
                continue;
            }
            const auto found = named_walls.find(side->id);
            if (found == named_walls.end()) {
                problems.add(MapProblemCode::unknown_wall, side_pointer,
                             std::format(R"(no wall has the id "{}")", side->id));
                continue;
            }
            wall = &found->second;
            const auto [first, inserted] = portal_of_wall.try_emplace(side->id, i);
            if (!inserted && first->second != i) {
                problems.add(MapProblemCode::wall_in_two_portals, side_pointer,
                             std::format("the wall {} is already a side of {}", wall->pointer,
                                         child("/portals", first->second)));
            }
        }

        const auto a_is_wall = portal.a.kind == PortalSideKind::wall;
        const auto b_is_wall = portal.b.kind == PortalSideKind::wall;
        if (a_is_wall != b_is_wall) {
            problems.add(MapProblemCode::unlike_portal_sides, pointer,
                         std::format("the portal links a {} to a {}, but walls link only to walls",
                                     kind_name(portal.a.kind), kind_name(portal.b.kind)));
        } else if (!a_is_wall) {
            problems.add(MapProblemCode::unsupported_portal, pointer,
                         std::format("the portal links a {} to a {}, which this version of the "
                                     "engine doesn't support",
                                     kind_name(portal.a.kind), kind_name(portal.b.kind)));
        }

        check_portal_walls(problems, pointer, portal, walls);
        ++i;
    }
}

/// A sector as the checks of lights look at it: its floor's and ceiling's heights, and its loops'
/// walls, once its own checks have found it sound.
struct SectorShape {
    HeightPlane floor;
    HeightPlane ceiling;
    std::vector<std::vector<PlanSegment>> loops;
};

/// Returns a sound sector's floor or ceiling as heights over the plan: hinged on the wall its slope
/// names, which its sector's checks found among its walls, or flat.
[[nodiscard]] HeightPlane plane_of(const FloorOrCeilingDescription& floor_or_ceiling,
                                   const SectorDescription& sector,
                                   const std::vector<std::vector<PlanSegment>>& loops) {
    HeightPlane plane{.height = static_cast<double>(floor_or_ceiling.height)};
    if (!floor_or_ceiling.slope) {
        return plane;
    }
    for (const auto& [walls, segments] : std::views::zip(sector.loops, loops)) {
        for (const auto& [wall, segment] : std::views::zip(walls, segments)) {
            if (wall.id != floor_or_ceiling.slope->hinge) {
                continue;
            }
            const auto run_x = segment.end.x - segment.start.x;
            const auto run_y = segment.end.y - segment.start.y;
            const auto length = std::hypot(run_x, run_y);
            plane.gradient = static_cast<double>(floor_or_ceiling.slope->gradient);
            plane.origin = segment.start;
            // A wall faces into its sector, to its left.
            plane.inward = {.x = -run_y / length, .y = run_x / length};
            return plane;
        }
    }
    return plane;
}

/// Returns a sector's shape, which its own checks found sound.
[[nodiscard]] SectorShape shape_of(const SectorDescription& sector) {
    std::vector<std::vector<PlanSegment>> loops;
    for (const auto& loop : sector.loops) {
        const auto starts =
            loop | std::views::transform(&WallDescription::start) | std::ranges::to<std::vector>();
        loops.push_back(loop_segments(starts));
    }
    return {
        .floor = plane_of(sector.floor, sector, loops),
        .ceiling = plane_of(sector.ceiling, sector, loops),
        .loops = std::move(loops),
    };
}

/// Tells whether a point lies in a sound sector: from its floor to its ceiling, and within its
/// outer loop and outside its inner loops seen from above, its walls included.
[[nodiscard]] bool contains(const SectorShape& shape, const Vector3& point) {
    const auto plan = to_plan({.x = point.x, .y = point.y});
    const auto height = static_cast<double>(point.z);
    if (height < shape.floor.at(plan) || height > shape.ceiling.at(plan)) {
        return false;
    }
    for (const auto& loop : shape.loops) {
        for (const auto& wall : loop) {
            if (turn(wall.start, wall.end, plan) == 0.0 && within(wall.start, wall.end, plan)) {
                return true;
            }
        }
    }
    // Inner loops lie apart inside the outer loop, so the point lies in the sector when the outer
    // loop encloses it and no inner loop does.
    const auto& outer = shape.loops.front();
    return encloses(outer, plan) &&
           std::ranges::none_of(shape.loops | std::views::drop(1),
                                [&plan](const auto& inner) { return encloses(inner, plan); });
}

/// The coolest and hottest colour temperatures a light may have, in kelvin.
constexpr float coolest_temperature = 1'000.0F;
constexpr float hottest_temperature = 40'000.0F;

/// Checks a spot light's cone: an inner angle of 0° or more, narrower than an outer angle of 90° or
/// less.
void check_cone(Problems& problems, std::string_view pointer, const LightDescription& light) {
    const auto inner_in_range = light.inner >= Angle{};
    const auto outer_in_range = light.outer <= Angle::degrees(90.0F);
    if (!inner_in_range) {
        problems.add(
            MapProblemCode::cone_out_of_range, child(pointer, "inner"),
            std::format("a spot light's inner angle, {}°, is below 0°", light.inner.in_degrees()));
    }
    if (!outer_in_range) {
        problems.add(
            MapProblemCode::cone_out_of_range, child(pointer, "outer"),
            std::format("a spot light's outer angle, {}°, is above 90°", light.outer.in_degrees()));
    }
    if (inner_in_range && outer_in_range && !(light.inner < light.outer)) {
        problems.add(MapProblemCode::cone_out_of_range, child(pointer, "inner"),
                     std::format("a spot light's inner angle, {}°, isn't narrower than its outer "
                                 "angle, {}°",
                                 light.inner.in_degrees(), light.outer.in_degrees()));
    }
}

/// Checks a light: that its sector exists and its point lies inside it, that its lumens are a
/// light level and its range a distance, that its colour or temperature is one, and a spot light's
/// cone.
///
/// \param shapes Each sector's shape, by its index, or nothing for a sector its checks found
///               problems in.
void check_light(Problems& problems, std::string_view pointer, const LightDescription& light,
                 const std::unordered_map<std::string_view, std::size_t>& sectors_by_id,
                 const std::vector<std::optional<SectorShape>>& shapes) {
    const auto location_pointer = child(pointer, "location");
    const auto sector = sectors_by_id.find(light.location.sector);
    if (sector == sectors_by_id.end()) {
        problems.add(MapProblemCode::unknown_sector, child(location_pointer, "sector"),
                     std::format(R"(no sector has the id "{}")", light.location.sector));
    }
    const auto point_pointer = child(location_pointer, "point");
    const auto& point = light.location.point;
    if (check_point(problems, point_pointer, point) && sector != sectors_by_id.end()) {
        if (const auto& shape = shapes.at(sector->second); shape && !contains(*shape, point)) {
            problems.add(MapProblemCode::light_outside_sector, point_pointer,
                         std::format(R"(the light's point, ({}, {}, {}), lies outside its sector )"
                                     R"("{}")",
                                     point.x, point.y, point.z, light.location.sector));
        }
    }

    if (!std::isfinite(light.lumens) || light.lumens < 0.0F) {
        problems.add(
            MapProblemCode::light_level_out_of_range, child(pointer, "lumens"),
            std::format("{} lumens isn't a light level, which is 0 or more", light.lumens));
    }
    if (!std::isfinite(light.range) || light.range <= 0.0F) {
        problems.add(
            MapProblemCode::range_out_of_range, child(pointer, "range"),
            std::format("{} m isn't a light's range, which is a distance above 0", light.range));
    }
    if (light.temperature) {
        if (std::isnan(*light.temperature) || *light.temperature < coolest_temperature ||
            *light.temperature > hottest_temperature) {
            problems.add(MapProblemCode::temperature_out_of_range, child(pointer, "temperature"),
                         std::format("{} K is outside a colour temperature's range, 1,000 to "
                                     "40,000 K",
                                     *light.temperature));
        }
    } else {
        check_color(problems, child(pointer, "color"), light.color);
    }
    if (light.type == LightType::spot) {
        check_cone(problems, pointer, light);
    }
}

} // namespace

std::vector<MapProblem> find_problems(const MapDescription& description) {
    Problems problems;
    check_ambient(problems, "/ambient", description.ambient);
    check_exposure(problems, description.exposure);
    std::unordered_map<std::string_view, std::size_t> sectors_by_id;
    NamedWalls named_walls;
    std::vector<std::optional<SectorShape>> shapes;
    for (std::size_t i = 0; const auto& sector : description.sectors) {
        const auto pointer = child("/sectors", i);
        const auto [first, inserted] = sectors_by_id.try_emplace(sector.id, i);
        if (!inserted) {
            problems.add(MapProblemCode::duplicate_sector_id, child(pointer, "id"),
                         std::format(R"(sector {} already has the id "{}")",
                                     child("/sectors", first->second), sector.id));
        }
        const auto found = problems.size();
        check_sector(problems, pointer, description, i, named_walls);
        shapes.push_back(problems.size() == found ? std::optional(shape_of(sector)) : std::nullopt);
        ++i;
    }
    check_portals(problems, description.portals, named_walls, sectors_by_id);
    for (std::size_t i = 0; const auto& light : description.lights) {
        check_light(problems, child("/lights", i++), light, sectors_by_id, shapes);
    }

    if (!sectors_by_id.contains(description.start.sector)) {
        problems.add(MapProblemCode::unknown_sector, "/start/sector",
                     std::format(R"(no sector has the id "{}")", description.start.sector));
    }
    check_point(problems, "/start/point", description.start.point);
    return std::move(problems).take();
}

} // namespace wulfhilde::detail
