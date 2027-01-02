// How the renderer shades what its lights can't see: the shadows of point and spot lights, what
// casts them, and when the shadow maps that hold them are rendered.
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

#include <cstddef>
#include <format>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using wulfhilde::Angle;
using wulfhilde::LightDescription;
using wulfhilde::LightType;
using wulfhilde::Vector3;

// The box with a square pillar 0.5 m on a side, from the floor to the ceiling, in its middle.
wulfhilde::MapDescription pillared_box_map() {
    auto description = box_map();
    auto pillar = sector("pillar", {
                                       {.start = {.x = 1.75F, .y = 1.75F}},
                                       {.start = {.x = 1.75F, .y = 2.25F}},
                                       {.start = {.x = 2.25F, .y = 2.25F}},
                                       {.start = {.x = 2.25F, .y = 1.75F}},
                                   });
    description.sectors.front().loops.push_back(pillar.loops.front());
    description.start.point = {.x = 1.0F, .y = 1.0F};
    return description;
}

// A chamber from (0, 0) to (4, 4), with a door from y = 1 to 3 in the wall that it shares with a
// hall from (4, -4) to (12, 8).
wulfhilde::MapDescription chamber_and_hall() {
    return {
        .sectors =
            {
                sector("chamber",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 1.0F}, .id = "chamber-door"},
                           {.start = {.x = 4.0F, .y = 3.0F}},
                           {.start = {.x = 4.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
                sector("hall",
                       {
                           {.start = {.x = 4.0F, .y = -4.0F}},
                           {.start = {.x = 12.0F, .y = -4.0F}},
                           {.start = {.x = 12.0F, .y = 8.0F}},
                           {.start = {.x = 4.0F, .y = 8.0F}},
                           {.start = {.x = 4.0F, .y = 3.0F}, .id = "hall-door"},
                           {.start = {.x = 4.0F, .y = 1.0F}},
                       }),
            },
        .portals = {{.a = {.id = "chamber-door"}, .b = {.id = "hall-door"}}},
        .start = {.sector = "chamber", .point = {.x = 2.0F, .y = 2.0F}},
    };
}

// A point of a sector's floor, seen straight down from 2.5 m above it.
Pixel floor_at(const wulfhilde::Map& map, std::string_view sector, Vector3 point) {
    const View seen(map, assets_of(map), sector, point + Vector3{.z = 2.5F}, Angle{},
                    Angle::degrees(-90.0F));
    return seen.at(point);
}

// Points of the pillared box's floor, seen from a light west of the pillar at (1, 2): one behind
// the pillar, and one beside it.
constexpr Vector3 behind_pillar{.x = 3.0F, .y = 2.0F};
constexpr Vector3 beside_pillar{.x = 3.0F, .y = 3.5F};

} // namespace

TEST_CASE_METHOD(GpuTest, "a pillar casts the shadow of a point light", "[renderer]") {
    const auto map = make_map(with_lights(
        pillared_box_map(), {point_light("box", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 10'000.0F)}));

    const auto behind = floor_at(map, "box", behind_pillar);
    const auto beside = floor_at(map, "box", beside_pillar);

    CAPTURE(describe(behind), describe(beside));
    CHECK(is_black(behind));
    CHECK(beside.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest, "a pillar casts the shadow of a spot light", "[renderer]") {
    // From west of the pillar, over its full height, a spot light points east and down.
    auto light = point_light("box", {.x = 0.5F, .y = 2.0F, .z = 2.0F}, 10'000.0F);
    light.type = LightType::spot;
    light.pitch = Angle::degrees(-35.0F);
    light.inner = Angle::degrees(40.0F);
    light.outer = Angle::degrees(50.0F);
    const auto map = make_map(with_lights(pillared_box_map(), {light}));

    const auto behind = floor_at(map, "box", behind_pillar);
    const auto beside = floor_at(map, "box", beside_pillar);

    CAPTURE(describe(behind), describe(beside));
    CHECK(is_black(behind));
    CHECK(beside.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest, "a pillar casts the shadow of a spot light as wide as half the world",
                 "[renderer]") {
    auto light = point_light("box", {.x = 1.0F, .y = 2.0F, .z = 2.9F}, 10'000.0F);
    light.type = LightType::spot;
    light.pitch = Angle::degrees(-90.0F);
    light.inner = Angle::degrees(80.0F);
    light.outer = Angle::degrees(90.0F);
    const auto map = make_map(with_lights(pillared_box_map(), {light}));

    const auto behind = floor_at(map, "box", behind_pillar);
    const auto beside = floor_at(map, "box", beside_pillar);

    CAPTURE(describe(behind), describe(beside));
    CHECK(is_black(behind));
    CHECK(beside.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest,
                 "a wall casts a shadow on what lies behind it however near the light it is",
                 "[renderer]") {
    // The light hangs half a millimetre from the wall beside the door.
    const auto map = make_map(
        with_lights(chamber_and_hall(),
                    {point_light("chamber", {.x = 3.9995F, .y = 0.5F, .z = 1.5F}, 10'000.0F)}));

    const auto behind = floor_at(map, "hall", {.x = 6.0F, .y = 0.5F});
    const auto before = floor_at(map, "chamber", {.x = 2.0F, .y = 0.5F});

    CAPTURE(describe(behind), describe(before));
    CHECK(is_black(behind));
    CHECK(before.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest, "a light without shadows shines through what stands before it",
                 "[renderer]") {
    auto light = point_light("box", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 10'000.0F);
    light.shadows = false;
    const auto pillared = make_map(with_lights(pillared_box_map(), {light}));
    const auto open = make_map(with_lights(box_map(), {light}));

    const auto through_pillar = floor_at(pillared, "box", behind_pillar);
    const auto in_the_open = floor_at(open, "box", behind_pillar);

    CAPTURE(describe(through_pillar), describe(in_the_open));
    CHECK(matches(through_pillar, in_the_open));
    CHECK(through_pillar.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest, "a surface that a light sees whole casts no shadow on itself",
                 "[renderer]") {
    // Nothing in the box stands before anything else, so shadows change nothing in it, though the
    // light grazes its walls, its floor and its ceiling from wherever it hangs.
    const auto hangs_at = GENERATE(
        Vector3{.x = 2.0F, .y = 2.0F, .z = 1.5F}, Vector3{.x = 0.1F, .y = 2.0F, .z = 1.5F},
        Vector3{.x = 1.0F, .y = 3.0F, .z = 2.9F}, Vector3{.x = 0.3F, .y = 0.3F, .z = 0.2F});
    const auto is_spot = GENERATE(false, true);
    auto light = point_light("box", hangs_at, 5'000.0F);
    if (is_spot) {
        light.type = LightType::spot;
        light.yaw = Angle::degrees(30.0F);
        light.pitch = Angle::degrees(-30.0F);
        light.inner = Angle::degrees(50.0F);
        light.outer = Angle::degrees(60.0F);
    }
    auto shadowless = light;
    shadowless.shadows = false;
    const auto shadowed_map = make_map(with_lights(box_map(), {light}));
    const auto shadowless_map = make_map(with_lights(box_map(), {shadowless}));

    for (const auto& [yaw, pitch] : {
             std::pair{45.0F, 0.0F},
             std::pair{225.0F, 0.0F},
             std::pair{0.0F, 90.0F},
             std::pair{0.0F, -90.0F},
         }) {
        const auto seen = [&](const wulfhilde::Map& map) {
            return View(map, assets_of(map), "box", {.x = 2.0F, .y = 2.0F, .z = 1.5F},
                        Angle::degrees(yaw), Angle::degrees(pitch));
        };
        CAPTURE(hangs_at.x, hangs_at.y, hangs_at.z, is_spot, yaw, pitch);
        CHECK(seen(shadowed_map).largest_difference(seen(shadowless_map)) <= 1);
    }
}

TEST_CASE_METHOD(GpuTest, "a wall's shadow begins at its foot, however the light grazes the wall",
                 "[renderer]") {
    // The light hangs 1 m west of the wall and far along it from its solid end, from y = 0 to 1,
    // whose foot on the hall's side is seen from 30 cm above.
    const auto map = make_map(
        with_lights(chamber_and_hall(),
                    {point_light("chamber", {.x = 3.0F, .y = 3.9F, .z = 2.4F}, 40'000.0F)}));
    const View seen(map, assets_of(map), "hall", {.x = 4.2F, .y = 0.5F, .z = 0.3F}, Angle{},
                    Angle::degrees(-90.0F));

    // Nearer the wall than two texels of the shadow map, its filtering softens the shadow's edge.
    for (const auto y : {0.3F, 0.4F, 0.5F, 0.6F, 0.7F}) {
        const auto at_foot = seen.at({.x = 4.03F, .y = y});
        CAPTURE(y, describe(at_foot));
        CHECK(is_black(at_foot));
    }
}

TEST_CASE_METHOD(GpuTest,
                 "a wall between two sectors casts no shadow on its side that the light sees",
                 "[renderer]") {
    const auto grazing = point_light("chamber", {.x = 3.5F, .y = 3.9F, .z = 2.4F}, 5'000.0F);
    auto shadowless = grazing;
    shadowless.shadows = false;
    const auto shadowed_map = make_map(with_lights(chamber_and_hall(), {grazing}));
    const auto shadowless_map = make_map(with_lights(chamber_and_hall(), {shadowless}));
    const auto seen = [](const wulfhilde::Map& map) {
        return View(map, assets_of(map), "chamber", {.x = 3.0F, .y = 0.5F, .z = 1.5F}, Angle{},
                    Angle{});
    };
    const auto with = seen(shadowed_map);
    const auto without = seen(shadowless_map);

    for (const auto y : {0.1F, 0.3F, 0.5F, 0.7F, 0.9F}) {
        for (const auto z : {1.1F, 1.3F, 1.5F, 1.7F, 1.9F}) {
            const auto pixel = with.at({.x = 4.0F, .y = y, .z = z});
            const auto expected = without.at({.x = 4.0F, .y = y, .z = z});
            CAPTURE(y, z, describe(pixel), describe(expected));
            CHECK(matches(pixel, expected));
        }
    }
}

TEST_CASE_METHOD(GpuTest,
                 "a wall at an angle between two sectors casts no shadow on its foot below a light",
                 "[renderer]") {
    // The wall runs from (4, 0) to (0, 4) with a door in its middle, and the light hangs
    // 30 cm from it, by its end.
    const auto at = [](float along) { return wulfhilde::Vector2{.x = 4.0F - along, .y = along}; };
    const wulfhilde::MapDescription description{
        .sectors =
            {
                sector("near",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = at(0.0F)},
                           {.start = at(1.5F), .id = "near-door"},
                           {.start = at(2.5F)},
                           {.start = at(4.0F)},
                       }),
                sector("far",
                       {
                           {.start = {.x = 4.0F, .y = 4.0F}},
                           {.start = at(4.0F)},
                           {.start = at(2.5F), .id = "far-door"},
                           {.start = at(1.5F)},
                           {.start = at(0.0F)},
                       }),
            },
        .portals = {{.a = {.id = "near-door"}, .b = {.id = "far-door"}}},
        .start = {.sector = "near", .point = {.x = 1.0F, .y = 1.0F}},
    };
    const auto light = point_light("near", {.x = 3.04F, .y = 0.54F, .z = 2.9F}, 20'000.0F);
    auto shadowless = light;
    shadowless.shadows = false;
    const auto shadowed_map = make_map(with_lights(description, {light}));
    const auto shadowless_map = make_map(with_lights(description, {shadowless}));
    const auto seen = [](const wulfhilde::Map& map) {
        return View(map, assets_of(map), "near", {.x = 2.75F, .y = 0.25F, .z = 0.6F},
                    Angle::degrees(45.0F), Angle{});
    };
    const auto with = seen(shadowed_map);
    const auto without = seen(shadowless_map);

    for (int step = 0; step < 60; ++step) {
        const auto along = 0.6F + (0.005F * static_cast<float>(step));
        const Vector3 point{.x = 4.0F - along, .y = along, .z = 0.4F};
        CAPTURE(along, describe(with.at(point)), describe(without.at(point)));
        CHECK(without.at(point).at(1) > 32);
        CHECK(matches(with.at(point), without.at(point)));
    }
}

TEST_CASE_METHOD(GpuTest, "a wall casts a shadow past a sector behind it that its light can't see",
                 "[renderer]") {
    // The light sees the hall through a door to the north. Behind the chamber's wall stands a
    // closet, open to the hall on its far side alone, so the light sees none of it, though it lies
    // on the way to the hall's floor beyond.
    const wulfhilde::MapDescription description{
        .sectors =
            {
                sector("chamber",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 2.5F}, .id = "chamber-door"},
                           {.start = {.x = 4.0F, .y = 3.5F}},
                           {.start = {.x = 4.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
                sector("closet",
                       {
                           {.start = {.x = 4.0F, .y = 0.0F}},
                           {.start = {.x = 5.0F, .y = 0.0F}, .id = "closet-door"},
                           {.start = {.x = 5.0F, .y = 2.0F}},
                           {.start = {.x = 4.0F, .y = 2.0F}},
                       }),
                sector("hall",
                       {
                           {.start = {.x = 5.0F, .y = 0.0F}},
                           {.start = {.x = 12.0F, .y = 0.0F}},
                           {.start = {.x = 12.0F, .y = 8.0F}},
                           {.start = {.x = 4.0F, .y = 8.0F}},
                           {.start = {.x = 4.0F, .y = 3.5F}, .id = "hall-door"},
                           {.start = {.x = 4.0F, .y = 2.5F}},
                           {.start = {.x = 4.0F, .y = 2.0F}},
                           {.start = {.x = 5.0F, .y = 2.0F}, .id = "hall-closet"},
                       }),
            },
        .portals =
            {
                {.a = {.id = "chamber-door"}, .b = {.id = "hall-door"}},
                {.a = {.id = "closet-door"}, .b = {.id = "hall-closet"}},
            },
        .start = {.sector = "chamber", .point = {.x = 2.0F, .y = 2.0F}},
    };
    const auto map = make_map(with_lights(
        description, {point_light("chamber", {.x = 1.0F, .y = 1.0F, .z = 1.5F}, 40'000.0F)}));

    const auto behind = floor_at(map, "hall", {.x = 7.0F, .y = 1.0F});
    const auto through_door = floor_at(map, "hall", {.x = 5.5F, .y = 4.0F});

    CAPTURE(describe(behind), describe(through_door));
    CHECK(is_black(behind));
    CHECK(through_door.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest, "a light shines through an opening as far as the opening's sides let it",
                 "[renderer]") {
    // The light hangs 3 m west of the door, so on the floor 4 m beyond it, its light reaches from
    // y = -0.33 to 4.33.
    const auto map = make_map(
        with_lights(chamber_and_hall(),
                    {point_light("chamber", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 40'000.0F)}));

    const auto within = floor_at(map, "hall", {.x = 8.0F, .y = 4.2F});
    const auto past_the_side = floor_at(map, "hall", {.x = 8.0F, .y = 4.5F});

    CAPTURE(describe(within), describe(past_the_side));
    CHECK(within.at(1) > 32);
    CHECK(is_black(past_the_side));
}

namespace {

// A shed from (0, 0) to (4, 4) open along its whole east side to a yard from (4, 0) to (12, 4),
// with a light in it.
wulfhilde::Map shed_and_yard(wulfhilde::FloorOrCeilingDescription shed_ceiling,
                             wulfhilde::FloorOrCeilingDescription yard_ceiling,
                             Vector3 light_point) {
    wulfhilde::MapDescription description{
        .sectors =
            {
                sector("shed",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 0.0F}, .id = "shed-side"},
                           {.start = {.x = 4.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
                sector("yard",
                       {
                           {.start = {.x = 4.0F, .y = 0.0F}},
                           {.start = {.x = 12.0F, .y = 0.0F}},
                           {.start = {.x = 12.0F, .y = 4.0F}},
                           {.start = {.x = 4.0F, .y = 4.0F}, .id = "yard-side"},
                       }),
            },
        .portals = {{.a = {.id = "shed-side"}, .b = {.id = "yard-side"}}},
        .start = {.sector = "shed", .point = {.x = 2.0F, .y = 2.0F}},
    };
    description.sectors.at(0).ceiling = std::move(shed_ceiling);
    description.sectors.at(1).ceiling = std::move(yard_ceiling);
    return make_map(
        with_lights(std::move(description), {point_light("shed", light_point, 40'000.0F)}));
}

wulfhilde::SkyDescription open_sky() { return {.backdrop = "sky"}; }

} // namespace

TEST_CASE_METHOD(GpuTest, "a sky casts no shadow", "[renderer]") {
    // Both sectors lie open to the sky, 3 m up where they meet, from where the shed's falls toward
    // the yard. The light's way to the yard's far floor leaves the shed through its sky, and comes
    // into the yard through the yard's, 3.25 m up.
    const auto map = shed_and_yard(
        {
            .height = 3.0F,
            .slope = wulfhilde::SlopeDescription{.hinge = "shed-side", .gradient = 0.75F},
            .sky = open_sky(),
        },
        {.height = 3.0F, .sky = open_sky()}, {.x = 0.5F, .y = 2.0F, .z = 5.0F});

    const auto far_floor = floor_at(map, "yard", {.x = 10.5F, .y = 2.0F});

    CAPTURE(describe(far_floor));
    CHECK(far_floor.at(1) > 32);
}

TEST_CASE_METHOD(GpuTest, "a wall above an opening casts a shadow on what lies behind it",
                 "[renderer]") {
    // The shed lies open to a sky 3 m up, and the yard's ceiling is at 6 m, so the yard's wall
    // above the opening faces away from the light. Past it, through the shed's sky, the light would
    // reach the yard's east wall above 4.1 m.
    const auto map =
        shed_and_yard({.height = 3.0F, .sky = open_sky()}, {.height = 6.0F, .material = "ceiling"},
                      {.x = 1.0F, .y = 2.0F, .z = 2.7F});
    const View seen(map, assets_of(map), "yard", {.x = 8.0F, .y = 2.0F, .z = 3.5F}, Angle{},
                    Angle{});

    const auto through_the_opening = seen.at({.x = 12.0F, .y = 2.0F, .z = 3.2F});
    const auto behind_the_wall = seen.at({.x = 12.0F, .y = 2.0F, .z = 4.5F});

    CAPTURE(describe(through_the_opening), describe(behind_the_wall));
    CHECK(through_the_opening.at(1) > 32);
    CHECK(is_black(behind_the_wall));
}

namespace {

// Settings that hold shadow maps of 512 texels on a side, of point and of spot lights alike, in an
// atlas with room for a number of point lights' shadow maps, each of six faces of 4 bytes a texel.
wulfhilde::RendererSettings with_room_for(std::size_t point_lights) {
    return {
        .validation = true,
        .measures_frames = true,
        .shadow_atlas_budget = point_lights * 6 * 512 * 512 * 4,
        .point_shadow_resolution = 512,
        .spot_shadow_resolution = 512,
    };
}

// A map of boxes side by side along X, 5 m from one to the next, named "box0", "box1" and on, which
// no portal joins, starting in the first, with the lights that each holds.
wulfhilde::Map boxes(const std::vector<std::vector<LightDescription>>& lights) {
    wulfhilde::MapDescription description{
        .start = {.sector = "box0", .point = {.x = 2.0F, .y = 2.0F}},
    };
    for (std::size_t index = 0; const auto& lights_of_box : lights) {
        const auto x = 5.0F * static_cast<float>(index);
        const auto id = std::format("box{}", index);
        description.sectors.push_back(sector(id, {
                                                     {.start = {.x = x, .y = 0.0F}},
                                                     {.start = {.x = x + 4.0F, .y = 0.0F}},
                                                     {.start = {.x = x + 4.0F, .y = 4.0F}},
                                                     {.start = {.x = x, .y = 4.0F}},
                                                 }));
        for (auto light : lights_of_box) {
            light.location.sector = id;
            light.location.point.x += x;
            description.lights.push_back(std::move(light));
        }
        ++index;
    }
    return make_map(std::move(description));
}

// A point light a little to one side of the middle of a box.
LightDescription hanging(float x = 1.0F) {
    return point_light("", {.x = x, .y = 2.0F, .z = 2.0F}, 1'000.0F);
}

// Makes a renderer with settings, and sets a map.
wulfhilde::Renderer renderer_of(const wulfhilde::Map& map,
                                const wulfhilde::RendererSettings& settings) {
    auto renderer = wulfhilde::Renderer::create_headless(settings);
    require_value(renderer);
    require_value(renderer->set_map(map, assets_of(map)));
    return *std::move(renderer);
}

// A renderer that measures its frames with a map set.
class Measured {
  public:
    Measured(const wulfhilde::Map& map, const wulfhilde::RendererSettings& settings)
        : map_(&map), renderer_(renderer_of(map, settings)) {}

    // How many shadow maps a frame renders, seen from the middle of a box, facing by a yaw, at a
    // height.
    std::size_t shadow_maps_in(std::size_t box, Angle yaw = Angle{}, float height = 1.5F) {
        const auto id = map_->find_sector(std::format("box{}", box));
        REQUIRE(id.has_value());
        const wulfhilde::Camera camera{
            .location =
                {
                    .sector = id.value_or(wulfhilde::SectorId(0)),
                    .point = {.x = 2.0F + (5.0F * static_cast<float>(box)), .y = 2.0F, .z = height},
                },
            .orientation = wulfhilde::Rotation::from_yaw_pitch_roll(yaw, Angle{}, Angle{}),
        };
        const auto measurement = renderer_.measure_frame(camera, {.width = 64, .height = 48});
        require_value(measurement);
        return measurement->shadow_maps;
    }

  private:
    const wulfhilde::Map* map_;
    wulfhilde::Renderer renderer_;
};

} // namespace

TEST_CASE_METHOD(GpuTest,
                 "the shadow maps in sight from the start position are rendered as the map is set, "
                 "whichever way a frame looks first",
                 "[renderer]") {
    const auto map = boxes({{hanging()}});
    const auto yaw = GENERATE(0.0F, 90.0F, 180.0F);
    Measured measured(map, with_room_for(2));

    CHECK(measured.shadow_maps_in(0, Angle::degrees(yaw)) == 0);
}

TEST_CASE_METHOD(GpuTest,
                 "a shadow map is rendered when its light first comes into sight, and kept",
                 "[renderer]") {
    const auto map = boxes({{hanging()}, {hanging()}});
    Measured measured(map, with_room_for(2));

    CHECK(measured.shadow_maps_in(1) == 1);
    CHECK(measured.shadow_maps_in(1) == 0);
    CHECK(measured.shadow_maps_in(0) == 0);
    CHECK(measured.shadow_maps_in(1) == 0);
}

TEST_CASE_METHOD(GpuTest, "a light without shadows has no shadow map", "[renderer]") {
    auto shadowless = hanging();
    shadowless.shadows = false;
    const auto map = boxes({{}, {shadowless, hanging()}});
    Measured measured(map, with_room_for(2));

    CHECK(measured.shadow_maps_in(1) == 1);
}

TEST_CASE_METHOD(GpuTest,
                 "a frame renders no more shadow maps than its limit, and later frames the rest",
                 "[renderer]") {
    const auto map = boxes({{}, {hanging(0.5F), hanging(1.0F), hanging(1.5F)}});
    auto settings = with_room_for(3);
    settings.shadow_maps_per_frame = 2;
    Measured measured(map, settings);

    CHECK(measured.shadow_maps_in(1) == 2);
    CHECK(measured.shadow_maps_in(1) == 1);
    CHECK(measured.shadow_maps_in(1) == 0);
}

TEST_CASE_METHOD(GpuTest, "setting a map renders every shadow map in sight, whatever the limit",
                 "[renderer]") {
    const auto map = boxes({{hanging(0.5F), hanging(1.0F), hanging(1.5F)}});
    auto settings = with_room_for(3);
    settings.shadow_maps_per_frame = 1;
    Measured measured(map, settings);

    CHECK(measured.shadow_maps_in(0) == 0);
}

TEST_CASE_METHOD(GpuTest, "a full atlas gives up the shadow maps of the lights seen least recently",
                 "[renderer]") {
    const auto map = boxes({{hanging()}, {hanging()}, {hanging()}});
    Measured measured(map, with_room_for(2));

    // The first box's is rendered as the map is set, and the second's takes the empty place.
    CHECK(measured.shadow_maps_in(1) == 1);
    CHECK(measured.shadow_maps_in(0) == 0);
    // The third's takes the place of the second's, seen longer ago than the first's.
    CHECK(measured.shadow_maps_in(2) == 1);
    CHECK(measured.shadow_maps_in(0) == 0);
    CHECK(measured.shadow_maps_in(1) == 1);
}

TEST_CASE_METHOD(GpuTest,
                 "where the atlas can't hold the shadow maps of every light in sight, it keeps the "
                 "nearest lights', frame after frame",
                 "[renderer]") {
    // A light hangs either side of the pillar, with room for one shadow map. The floor behind the
    // pillar from each is as dark as with room for both only while that light keeps its shadows,
    // which the nearer does though the other reaches farther.
    auto near_reaching = point_light("box", {.x = 3.0F, .y = 2.0F, .z = 1.5F}, 1'000.0F);
    near_reaching.range = 8.0F;
    auto far_reaching = point_light("box", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 1'000.0F);
    far_reaching.range = 50.0F;
    const auto map = make_map(with_lights(pillared_box_map(), {far_reaching, near_reaching}));
    const auto seen_from = [&](float x, std::size_t room) {
        auto settings = with_room_for(room);
        settings.pinned_exposure = gpu_test_settings.pinned_exposure;
        return View(map, assets_of(map), "box", {.x = x, .y = 3.5F, .z = 2.5F}, Angle{},
                    Angle::degrees(-90.0F), settings);
    };
    const Vector3 west{.x = 1.0F, .y = 2.0F};
    const Vector3 east{.x = 3.0F, .y = 2.0F};
    // The eye's side, and the floor behind the pillar from the light on that side, then from the
    // other.
    const auto [eye, behind_nearest, behind_other] =
        GENERATE_COPY(std::tuple{3.0F, west, east}, std::tuple{1.0F, east, west});

    const auto with_one = seen_from(eye, 1);
    const auto with_both = seen_from(eye, 2);

    CAPTURE(eye, describe(with_one.at(behind_nearest)), describe(with_both.at(behind_nearest)),
            describe(with_one.at(behind_other)), describe(with_both.at(behind_other)));
    CHECK(matches(with_one.at(behind_nearest), with_both.at(behind_nearest)));
    CHECK(with_one.at(behind_other).at(1) > with_both.at(behind_other).at(1) + 4);
}

TEST_CASE_METHOD(GpuTest, "six spot lights' shadow maps fill the place of a point light's",
                 "[renderer]") {
    std::vector<LightDescription> spots;
    for (std::size_t index = 0; index < 6; ++index) {
        auto spot = hanging(0.5F * static_cast<float>(index + 1));
        spot.type = LightType::spot;
        spot.pitch = Angle::degrees(-90.0F);
        spot.inner = Angle::degrees(50.0F);
        spot.outer = Angle::degrees(60.0F);
        spots.push_back(spot);
    }
    const auto map = boxes({{}, spots, {hanging()}});
    auto settings = with_room_for(1);
    settings.shadow_maps_per_frame = 6;
    Measured measured(map, settings);

    CHECK(measured.shadow_maps_in(1) == 6);
    CHECK(measured.shadow_maps_in(1) == 0);
    CHECK(measured.shadow_maps_in(2) == 1);
    CHECK(measured.shadow_maps_in(1) == 6);
}

TEST_CASE_METHOD(GpuTest, "a spot light's shadow map takes the place of one other, and no more",
                 "[renderer]") {
    auto spot = hanging();
    spot.type = LightType::spot;
    spot.pitch = Angle::degrees(-90.0F);
    spot.inner = Angle::degrees(20.0F);
    spot.outer = Angle::degrees(30.0F);
    // Seven spot lights, one to a box, where six fill the atlas.
    const auto map = boxes({{}, {spot}, {spot}, {spot}, {spot}, {spot}, {spot}, {spot}});
    Measured measured(map, with_room_for(1));
    for (std::size_t box = 1; box <= 7; ++box) {
        REQUIRE(measured.shadow_maps_in(box) == 1);
    }

    for (std::size_t box = 2; box <= 7; ++box) {
        CAPTURE(box);
        CHECK(measured.shadow_maps_in(box) == 0);
    }
    CHECK(measured.shadow_maps_in(1) == 1);
}

TEST_CASE_METHOD(GpuTest,
                 "the shadow map of a spot light wider than 60 degrees takes as much room as a "
                 "point light's",
                 "[renderer]") {
    auto spot = hanging();
    spot.type = LightType::spot;
    spot.pitch = Angle::degrees(-90.0F);
    spot.inner = Angle::degrees(50.0F);
    spot.outer = Angle::degrees(61.0F);
    auto other = spot;
    other.location.point.x = 3.0F;
    const auto map = boxes({{}, {spot, other}});
    Measured measured(map, with_room_for(1));

    CHECK(measured.shadow_maps_in(1) == 1);
    CHECK(measured.shadow_maps_in(1) == 0);
}

TEST_CASE_METHOD(GpuTest, "a map set in place of another casts shadows of its own", "[renderer]") {
    const auto light = point_light("box", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 10'000.0F);
    const auto open = make_map(with_lights(box_map(), {light}));
    const auto pillared = make_map(with_lights(pillared_box_map(), {light}));
    auto renderer = wulfhilde::Renderer::create_headless(gpu_test_settings);
    require_value(renderer);
    require_value(renderer->set_map(open, assets_of(open)));
    require_value(renderer->set_map(pillared, assets_of(pillared)));

    const View seen(*renderer, pillared, "box", behind_pillar + Vector3{.z = 2.5F}, Angle{},
                    Angle::degrees(-90.0F));

    CAPTURE(describe(seen.at(behind_pillar)));
    CHECK(is_black(seen.at(behind_pillar)));
}

TEST_CASE_METHOD(GpuTest,
                 "a light behind the start position, in the sector beyond an opening, is in sight "
                 "from it",
                 "[renderer]") {
    // The start is in the second of two boxes that share a side, and the light in the first, too
    // far from the opening to shine through it.
    wulfhilde::MapDescription description{
        .sectors =
            {
                sector("box0",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 0.0F}, .id = "west"},
                           {.start = {.x = 4.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
                sector("box1",
                       {
                           {.start = {.x = 4.0F, .y = 0.0F}},
                           {.start = {.x = 9.0F, .y = 0.0F}},
                           {.start = {.x = 9.0F, .y = 4.0F}},
                           {.start = {.x = 4.0F, .y = 4.0F}, .id = "east"},
                       }),
            },
        .portals = {{.a = {.id = "west"}, .b = {.id = "east"}}},
        .start = {.sector = "box1", .point = {.x = 7.0F, .y = 2.0F}},
    };
    auto light = point_light("box0", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 1'000.0F);
    light.range = 2.5F;
    const auto map = make_map(with_lights(std::move(description), {light}));
    Measured measured(map, with_room_for(1));

    CHECK(measured.shadow_maps_in(1, Angle::degrees(180.0F)) == 0);
}

TEST_CASE_METHOD(GpuTest,
                 "a light's shadows hold nothing of those of another beside them in the "
                 "atlas",
                 "[renderer]") {
    // The light in the second box hangs in its corner, so near its walls that they would darken
    // whatever of the first box took them for its own.
    const auto light = hanging(2.0F);
    const auto alone = boxes({{light}, {}});
    const auto beside =
        boxes({{light}, {point_light("", {.x = 0.05F, .y = 0.05F, .z = 0.05F}, 1'000.0F)}});
    const auto seen = [](const wulfhilde::Map& map) {
        auto settings = with_room_for(2);
        settings.pinned_exposure = 3.0F;
        auto renderer = wulfhilde::Renderer::create_headless(settings);
        require_value(renderer);
        require_value(renderer->set_map(map, assets_of(map)));
        const View other(*renderer, map, "box1", {.x = 7.0F, .y = 2.0F, .z = 1.5F}, Angle{},
                         Angle{});
        return View(*renderer, map, "box0", {.x = 2.0F, .y = 2.0F, .z = 2.9F}, Angle{},
                    Angle::degrees(-90.0F));
    };

    const auto seen_alone = seen(alone);

    CHECK(seen_alone.at({.x = 2.0F, .y = 2.0F}).at(1) > 32);
    CHECK(seen(beside).largest_difference(seen_alone) == 0);
}

TEST_CASE_METHOD(
    GpuTest, "the start position's shadow maps are rendered under a ceiling too low to stand at",
    "[renderer]") {
    auto description = box_map();
    description.sectors.front().id = "box0";
    description.sectors.front().ceiling.height = 1.2F;
    description.start.sector = "box0";
    const auto map =
        make_map(with_lights(std::move(description),
                             {point_light("box0", {.x = 1.0F, .y = 2.0F, .z = 0.8F}, 1'000.0F)}));
    Measured measured(map, with_room_for(1));

    CHECK(measured.shadow_maps_in(0, Angle{}, 0.6F) == 0);
}

namespace {

// A spot light that points straight down, with a shadow map of one face.
LightDescription hanging_spot(float x) {
    auto spot = hanging(x);
    spot.type = LightType::spot;
    spot.pitch = Angle::degrees(-90.0F);
    spot.inner = Angle::degrees(20.0F);
    spot.outer = Angle::degrees(30.0F);
    return spot;
}

} // namespace

TEST_CASE_METHOD(GpuTest,
                 "the default atlas holds the shadow maps of six point lights and, past them, six "
                 "spot lights, twice as large",
                 "[renderer]") {
    // The spot lights hang farther from the eye than the point lights do.
    std::vector<LightDescription> lights;
    for (std::size_t index = 0; index < 6; ++index) {
        lights.push_back(hanging(1.5F + (0.2F * static_cast<float>(index))));
        lights.push_back(hanging_spot(0.1F + (0.05F * static_cast<float>(index))));
    }
    const auto map = boxes({{}, lights});
    Measured measured(map, {
                               .validation = true,
                               .measures_frames = true,
                               .shadow_maps_per_frame = 12,
                           });

    CHECK(measured.shadow_maps_in(1) == 12);
    CHECK(measured.shadow_maps_in(1) == 0);
}

TEST_CASE_METHOD(GpuTest,
                 "a spot light's shadow map takes the place of four point lights' of half its side",
                 "[renderer]") {
    const auto map = boxes(
        {{}, {hanging(0.5F), hanging(1.0F), hanging(1.5F), hanging(2.5F)}, {hanging_spot(1.0F)}});
    Measured measured(map, {
                               .validation = true,
                               .measures_frames = true,
                               .shadow_atlas_budget = std::size_t{6} * 1024 * 1024 * 4,
                           });

    CHECK(measured.shadow_maps_in(1) == 4);
    CHECK(measured.shadow_maps_in(1) == 0);
    CHECK(measured.shadow_maps_in(2) == 1);
    CHECK(measured.shadow_maps_in(1) == 4);
}

TEST_CASE_METHOD(GpuTest,
                 "what is in sight from the start position is what an eye standing there sees",
                 "[renderer]") {
    // From the floor of the first box, the floor of the second, 1 m up, hides the way into the
    // third, whose ceiling is at 1.4 m. An eye standing in the first sees into it.
    const auto box = [](std::size_t index) {
        const auto x = 4.0F * static_cast<float>(index);
        return sector(std::format("box{}", index),
                      {
                          {.start = {.x = x, .y = 0.0F}},
                          {.start = {.x = x + 4.0F, .y = 0.0F}, .id = std::format("east{}", index)},
                          {.start = {.x = x + 4.0F, .y = 4.0F}},
                          {.start = {.x = x, .y = 4.0F}, .id = std::format("west{}", index)},
                      });
    };
    wulfhilde::MapDescription description{
        .sectors = {box(0), box(1), box(2)},
        .portals =
            {
                {.a = {.id = "east0"}, .b = {.id = "west1"}},
                {.a = {.id = "east1"}, .b = {.id = "west2"}},
            },
        .start = {.sector = "box0", .point = {.x = 2.0F, .y = 2.0F}},
    };
    description.sectors.at(1).floor.height = 1.0F;
    description.sectors.at(2).ceiling.height = 1.4F;
    auto light = point_light("box2", {.x = 10.0F, .y = 2.0F, .z = 0.7F}, 1'000.0F);
    light.range = 1.5F;
    const auto map = make_map(with_lights(std::move(description), {light}));
    Measured measured(map, with_room_for(1));

    CHECK(measured.shadow_maps_in(0) == 0);
}
