// How point and spot lights shine where views start: through transformed portals, as virtual
// lights, and into space that another sector shares, each in a light view of its own.
#include "gpu_test.hpp"
#include "lit_maps.hpp"
#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/rotation.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/renderer/camera.hpp>
#include <wulfhilde/renderer/renderer.hpp>
#include <wulfhilde/renderer/renderer_settings.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/map_description.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using wulfhilde::Angle;
using wulfhilde::LightDescription;
using wulfhilde::LightType;
using wulfhilde::PortalTransformDescription;
using wulfhilde::Vector2;
using wulfhilde::Vector3;

// Where the sectors beyond a door stand: joined on at the door, by an ordinary portal, or moved
// away and turned a quarter to the left, by a transformed one.
enum class Beyond : std::uint8_t { joined, moved };

// Where a point beyond the door lies, given where it would lie joined on.
Vector3 placed(Beyond beyond, Vector3 point) {
    return beyond == Beyond::joined ? point
                                    : Vector3{.x = 100.0F - point.y, .y = point.x, .z = point.z};
}

// The same walls, placed.
std::vector<WallSpec> placed(Beyond beyond, std::vector<WallSpec> walls) {
    for (auto& wall : walls) {
        const auto start = placed(beyond, Vector3{.x = wall.start.x, .y = wall.start.y});
        wall.start = {.x = start.x, .y = start.y};
    }
    return walls;
}

// How far a facing beyond the door is turned, placed.
Angle placed(Beyond beyond, Angle yaw) {
    return beyond == Beyond::joined ? yaw : Angle::degrees(yaw.in_degrees() + 90.0F);
}

// The transform of the door's portal.
std::optional<PortalTransformDescription> transform_to(Beyond beyond) {
    if (beyond == Beyond::joined) {
        return std::nullopt;
    }
    return PortalTransformDescription{
        .translation = {.x = 100.0F},
        .rotation = {.yaw = Angle::degrees(90.0F)},
    };
}

// Where each of some doors in a wall is, from its south side to its north, from south to north.
using Doors = std::vector<std::pair<float, float>>;

// A chamber from (0, 0) to (4, 4), with doors in its east wall, one from y = 1 to 3 unless others
// are given, into a hall, which runs from (4, -4) to (12, 8) where it is joined on.
wulfhilde::MapDescription chamber_and_hall(Beyond beyond, const Doors& doors = {{1.0F, 3.0F}}) {
    std::vector<WallSpec> chamber{
        {.start = {.x = 0.0F, .y = 0.0F}},
        {.start = {.x = 4.0F, .y = 0.0F}},
    };
    std::vector<WallSpec> hall{
        {.start = {.x = 4.0F, .y = -4.0F}},
        {.start = {.x = 12.0F, .y = -4.0F}},
        {.start = {.x = 12.0F, .y = 8.0F}},
        {.start = {.x = 4.0F, .y = 8.0F}},
    };
    // A wall between two doors, or between one and a corner, starts where the door before it ends,
    // unless the next door starts there.
    const auto adjoin = [](std::pair<float, float> south, std::pair<float, float> north) {
        return south.second == north.first;
    };
    std::vector<std::string> ids;
    for (std::size_t index = 0; index < doors.size(); ++index) {
        ids.push_back(std::format("chamber-door{}", index));
        ids.push_back(std::format("hall-door{}", index));
    }
    std::vector<wulfhilde::PortalDescription> portals;
    for (std::size_t index = 0; index < doors.size(); ++index) {
        const auto door = doors.at(index);
        const auto& id = ids.at(2 * index);
        chamber.push_back({.start = {.x = 4.0F, .y = door.first}, .id = id});
        if (index + 1 == doors.size() || !adjoin(door, doors.at(index + 1))) {
            chamber.push_back({.start = {.x = 4.0F, .y = door.second}});
        }
        portals.push_back({
            .a = {.id = id},
            .b = {.id = ids.at((2 * index) + 1)},
            .transform = transform_to(beyond),
        });
    }
    for (std::size_t index = doors.size(); index-- > 0;) {
        const auto door = doors.at(index);
        hall.push_back({.start = {.x = 4.0F, .y = door.second}, .id = ids.at((2 * index) + 1)});
        if (index == 0 || !adjoin(doors.at(index - 1), door)) {
            hall.push_back({.start = {.x = 4.0F, .y = door.first}});
        }
    }
    chamber.push_back({.start = {.x = 4.0F, .y = 4.0F}});
    chamber.push_back({.start = {.x = 0.0F, .y = 4.0F}});
    return {
        .sectors = {sector("chamber", chamber), sector("hall", placed(beyond, hall))},
        .portals = std::move(portals),
        .start = {.sector = "chamber", .point = {.x = 2.0F, .y = 2.0F}},
    };
}

// The box from (0, 0) to (4, 4) in two halves, each open to the other along its whole side at
// x = 2, where the eastern half is joined on.
wulfhilde::MapDescription halved_box(Beyond beyond) {
    return {
        .sectors =
            {
                sector("west",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 2.0F, .y = 0.0F}, .id = "west-side"},
                           {.start = {.x = 2.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
                sector("east", placed(beyond,
                                      {
                                          {.start = {.x = 2.0F, .y = 0.0F}},
                                          {.start = {.x = 4.0F, .y = 0.0F}},
                                          {.start = {.x = 4.0F, .y = 4.0F}},
                                          {.start = {.x = 2.0F, .y = 4.0F}, .id = "east-side"},
                                      })),
            },
        .portals =
            {
                {
                    .a = {.id = "west-side"},
                    .b = {.id = "east-side"},
                    .transform = transform_to(beyond),
                },
            },
        .start = {.sector = "west", .point = {.x = 1.0F, .y = 2.0F}},
    };
}

// A light of 40,000 lumens in the chamber, 3 m west of the middle of its door. Its light reaches
// from y = -0.33 to 4.33 on the hall's floor 4 m beyond the door, where the hall is joined on.
LightDescription chamber_light() {
    return point_light("chamber", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 40'000.0F);
}

// A spot light where that light is, turned a little left and down toward the door.
LightDescription chamber_spot() {
    auto spot = chamber_light();
    spot.type = LightType::spot;
    spot.yaw = Angle::degrees(5.0F);
    spot.pitch = Angle::degrees(-10.0F);
    spot.inner = Angle::degrees(5.0F);
    spot.outer = Angle::degrees(25.0F);
    return spot;
}

// A loop of walls.
using Loop = std::vector<wulfhilde::WallDescription>;

// The inner loop round a block, square to the axes, from one corner to the one across from it.
Loop block_loop(Vector2 from, Vector2 to) {
    return sector("block",
                  {
                      {.start = from},
                      {.start = {.x = from.x, .y = to.y}},
                      {.start = to},
                      {.start = {.x = to.x, .y = from.y}},
                  })
        .loops.front();
}

// A point of a sector's floor, seen straight down from 2.5 m above it.
Pixel floor_at(const wulfhilde::Map& map, std::string_view sector, Vector3 point,
               const wulfhilde::RendererSettings& settings = gpu_test_settings) {
    const View seen(map, assets_of(map), sector, point + Vector3{.z = 2.5F}, Angle{},
                    Angle::degrees(-90.0F), settings);
    return seen.at(point);
}

} // namespace

TEST_CASE_METHOD(GpuTest,
                 "a light shines through a transformed portal as if the sector beyond were joined "
                 "on there",
                 "[renderer]") {
    const auto light = GENERATE(chamber_light(), chamber_spot());
    const auto hall_of = [&light](Beyond beyond) {
        return make_map(with_lights(chamber_and_hall(beyond), {light}));
    };
    // From the hall's door, at its floor and the foot of its east wall.
    const auto seen_in = [](const wulfhilde::Map& map, Beyond beyond) {
        return View(map, assets_of(map), "hall", placed(beyond, {.x = 5.0F, .y = 2.0F, .z = 2.5F}),
                    placed(beyond, Angle::degrees(0.0F)), Angle::degrees(-20.0F));
    };
    const auto joined = seen_in(hall_of(Beyond::joined), Beyond::joined);
    const auto moved = seen_in(hall_of(Beyond::moved), Beyond::moved);

    for (const Vector3 point : {
             Vector3{.x = 8.0F, .y = 2.0F},
             Vector3{.x = 8.0F, .y = 3.2F},
             Vector3{.x = 9.0F, .y = 1.0F},
             Vector3{.x = 11.0F, .y = 3.0F},
             Vector3{.x = 12.0F, .y = 2.0F, .z = 0.7F},
             Vector3{.x = 12.0F, .y = 3.0F, .z = 1.0F},
         }) {
        const auto as_joined = joined.at(point);
        const auto as_moved = moved.at(placed(Beyond::moved, point));
        CAPTURE(point.x, point.y, point.z, describe(as_joined), describe(as_moved));
        CHECK(as_joined.at(1) > 16);
        CHECK(matches(as_joined, as_moved));
    }
}

TEST_CASE_METHOD(GpuTest,
                 "a light shines through a transformed portal as far as the opening's sides let it",
                 "[renderer]") {
    const auto map = make_map(with_lights(chamber_and_hall(Beyond::moved), {chamber_light()}));

    const auto within = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = 4.2F}));
    const auto past_the_side = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = 4.5F}));
    const auto beside_the_door =
        floor_at(map, "hall", placed(Beyond::moved, {.x = 5.0F, .y = -1.0F}));

    CAPTURE(describe(within), describe(past_the_side), describe(beside_the_door));
    CHECK(within.at(1) > 32);
    CHECK(is_black(past_the_side));
    CHECK(is_black(beside_the_door));
}

TEST_CASE_METHOD(GpuTest, "no shadow lies where a surface runs on through a transformed portal",
                 "[renderer]") {
    // The light shines on the floor, the walls and the ceiling that run on past the portal's edges
    // from afar, along them, and nearly straight.
    const auto hangs_at =
        GENERATE(Vector3{.x = 1.0F, .y = 2.0F, .z = 1.5F}, Vector3{.x = 0.2F, .y = 2.0F, .z = 0.4F},
                 Vector3{.x = 0.5F, .y = 3.8F, .z = 2.8F}, Vector3{.x = 1.9F, .y = 2.0F, .z = 2.8F},
                 Vector3{.x = 1.9F, .y = 0.3F, .z = 0.2F});
    const auto seen_in = [&hangs_at](Beyond beyond, float pitch) {
        const auto map =
            make_map(with_lights(halved_box(beyond), {point_light("west", hangs_at, 5'000.0F)}));
        return View(map, assets_of(map), "east", placed(beyond, {.x = 3.0F, .y = 2.0F, .z = 1.5F}),
                    placed(beyond, Angle::degrees(0.0F)), Angle::degrees(pitch));
    };

    for (const auto pitch : {-90.0F, 0.0F, 90.0F}) {
        CAPTURE(hangs_at.x, hangs_at.y, hangs_at.z, pitch);
        CHECK(seen_in(Beyond::moved, pitch).largest_difference(seen_in(Beyond::joined, pitch)) <=
              2);
    }
}

TEST_CASE_METHOD(GpuTest,
                 "no dark line shows where a surface that a virtual light lights meets the portal",
                 "[renderer]") {
    const auto seen_in = [](Beyond beyond) {
        const auto map = make_map(
            with_lights(halved_box(beyond),
                        {point_light("west", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 5'000.0F)}));
        // From the eastern half back at the floor where the halves meet, aslant.
        return View(map, assets_of(map), "east", placed(beyond, {.x = 3.5F, .y = 1.0F, .z = 1.5F}),
                    placed(beyond, Angle::degrees(160.0F)), Angle::degrees(-40.0F));
    };

    CHECK(seen_in(Beyond::moved).largest_difference(seen_in(Beyond::joined)) <= 2);
}

TEST_CASE_METHOD(GpuTest,
                 "doors side by side in one wall let as much light through transformed portals as "
                 "through ordinary ones",
                 "[renderer]") {
    // A doorway in two halves that meet, and two doors with a wall between them.
    const auto doors =
        GENERATE(Doors{{1.0F, 2.0F}, {2.0F, 3.0F}}, Doors{{0.5F, 1.5F}, {2.5F, 3.5F}});
    auto light = point_light("chamber", {.x = 1.0F, .y = 1.5F, .z = 1.5F}, 8'000.0F);
    light.shadows = GENERATE(true, false);
    const auto seen_in = [&](Beyond beyond) {
        const auto map = make_map(with_lights(chamber_and_hall(beyond, doors), {light}));
        return View(map, assets_of(map), "hall", placed(beyond, {.x = 7.0F, .y = 2.0F, .z = 2.5F}),
                    placed(beyond, Angle{}), Angle::degrees(-90.0F));
    };

    CAPTURE(doors.front().second, light.shadows);
    CHECK(seen_in(Beyond::moved).largest_difference(seen_in(Beyond::joined)) <= 2);
}

TEST_CASE_METHOD(GpuTest,
                 "a light a few centimetres before a wide transformed portal shines through it",
                 "[renderer]") {
    const auto seen_in = [](Beyond beyond, float before) {
        const auto map = make_map(with_lights(
            halved_box(beyond),
            {point_light("west", {.x = 2.0F - before, .y = 2.0F, .z = 1.5F}, 3'000.0F)}));
        return View(map, assets_of(map), "east", placed(beyond, {.x = 3.0F, .y = 2.0F, .z = 2.5F}),
                    placed(beyond, Angle{}), Angle::degrees(-90.0F));
    };
    const auto before = GENERATE(0.03F, 0.01F, 0.003F);

    const auto joined = seen_in(Beyond::joined, before);
    const auto moved = seen_in(Beyond::moved, before);

    for (const Vector3 point : {
             Vector3{.x = 2.5F, .y = 2.0F},
             Vector3{.x = 3.0F, .y = 2.0F},
             Vector3{.x = 3.5F, .y = 1.0F},
             Vector3{.x = 3.0F, .y = 3.5F},
         }) {
        const auto as_joined = joined.at(point);
        const auto as_moved = moved.at(placed(Beyond::moved, point));
        CAPTURE(before, point.x, point.y, describe(as_joined), describe(as_moved));
        CHECK(as_joined.at(1) > 16);
        CHECK(matches(as_joined, as_moved));
    }
}

TEST_CASE_METHOD(GpuTest,
                 "a pillar beyond a transformed portal casts the shadow of a virtual light",
                 "[renderer]") {
    auto description = chamber_and_hall(Beyond::moved);
    description.sectors.back().loops.push_back(
        sector("pillar", placed(Beyond::moved,
                                {
                                    {.start = {.x = 6.0F, .y = 1.75F}},
                                    {.start = {.x = 6.0F, .y = 2.25F}},
                                    {.start = {.x = 6.5F, .y = 2.25F}},
                                    {.start = {.x = 6.5F, .y = 1.75F}},
                                }))
            .loops.front());
    const auto map = make_map(with_lights(std::move(description), {chamber_light()}));

    const auto behind = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = 2.0F}));
    const auto beside = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = 3.5F}));

    CAPTURE(describe(behind), describe(beside));
    CHECK(is_black(behind));
    CHECK(beside.at(1) > 32);
}

TEST_CASE_METHOD(
    GpuTest,
    "a pillar between a light and a transformed portal casts its shadow on through the "
    "portal, as if the sector beyond were joined on there",
    "[renderer]") {
    const auto light = GENERATE(chamber_light(), chamber_spot());
    const auto seen_in = [&light](Beyond beyond) {
        auto description = chamber_and_hall(beyond);
        description.sectors.front().loops.push_back(
            block_loop({.x = 2.5F, .y = 1.9F}, {.x = 2.7F, .y = 2.1F}));
        const auto map = make_map(with_lights(std::move(description), {light}));
        return View(map, assets_of(map), "hall", placed(beyond, {.x = 5.0F, .y = 2.0F, .z = 2.5F}),
                    placed(beyond, Angle::degrees(0.0F)), Angle::degrees(-20.0F));
    };
    const auto joined = seen_in(Beyond::joined);
    const auto moved = seen_in(Beyond::moved);

    const auto behind = placed(Beyond::moved, {.x = 8.0F, .y = 2.0F});
    CAPTURE(describe(moved.at(behind)));
    CHECK(is_black(moved.at(behind)));
    for (const Vector3 point : {
             Vector3{.x = 8.0F, .y = 3.2F},
             Vector3{.x = 9.0F, .y = 3.2F},
             Vector3{.x = 12.0F, .y = 3.5F, .z = 1.0F},
         }) {
        const auto as_joined = joined.at(point);
        const auto as_moved = moved.at(placed(Beyond::moved, point));
        CAPTURE(point.x, point.y, point.z, describe(as_joined), describe(as_moved));
        CHECK(as_joined.at(1) > 16);
        CHECK(matches(as_joined, as_moved));
    }
}

TEST_CASE_METHOD(GpuTest,
                 "no light comes through a transformed portal that a wall hides from the light",
                 "[renderer]") {
    auto description = chamber_and_hall(Beyond::moved);
    description.sectors.front().loops.push_back(
        block_loop({.x = 2.5F, .y = 0.5F}, {.x = 2.7F, .y = 3.5F}));
    const auto map = make_map(with_lights(std::move(description), {chamber_light()}));

    for (const auto y : {0.5F, 2.0F, 4.0F}) {
        const auto floor = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = y}));
        CAPTURE(y, describe(floor));
        CHECK(is_black(floor));
    }
}

TEST_CASE_METHOD(GpuTest,
                 "what a light's sector holds past the plane of a transformed portal casts no "
                 "shadow through it",
                 "[renderer]") {
    // The door stands in a block free in the chamber, which runs on past it to a wall that lies
    // nearer the light than the hall's floor does where the light falls.
    auto description = chamber_and_hall(Beyond::moved);
    auto& chamber = description.sectors.front();
    chamber = sector("chamber", {
                                    {.start = {.x = 0.0F, .y = 0.0F}},
                                    {.start = {.x = 7.0F, .y = 0.0F}},
                                    {.start = {.x = 7.0F, .y = 4.0F}},
                                    {.start = {.x = 0.0F, .y = 4.0F}},
                                });
    chamber.loops.push_back(sector("block",
                                   {
                                       {.start = {.x = 4.0F, .y = 0.5F}},
                                       {.start = {.x = 4.0F, .y = 1.0F}, .id = "chamber-door0"},
                                       {.start = {.x = 4.0F, .y = 3.0F}},
                                       {.start = {.x = 4.0F, .y = 3.5F}},
                                       {.start = {.x = 5.0F, .y = 3.5F}},
                                       {.start = {.x = 5.0F, .y = 0.5F}},
                                   })
                                .loops.front());
    const auto map = make_map(with_lights(std::move(description), {chamber_light()}));

    const auto floor = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = 2.0F}));

    CAPTURE(describe(floor));
    CHECK(floor.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest,
                 "a virtual light lights nothing on its own side of the portal's plane, even "
                 "without shadows",
                 "[renderer]") {
    // The yard beyond the chamber's door is an L, whose western arm, from (0, 4) to (4, 8) where it
    // is joined on, lies behind the plane of the door, beside the chamber.
    auto description = chamber_and_hall(Beyond::moved);
    description.sectors.back() = sector(
        "hall", placed(Beyond::moved, {
                                          {.start = {.x = 4.0F, .y = -4.0F}},
                                          {.start = {.x = 12.0F, .y = -4.0F}},
                                          {.start = {.x = 12.0F, .y = 8.0F}},
                                          {.start = {.x = 0.0F, .y = 8.0F}},
                                          {.start = {.x = 0.0F, .y = 4.0F}},
                                          {.start = {.x = 4.0F, .y = 4.0F}},
                                          {.start = {.x = 4.0F, .y = 3.0F}, .id = "hall-door0"},
                                          {.start = {.x = 4.0F, .y = 1.0F}},
                                      }));
    auto light = chamber_light();
    light.shadows = false;
    const auto map = make_map(with_lights(std::move(description), {light}));

    const auto behind = floor_at(map, "hall", placed(Beyond::moved, {.x = 3.0F, .y = 5.0F}));
    // As such a light does, it leaks past the door's sides.
    const auto beyond = floor_at(map, "hall", placed(Beyond::moved, {.x = 5.0F, .y = 5.0F}));

    CAPTURE(describe(behind), describe(beyond));
    CHECK(is_black(behind));
    CHECK(beyond.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest,
                 "what a sector beyond a transformed portal holds behind the portal's plane casts "
                 "no shadow of a virtual light",
                 "[renderer]") {
    // The door opens out of a block that stands free in the hall, whose back, and the hall's west
    // wall behind it, lie between the door and where the light comes through it from.
    auto description = chamber_and_hall(Beyond::moved);
    auto& hall = description.sectors.back();
    hall = sector("hall", placed(Beyond::moved, {
                                                    {.start = {.x = 2.5F, .y = -4.0F}},
                                                    {.start = {.x = 12.0F, .y = -4.0F}},
                                                    {.start = {.x = 12.0F, .y = 8.0F}},
                                                    {.start = {.x = 2.5F, .y = 8.0F}},
                                                }));
    hall.loops.push_back(
        sector("block", placed(Beyond::moved,
                               {
                                   {.start = {.x = 3.5F, .y = 0.0F}},
                                   {.start = {.x = 3.5F, .y = 4.0F}},
                                   {.start = {.x = 4.0F, .y = 4.0F}},
                                   {.start = {.x = 4.0F, .y = 3.0F}, .id = "hall-door0"},
                                   {.start = {.x = 4.0F, .y = 1.0F}},
                                   {.start = {.x = 4.0F, .y = 0.0F}},
                               }))
            .loops.front());
    const auto map = make_map(with_lights(std::move(description), {chamber_light()}));

    const auto beyond = floor_at(map, "hall", placed(Beyond::moved, {.x = 8.0F, .y = 2.0F}));

    CAPTURE(describe(beyond));
    CHECK(beyond.at(1) > 32);
}

namespace {

// Cells 3 m long and 4 m wide in a row from x = 0, each the whole of its own 20 m north of the one
// before, with a door in the east wall of each but the last, through a portal into the next. The
// light hangs in the first, 1 m from its west wall. The point to look at in a cell lies in its
// middle in X.
struct Cells {
    // Where each door is, from its south side to its north.
    std::vector<std::pair<float, float>> doors;
    Vector3 light{.x = 1.0F, .y = 1.0F, .z = 2.0F};

    [[nodiscard]] static std::string name(std::size_t index) {
        return std::format("cell{}", index);
    }

    [[nodiscard]] static Vector3 middle(std::size_t index, float y) {
        return {
            .x = 1.5F + (3.0F * static_cast<float>(index)),
            .y = y + (20.0F * static_cast<float>(index)),
        };
    }

    // The map of the cells, the first with a block in it if one is given.
    [[nodiscard]] wulfhilde::Map map(std::optional<Loop> block = std::nullopt) const {
        wulfhilde::MapDescription description{
            .start = {.sector = name(0), .point = {.x = 1.5F, .y = 2.0F}},
        };
        for (std::size_t index = 0; index <= doors.size(); ++index) {
            const auto west = 3.0F * static_cast<float>(index);
            const auto south = 20.0F * static_cast<float>(index);
            std::vector<WallSpec> walls{
                {.start = {.x = west, .y = south}},
                {.start = {.x = west + 3.0F, .y = south}},
            };
            const auto east_id = std::format("east{}", index);
            const auto west_id = std::format("west{}", index);
            if (index < doors.size()) {
                const auto [from, to] = doors.at(index);
                walls.push_back({.start = {.x = west + 3.0F, .y = south + from}, .id = east_id});
                walls.push_back({.start = {.x = west + 3.0F, .y = south + to}});
                description.portals.push_back({
                    .a = {.id = east_id},
                    .b = {.id = std::format("west{}", index + 1)},
                    .transform = PortalTransformDescription{.translation = {.y = 20.0F}},
                });
            }
            walls.push_back({.start = {.x = west + 3.0F, .y = south + 4.0F}});
            walls.push_back({.start = {.x = west, .y = south + 4.0F}});
            if (index > 0) {
                const auto [from, to] = doors.at(index - 1);
                walls.push_back({.start = {.x = west, .y = south + to}, .id = west_id});
                walls.push_back({.start = {.x = west, .y = south + from}});
            }
            description.sectors.push_back(sector(name(index), walls));
        }
        if (block) {
            description.sectors.front().loops.push_back(std::move(*block));
        }
        return make_map(
            with_lights(std::move(description), {point_light(name(0), light, 100'000.0F)}));
    }
};

// How many of a chain's five cells are lit one after another from the first, all past them being
// black.
std::size_t cells_lit(const wulfhilde::Map& map, const wulfhilde::RendererSettings& settings) {
    std::vector<bool> lit;
    for (std::size_t index = 0; index < 5; ++index) {
        const auto floor = floor_at(map, Cells::name(index), Cells::middle(index, 1.0F), settings);
        const bool is_lit = floor.at(1) > 16;
        CAPTURE(index);
        CHECK((is_lit || is_black(floor)));
        lit.push_back(is_lit);
    }
    CHECK(std::ranges::is_sorted(lit, std::ranges::greater{}));
    return static_cast<std::size_t>(std::ranges::count(lit, true));
}

} // namespace

TEST_CASE_METHOD(GpuTest,
                 "a light shines on through transformed portals as deep as the nested light view "
                 "limit, 2 by default, and stops there",
                 "[renderer]") {
    const Cells cells{.doors = std::vector(4, std::pair{0.25F, 3.75F})};
    const auto map = cells.map();
    const auto limited_to = [](std::size_t limit) {
        auto settings = gpu_test_settings;
        settings.nested_light_view_limit = limit;
        return settings;
    };

    CHECK(cells_lit(map, gpu_test_settings) == 3);
    CHECK(cells_lit(map, limited_to(0)) == 1);
    CHECK(cells_lit(map, limited_to(1)) == 2);
    CHECK(cells_lit(map, limited_to(3)) == 4);
}

TEST_CASE_METHOD(GpuTest,
                 "a pillar casts its shadow on through every transformed portal of a chain",
                 "[renderer]") {
    const Cells cells{.doors = std::vector(2, std::pair{0.25F, 3.75F})};
    // 1 m east of the light, in line with the cells' points to look at.
    const auto map = cells.map(block_loop({.x = 2.0F, .y = 0.9F}, {.x = 2.1F, .y = 1.1F}));

    const auto behind = floor_at(map, Cells::name(2), Cells::middle(2, 1.0F));
    const auto beside = floor_at(map, Cells::name(2), Cells::middle(2, 2.5F));

    CAPTURE(describe(behind), describe(beside));
    CHECK(is_black(behind));
    CHECK(beside.at(1) > 16);
}

TEST_CASE_METHOD(
    GpuTest,
    "a light that has come through one transformed portal shines through the next only "
    "where it came through both",
    "[renderer]") {
    // From the light, 2 m before the first door, the first door's sides let its light reach from
    // y = -0.625 to 2.625 in the last cell's middle, and the second's alone up to y = 4.25.
    const Cells cells{.doors = {{0.5F, 1.5F}, {0.5F, 3.5F}}};
    const auto map = cells.map();

    const auto through_both = floor_at(map, Cells::name(2), Cells::middle(2, 1.5F));
    const auto through_second_alone = floor_at(map, Cells::name(2), Cells::middle(2, 3.4F));

    CAPTURE(describe(through_both), describe(through_second_alone));
    CHECK(through_both.at(1) > 32);
    CHECK(is_black(through_second_alone));
}

TEST_CASE_METHOD(GpuTest,
                 "no light comes through two transformed portals in line with it by a hair's "
                 "breadth",
                 "[renderer]") {
    // Through the first door's north side, the light reaches y = 2.25 at the second, 0.2 mm within
    // it, and y = 2.625 in the last cell's middle.
    const Cells cells{.doors = {{0.5F, 1.5F}, {2.2498F, 3.5F}}};
    const auto map = cells.map();

    for (const auto y : {2.6F, 2.625F, 2.65F}) {
        const auto floor = floor_at(map, Cells::name(2), Cells::middle(2, y));
        CAPTURE(y, describe(floor));
        CHECK(is_black(floor));
    }
}

namespace {

// The space a sector lies in: its own, some that another shares, or some far away, which
// transformed portals lead to.
enum class Space : std::uint8_t { its_own, shared, far_away };

// A hall from (0, 0) to (16, 4) with slabs in its floor, inner sectors as high as it is, in a row
// along its middle from x = 3, each 1 m long and 2 m wide and 1 m from the next. A shed stands
// outside its west wall, or through it where the hall shares its space.
wulfhilde::MapDescription hall_with_slabs(std::size_t count, Space space) {
    wulfhilde::MapDescription description{
        .sectors =
            {
                sector("hall",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 16.0F, .y = 0.0F}},
                           {.start = {.x = 16.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
            },
        .start = {.sector = "hall", .point = {.x = 1.0F, .y = 1.0F}},
    };
    for (std::size_t index = 0; index < count; ++index) {
        const Vector2 from{.x = 3.0F + (2.0F * static_cast<float>(index)), .y = 1.0F};
        const Vector2 to{.x = from.x + 1.0F, .y = 3.0F};
        // The loop round the slab runs the other way from its own, west side first.
        auto hole = block_loop(from, to);
        auto slab = sector(std::format("slab{}", index), {
                                                             {.start = from},
                                                             {.start = {.x = to.x, .y = from.y}},
                                                             {.start = to},
                                                             {.start = {.x = from.x, .y = to.y}},
                                                         });
        auto& sides = slab.loops.front();
        for (std::size_t side = 0; side < sides.size(); ++side) {
            const auto hall_id = std::format("hall{}-{}", index, side);
            const auto slab_id = std::format("slab{}-{}", index, side);
            hole.at(side).id = hall_id;
            sides.at(sides.size() - 1 - side).id = slab_id;
            description.portals.push_back({.a = {.id = hall_id}, .b = {.id = slab_id}});
        }
        description.sectors.front().loops.push_back(std::move(hole));
        description.sectors.push_back(std::move(slab));
    }
    const auto east = space == Space::shared ? 0.2F : -0.2F;
    description.sectors.push_back(sector("shed", {
                                                     {.start = {.x = -3.0F, .y = 3.5F}},
                                                     {.start = {.x = east, .y = 3.5F}},
                                                     {.start = {.x = east, .y = 3.9F}},
                                                     {.start = {.x = -3.0F, .y = 3.9F}},
                                                 }));
    return description;
}

// A yard from (0, 0) to (20, 12) round a hut from (8, 4) to (12, 8), with doors into the hall
// inside: from y = 5 to 7 in its west face and its east, across from each other, and from x = 9 to
// 11 in its south. The hall is as large as the hut, or 2 m longer to the north where it shares the
// yard's space. Far away, it lies 100 m to the east.
wulfhilde::MapDescription yard_and_hut(Space space) {
    auto yard = sector("yard", {
                                   {.start = {.x = 0.0F, .y = 0.0F}},
                                   {.start = {.x = 20.0F, .y = 0.0F}},
                                   {.start = {.x = 20.0F, .y = 12.0F}},
                                   {.start = {.x = 0.0F, .y = 12.0F}},
                               });
    yard.loops.push_back(sector("hut",
                                {
                                    {.start = {.x = 8.0F, .y = 4.0F}},
                                    {.start = {.x = 8.0F, .y = 5.0F}, .id = "yard-west"},
                                    {.start = {.x = 8.0F, .y = 7.0F}},
                                    {.start = {.x = 8.0F, .y = 8.0F}},
                                    {.start = {.x = 12.0F, .y = 8.0F}},
                                    {.start = {.x = 12.0F, .y = 7.0F}, .id = "yard-east"},
                                    {.start = {.x = 12.0F, .y = 5.0F}},
                                    {.start = {.x = 12.0F, .y = 4.0F}},
                                    {.start = {.x = 11.0F, .y = 4.0F}, .id = "yard-south"},
                                    {.start = {.x = 9.0F, .y = 4.0F}},
                                })
                             .loops.front());
    const auto east = space == Space::far_away ? 100.0F : 0.0F;
    const auto north = space == Space::shared ? 10.0F : 8.0F;
    wulfhilde::MapDescription description{
        .sectors =
            {
                std::move(yard),
                sector("hall",
                       {
                           {.start = {.x = east + 8.0F, .y = 4.0F}},
                           {.start = {.x = east + 9.0F, .y = 4.0F}, .id = "hall-south"},
                           {.start = {.x = east + 11.0F, .y = 4.0F}},
                           {.start = {.x = east + 12.0F, .y = 4.0F}},
                           {.start = {.x = east + 12.0F, .y = 5.0F}, .id = "hall-east"},
                           {.start = {.x = east + 12.0F, .y = 7.0F}},
                           {.start = {.x = east + 12.0F, .y = north}},
                           {.start = {.x = east + 8.0F, .y = north}},
                           {.start = {.x = east + 8.0F, .y = 7.0F}, .id = "hall-west"},
                           {.start = {.x = east + 8.0F, .y = 5.0F}},
                       }),
            },
        .portals =
            {
                {.a = {.id = "yard-west"}, .b = {.id = "hall-west"}},
                {.a = {.id = "yard-east"}, .b = {.id = "hall-east"}},
                {.a = {.id = "yard-south"}, .b = {.id = "hall-south"}},
            },
        .start = {.sector = "yard", .point = {.x = 2.0F, .y = 2.0F}},
    };
    if (space == Space::far_away) {
        for (auto& portal : description.portals) {
            portal.transform = PortalTransformDescription{.translation = {.x = east}};
        }
    }
    return description;
}

// A yard from (0, 0) to (20, 12) with a hut in it, whose door, from y = 5 to 7 in its west face,
// leads into a hall that runs on past the hut and out of the yard, sharing its space, to a garden
// east of the yard. A gate in the yard's south side leads to the garden too, if there is one.
wulfhilde::MapDescription yard_and_garden(bool has_gate) {
    auto yard = sector("yard", {
                                   {.start = {.x = 0.0F, .y = 0.0F}},
                                   {.start = {.x = 14.0F, .y = 0.0F}, .id = "yard-gate"},
                                   {.start = {.x = 16.0F, .y = 0.0F}},
                                   {.start = {.x = 20.0F, .y = 0.0F}},
                                   {.start = {.x = 20.0F, .y = 12.0F}},
                                   {.start = {.x = 0.0F, .y = 12.0F}},
                               });
    yard.loops.push_back(sector("hut",
                                {
                                    {.start = {.x = 8.0F, .y = 4.0F}},
                                    {.start = {.x = 8.0F, .y = 5.0F}, .id = "yard-door"},
                                    {.start = {.x = 8.0F, .y = 7.0F}},
                                    {.start = {.x = 8.0F, .y = 8.0F}},
                                    {.start = {.x = 12.0F, .y = 8.0F}},
                                    {.start = {.x = 12.0F, .y = 4.0F}},
                                })
                             .loops.front());
    wulfhilde::MapDescription description{
        .sectors =
            {
                std::move(yard),
                sector("hall",
                       {
                           {.start = {.x = 8.0F, .y = 4.0F}},
                           {.start = {.x = 24.0F, .y = 4.0F}},
                           {.start = {.x = 24.0F, .y = 5.0F}, .id = "hall-garden"},
                           {.start = {.x = 24.0F, .y = 7.0F}},
                           {.start = {.x = 24.0F, .y = 8.0F}},
                           {.start = {.x = 8.0F, .y = 8.0F}},
                           {.start = {.x = 8.0F, .y = 7.0F}, .id = "hall-door"},
                           {.start = {.x = 8.0F, .y = 5.0F}},
                       }),
                sector("garden",
                       {
                           {.start = {.x = 10.0F, .y = -4.0F}},
                           {.start = {.x = 30.0F, .y = -4.0F}},
                           {.start = {.x = 30.0F, .y = 12.0F}},
                           {.start = {.x = 24.0F, .y = 12.0F}},
                           {.start = {.x = 24.0F, .y = 7.0F}, .id = "garden-hall"},
                           {.start = {.x = 24.0F, .y = 5.0F}},
                           {.start = {.x = 24.0F, .y = 0.0F}},
                           {.start = {.x = 16.0F, .y = 0.0F}, .id = "garden-gate"},
                           {.start = {.x = 14.0F, .y = 0.0F}},
                           {.start = {.x = 10.0F, .y = 0.0F}},
                       }),
            },
        .portals =
            {
                {.a = {.id = "yard-door"}, .b = {.id = "hall-door"}},
                {.a = {.id = "hall-garden"}, .b = {.id = "garden-hall"}},
            },
        .start = {.sector = "yard", .point = {.x = 2.0F, .y = 2.0F}},
    };
    if (has_gate) {
        description.portals.push_back({.a = {.id = "yard-gate"}, .b = {.id = "garden-gate"}});
    }
    return description;
}

} // namespace

TEST_CASE_METHOD(GpuTest,
                 "a light falls once on the floor of a sector that it comes back into past inner "
                 "sectors",
                 "[renderer]") {
    const auto count = GENERATE(as<std::size_t>{}, 1, 3);
    auto light = point_light("hall", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 8'000.0F);
    light.shadows = GENERATE(true, false);
    const auto past_the_slabs = [&](Space space) {
        const auto map = make_map(with_lights(hall_with_slabs(count, space), {light}));
        return floor_at(map, "hall", {.x = 10.0F, .y = 2.0F});
    };

    const auto alone = past_the_slabs(Space::its_own);
    const auto shared = past_the_slabs(Space::shared);

    CAPTURE(count, light.shadows, describe(alone), describe(shared));
    CHECK(alone.at(1) > 0);
    CHECK(matches(alone, shared));
}

TEST_CASE_METHOD(GpuTest,
                 "the floor under the eye shows beside an inner sector, whether or not another "
                 "sector shares the space",
                 "[renderer]") {
    const auto light = point_light("hall", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 8'000.0F);
    const auto under_the_eye = [&](Space space) {
        const auto map = make_map(with_lights(hall_with_slabs(1, space), {light}));
        return floor_at(map, "hall", {.x = 2.0F, .y = 2.0F});
    };

    const auto alone = under_the_eye(Space::its_own);
    const auto shared = under_the_eye(Space::shared);

    CAPTURE(describe(alone), describe(shared));
    CHECK(alone.at(1) > 16);
    CHECK(matches(alone, shared));
}

TEST_CASE_METHOD(GpuTest,
                 "a light falls once on what it reaches through more than one door of a hut, "
                 "whatever space lies inside",
                 "[renderer]") {
    auto light = point_light("yard", {.x = 5.0F, .y = 6.0F, .z = 1.5F}, 20'000.0F);
    light.shadows = GENERATE(true, false);
    const auto space = GENERATE(Space::shared, Space::far_away);

    // In at the west door and out at the east.
    const auto past_the_hut = [&](Space inside) {
        const auto map = make_map(with_lights(yard_and_hut(inside), {light}));
        return floor_at(map, "yard", {.x = 14.0F, .y = 6.0F});
    };
    const auto past_its_own = past_the_hut(Space::its_own);
    const auto past = past_the_hut(space);
    CAPTURE(light.shadows, describe(past_its_own), describe(past));
    CHECK(past_its_own.at(1) > 16);
    CHECK(matches(past_its_own, past));

    // In at the west door and the south, whose planes cross.
    light.location.point = {.x = 6.0F, .y = 2.0F, .z = 1.5F};
    const auto in_the_hut = [&](Space inside) {
        const auto map = make_map(with_lights(yard_and_hut(inside), {light}));
        const auto east = inside == Space::far_away ? 100.0F : 0.0F;
        return floor_at(map, "hall", {.x = east + 11.0F, .y = 4.5F});
    };
    const auto in_its_own = in_the_hut(Space::its_own);
    const auto in = in_the_hut(space);
    CAPTURE(describe(in_its_own), describe(in));
    CHECK(in_its_own.at(1) > 16);
    CHECK(matches(in_its_own, in));
}

TEST_CASE_METHOD(GpuTest,
                 "a light that reaches a sector through shared space lights it there though it "
                 "reaches the sector another way too",
                 "[renderer]") {
    auto light = point_light("yard", {.x = 5.0F, .y = 6.0F, .z = 1.5F}, 200'000.0F);
    light.range = 60.0F;
    // Past the hall, in line with the light, the hut's door and the hall's.
    const auto in_the_garden = [&](bool has_gate) {
        const auto map = make_map(with_lights(yard_and_garden(has_gate), {light}));
        return floor_at(map, "garden", {.x = 26.0F, .y = 6.0F});
    };

    const auto one_way = in_the_garden(false);
    const auto two_ways = in_the_garden(true);

    CAPTURE(describe(one_way), describe(two_ways));
    CHECK(one_way.at(1) > 8);
    CHECK(matches(one_way, two_ways));
}

TEST_CASE_METHOD(GpuTest,
                 "a light in a sector that shares space with another spills out of its door into "
                 "the other, and never lights the space they share there",
                 "[renderer]") {
    // The yard, from (0, 0) to (10, 8), has a notch in its north side from x = 4 to 6, down to
    // y = 4, where a hut stands. A door in the hut's south face, from x = 4.5 to 5.5, leads into
    // the hall, a sector from (2, 4) to (8, 7) wider than the hut, which shares the yard's space on
    // either side of it. The light hangs in the hall inside the hut.
    const auto map = make_map(with_lights(
        {
            .sectors =
                {
                    sector("yard",
                           {
                               {.start = {.x = 0.0F, .y = 0.0F}},
                               {.start = {.x = 10.0F, .y = 0.0F}},
                               {.start = {.x = 10.0F, .y = 8.0F}},
                               {.start = {.x = 6.0F, .y = 8.0F}},
                               {.start = {.x = 6.0F, .y = 4.0F}},
                               {.start = {.x = 5.5F, .y = 4.0F}, .id = "yard-door"},
                               {.start = {.x = 4.5F, .y = 4.0F}},
                               {.start = {.x = 4.0F, .y = 4.0F}},
                               {.start = {.x = 4.0F, .y = 8.0F}},
                               {.start = {.x = 0.0F, .y = 8.0F}},
                           }),
                    sector("hall",
                           {
                               {.start = {.x = 2.0F, .y = 4.0F}},
                               {.start = {.x = 4.5F, .y = 4.0F}, .id = "hall-door"},
                               {.start = {.x = 5.5F, .y = 4.0F}},
                               {.start = {.x = 8.0F, .y = 4.0F}},
                               {.start = {.x = 8.0F, .y = 7.0F}},
                               {.start = {.x = 2.0F, .y = 7.0F}},
                           }),
                },
            .portals = {{.a = {.id = "yard-door"}, .b = {.id = "hall-door"}}},
            .start = {.sector = "yard", .point = {.x = 5.0F, .y = 1.0F}},
        },
        {point_light("hall", {.x = 5.0F, .y = 5.5F, .z = 1.5F}, 5'000.0F)}));

    const auto hall_floor = floor_at(map, "hall", {.x = 3.0F, .y = 6.0F});
    const auto spill = floor_at(map, "yard", {.x = 5.0F, .y = 3.0F});
    const auto beside_the_spill = floor_at(map, "yard", {.x = 7.0F, .y = 3.0F});
    const auto shared_space = floor_at(map, "yard", {.x = 3.0F, .y = 6.0F});
    // The hall is lit where it is seen in a view of its own too, from the yard through the door.
    const auto through_the_door =
        View(map, assets_of(map), "yard", {.x = 5.0F, .y = 2.0F, .z = 2.0F}, Angle::degrees(90.0F),
             Angle::degrees(-30.0F))
            .at({.x = 5.0F, .y = 4.6F});

    CAPTURE(describe(hall_floor), describe(through_the_door), describe(spill),
            describe(beside_the_spill), describe(shared_space));
    CHECK(hall_floor.at(1) > 16);
    CHECK(through_the_door.at(1) > 16);
    CHECK(spill.at(1) > 16);
    CHECK(is_black(beside_the_spill));
    CHECK(is_black(shared_space));
}

TEST_CASE_METHOD(GpuTest, "each of a light's light views has a shadow map of its own",
                 "[renderer]") {
    // The start is in a closet that sees no light, so no shadow map is rendered as the map is set.
    auto description = chamber_and_hall(Beyond::moved);
    description.sectors.push_back(sector("closet", {
                                                       {.start = {.x = -4.0F, .y = 0.0F}},
                                                       {.start = {.x = -2.0F, .y = 0.0F}},
                                                       {.start = {.x = -2.0F, .y = 2.0F}},
                                                       {.start = {.x = -4.0F, .y = 2.0F}},
                                                   }));
    description.start = {.sector = "closet", .point = {.x = -3.0F, .y = 1.0F}};
    const auto map = make_map(with_lights(std::move(description), {chamber_light()}));
    auto settings = gpu_test_settings;
    settings.measures_frames = true;
    auto renderer = wulfhilde::Renderer::create_headless(settings);
    require_value(renderer);
    require_value(renderer->set_map(map, assets_of(map)));
    const auto shadow_maps_in = [&](std::string_view sector, Vector3 eye, Angle yaw) {
        const wulfhilde::Camera camera{
            .location =
                {
                    .sector = map.find_sector(sector).value_or(wulfhilde::SectorId(0)),
                    .point = eye,
                },
            .orientation = wulfhilde::Rotation::from_yaw_pitch_roll(yaw, Angle{}, Angle{}),
        };
        const auto measurement = renderer->measure_frame(camera, {.width = 64, .height = 48});
        require_value(measurement);
        return measurement->shadow_maps;
    };

    // Away from the door, from either side of it, and then through it.
    const Vector3 in_chamber{.x = 2.0F, .y = 2.0F, .z = 1.5F};
    CHECK(shadow_maps_in("hall", placed(Beyond::moved, {.x = 6.0F, .y = 2.0F, .z = 1.5F}),
                         placed(Beyond::moved, Angle{})) == 1);
    CHECK(shadow_maps_in("chamber", in_chamber, Angle::degrees(180.0F)) == 1);
    CHECK(shadow_maps_in("chamber", in_chamber, Angle{}) == 0);
}

TEST_CASE_METHOD(GpuTest,
                 "a light has one light view for each opening that it comes out of an inner sector "
                 "by into shared space",
                 "[renderer]") {
    // The start is in the shed, which no light reaches, so no shadow map is rendered as the map is
    // set.
    auto description = hall_with_slabs(1, Space::shared);
    description.start = {.sector = "shed", .point = {.x = -2.0F, .y = 3.7F}};
    const auto map =
        make_map(with_lights(std::move(description),
                             {point_light("hall", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 8'000.0F)}));
    auto settings = gpu_test_settings;
    settings.measures_frames = true;
    settings.shadow_maps_per_frame = std::numeric_limits<std::size_t>::max();
    auto renderer = wulfhilde::Renderer::create_headless(settings);
    require_value(renderer);
    require_value(renderer->set_map(map, assets_of(map)));

    // Seeing the hall, which the light reaches from where it is, and past the slab by its north,
    // east and south sides.
    const auto measurement = renderer->measure_frame(
        {
            .location =
                {
                    .sector = map.find_sector("hall").value_or(wulfhilde::SectorId(0)),
                    .point = {.x = 1.0F, .y = 2.0F, .z = 1.5F},
                },
        },
        {.width = 64, .height = 48});
    require_value(measurement);

    CHECK(measurement->shadow_maps == 4);
}
