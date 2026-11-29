// How the renderer shades point and spot lights: how much light reaches a surface from each, by its
// lumens, its distance, its range, its cone and its colour, and which sectors it reaches through
// the portals of its own.
#include "gpu_test.hpp"
#include <wulfhilde/assets/map_assets.hpp>
#include <wulfhilde/assets/material.hpp>
#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/color.hpp>
#include <wulfhilde/core/rotation.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/renderer/camera.hpp>
#include <wulfhilde/renderer/extent.hpp>
#include <wulfhilde/renderer/image.hpp>
#include <wulfhilde/renderer/renderer.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/map_description.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using wulfhilde::Angle;
using wulfhilde::Color;
using wulfhilde::LightDescription;
using wulfhilde::LightType;
using wulfhilde::Material;
using wulfhilde::Vector2;
using wulfhilde::Vector3;

using Pixel = std::array<std::uint8_t, 4>;

constexpr Color white{.r = 1.0F, .g = 1.0F, .b = 1.0F};
constexpr Color black{};

// The illuminance under which the tests' pinned exposure shows a mid-grey surface as a mid-grey.
constexpr float mid_lux = 250.0F;

constexpr auto pi = std::numbers::pi_v<float>;

// What a white, fully rough dielectric reflects of light falling straight on it, seen straight on,
// per steradian, as glTF's BRDF has it: the diffuse lobe of the 96% that its Fresnel term doesn't
// reflect, and a specular lobe of 4%, whose GGX distribution at a roughness of 1 is 1/π and whose
// visibility is 1/4. A Lambertian white surface reflects 1/π.
constexpr float white_straight_on = (0.96F + (0.04F * 0.25F)) / pi;

// One wall of a sector's loop: where it starts, its material, and its id if it is a side of a
// portal.
struct WallSpec {
    Vector2 start;
    std::string_view material = "wall";
    std::string_view id{};
};

// A sector bounded by a loop of walls, its floor 0 m up and its ceiling 3 m up.
wulfhilde::SectorDescription sector(std::string id, const std::vector<WallSpec>& walls,
                                    std::string floor_material = "floor") {
    wulfhilde::SectorDescription description{
        .id = std::move(id),
        .floor = {.height = 0.0F, .material = std::move(floor_material)},
        .ceiling = {.height = 3.0F, .material = "ceiling"},
        .loops = {{}},
    };
    for (const auto& wall : walls) {
        auto& added = description.loops.front().emplace_back(wulfhilde::WallDescription{
            .start = wall.start,
            .surface = {.material = std::string(wall.material)},
        });
        if (!wall.id.empty()) {
            added.id = std::string(wall.id);
        }
    }
    return description;
}

// The box: a square sector 4 m on a side from (0, 0) to (4, 4), 3 m high, with no ambient light.
// Its floor's material is "floor", its east wall's "east", and every other surface's "wall" or
// "ceiling".
wulfhilde::MapDescription box_map() {
    return {
        .sectors =
            {
                sector("box",
                       {
                           {.start = {.x = 0.0F, .y = 0.0F}},
                           {.start = {.x = 4.0F, .y = 0.0F}, .material = "east"},
                           {.start = {.x = 4.0F, .y = 4.0F}},
                           {.start = {.x = 0.0F, .y = 4.0F}},
                       }),
            },
        .start = {.sector = "box", .point = {.x = 2.0F, .y = 2.0F}},
    };
}

// A point light in a sector, reaching 20 m, far beyond what the tests look at.
LightDescription point_light(std::string sector, Vector3 point, float lumens) {
    return {
        .location = {.sector = std::move(sector), .point = point},
        .lumens = lumens,
        .range = 20.0F,
    };
}

// The lumens of a point light that gives an illuminance to a surface facing it at a distance.
float lumens_for(float lux, float distance) { return lux * 4.0F * pi * distance * distance; }

// A spot light in the box, 1.5 m above the middle of its floor, pointing straight down, as bright
// as a point light that gives the floor below it the tests' mid-grey illuminance, at its full
// level within 20° of its axis and fading to nothing at 30°.
LightDescription downlight() {
    auto light = point_light("box", {.x = 2.0F, .y = 2.0F, .z = 1.5F}, lumens_for(mid_lux, 1.5F));
    light.type = LightType::spot;
    light.pitch = Angle::degrees(-90.0F);
    light.inner = Angle::degrees(20.0F);
    light.outer = Angle::degrees(30.0F);
    return light;
}

// A map with lights added to it.
wulfhilde::MapDescription with_lights(wulfhilde::MapDescription description,
                                      std::vector<LightDescription> lights) {
    description.lights = std::move(lights);
    return description;
}

wulfhilde::Map make_map(wulfhilde::MapDescription description) {
    auto map = wulfhilde::Map::create(std::move(description));
    if (!map) {
        FAIL(std::format("the description has problems:\n{}", map.error()));
    }
    return *std::move(map);
}

// A material of a base colour, fully rough and not metal, without textures.
Material plain(Color color) {
    return {
        .color = {.factor = color},
        .roughness = {.factor = 1.0F},
        .metallic = {.factor = 0.0F},
    };
}

// A black material that glows white at a luminance.
Material glowing(float nits) {
    auto material = plain(black);
    material.emission = wulfhilde::Emission{.nits = nits, .color = white};
    return material;
}

// The assets of a map, every material white but those given.
wulfhilde::MapAssets assets_of(const wulfhilde::Map& map,
                               const std::map<std::string, Material>& materials = {}) {
    wulfhilde::MapAssets assets;
    for (const auto& path : map.materials()) {
        const auto given = materials.find(path);
        assets.materials.push_back(given != materials.end() ? given->second : plain(white));
    }
    return assets;
}

constexpr wulfhilde::Extent image_extent{.width = 128, .height = 128};

// What a camera with a field of view of 90° sees of a map, from a point in a sector, in an image.
class View {
  public:
    View(const wulfhilde::Map& map, const wulfhilde::MapAssets& assets, std::string_view sector,
         Vector3 eye, Angle yaw, Angle pitch)
        : camera_{
              .location =
                  {
                      .sector = map.find_sector(sector).value_or(wulfhilde::SectorId(0)),
                      .point = eye,
                  },
              .orientation =
                  wulfhilde::Rotation::from_yaw_pitch_roll(yaw, pitch, Angle::degrees(0.0F)),
              .vertical_field_of_view = Angle::degrees(90.0F),
          } {
        auto renderer = wulfhilde::Renderer::create_headless(gpu_test_settings);
        require_value(renderer);
        require_value(renderer->set_map(map, assets));
        auto image = renderer->render_image(camera_, image_extent);
        require_value(image);
        image_ = *std::move(image);
    }

    // The pixel a point of the map lies in, projected as the renderer projects it.
    [[nodiscard]] Pixel at(Vector3 point) const {
        const auto relative = wulfhilde::rotate(wulfhilde::inverse(camera_.orientation),
                                                point - camera_.location.point);
        const auto width = static_cast<float>(image_extent.width);
        const auto height = static_cast<float>(image_extent.height);
        const auto vertical = 1.0F / std::tan(camera_.vertical_field_of_view.in_radians() / 2.0F);
        const auto horizontal = vertical * height / width;
        // Forward, left and up are x, y and z in the camera's own axes.
        const auto x = (1.0F - (horizontal * relative.y / relative.x)) * width / 2.0F;
        const auto y = (1.0F - (vertical * relative.z / relative.x)) * height / 2.0F;
        REQUIRE(relative.x > 0.0F);
        REQUIRE((x >= 0.0F && x < width && y >= 0.0F && y < height));
        const auto start =
            ((static_cast<std::size_t>(y) * image_extent.width) + static_cast<std::size_t>(x)) *
            wulfhilde::Image::bytes_per_pixel;
        Pixel pixel{};
        std::ranges::copy(image_.pixels().subspan(start, pixel.size()), pixel.begin());
        return pixel;
    }

  private:
    wulfhilde::Camera camera_;
    wulfhilde::Image image_{{.width = 1, .height = 1}, std::vector<std::uint8_t>(4)};
};

// A point of the box's floor, seen straight down from 1.5 m above its middle.
Pixel box_floor(const wulfhilde::Map& map, const wulfhilde::MapAssets& assets, Vector3 point) {
    const View seen(map, assets, "box", {.x = 2.0F, .y = 2.0F, .z = 1.5F}, Angle::degrees(0.0F),
                    Angle::degrees(-90.0F));
    return seen.at(point);
}

constexpr Vector3 middle_of_floor{.x = 2.0F, .y = 2.0F, .z = 0.0F};

// The middle of the box's floor as it shows glowing at a luminance, under no light.
Pixel glow_at(float nits) {
    const auto map = make_map(box_map());
    return box_floor(map, assets_of(map, {{"floor", glowing(nits)}}), middle_of_floor);
}

std::string describe(const Pixel& pixel) {
    return std::format("({}, {}, {}, {})", pixel.at(0), pixel.at(1), pixel.at(2), pixel.at(3));
}

// Whether two pixels match in every channel, give or take a step of rounding.
bool matches(const Pixel& a, const Pixel& b) {
    return std::ranges::all_of(std::array{0, 1, 2}, [&](std::size_t channel) {
        return std::abs(int{a.at(channel)} - int{b.at(channel)}) <= 1;
    });
}

// Whether a pixel is black in every channel.
bool is_black(const Pixel& pixel) {
    return pixel.at(0) == 0 && pixel.at(1) == 0 && pixel.at(2) == 0;
}

} // namespace

TEST_CASE_METHOD(GpuTest,
                 "a point light gives a surface facing it its lumens over 4 pi, over the square "
                 "of its distance, in lux",
                 "[renderer]") {
    // 1.5 m above the floor, the light gives the floor below it 250 lux, which the white floor
    // reflects toward the eye beside the light at its luminance straight on.
    const auto light =
        point_light("box", {.x = 2.0F, .y = 2.0F, .z = 1.5F}, lumens_for(mid_lux, 1.5F));
    const auto map = make_map(with_lights(box_map(), {light}));

    const auto lit = box_floor(map, assets_of(map), middle_of_floor);
    const auto glow = glow_at(mid_lux * white_straight_on);

    CAPTURE(describe(lit), describe(glow));
    CHECK(matches(lit, glow));
    CHECK(!is_black(lit));
}

TEST_CASE_METHOD(GpuTest,
                 "a point light's light falls off as the inverse square of its distance, "
                 "windowed to nothing at its range",
                 "[renderer]") {
    const auto lit_floor = [](float height, float lumens, float range) {
        auto light = point_light("box", {.x = 2.0F, .y = 2.0F, .z = height}, lumens);
        light.range = range;
        const auto map = make_map(with_lights(box_map(), {light}));
        return box_floor(map, assets_of(map), middle_of_floor);
    };
    // Twice as far, a light four times as bright gives as much light.
    const auto near = lit_floor(1.0F, lumens_for(mid_lux, 1.0F), 20.0F);
    const auto far = lit_floor(2.0F, 4.0F * lumens_for(mid_lux, 1.0F), 20.0F);
    // At half its range, the window leaves (1 - (1/2)⁴)² of the light.
    const auto half_range = lit_floor(1.5F, lumens_for(mid_lux, 1.5F), 3.0F);
    const auto windowed = glow_at(mid_lux * white_straight_on * (15.0F / 16.0F) * (15.0F / 16.0F));
    const auto at_range = lit_floor(1.5F, lumens_for(mid_lux, 1.5F), 1.5F);
    const auto beyond_range = lit_floor(1.5F, lumens_for(mid_lux, 1.5F), 1.25F);

    CAPTURE(describe(near), describe(far), describe(half_range), describe(windowed),
            describe(at_range), describe(beyond_range));
    CHECK(matches(near, far));
    CHECK(matches(half_range, windowed));
    CHECK(is_black(at_range));
    CHECK(is_black(beyond_range));
}

TEST_CASE_METHOD(GpuTest,
                 "every light that reaches a surface adds its light, however many there are",
                 "[renderer]") {
    // Forty lights, each a fortieth as bright, give the light of one, wherever they stand.
    std::vector<LightDescription> lights;
    for (std::size_t i = 0; i < 40; ++i) {
        const auto turn = static_cast<float>(i) * 2.0F * pi / 40.0F;
        lights.push_back(point_light(
            "box",
            {.x = 2.0F + (0.5F * std::cos(turn)), .y = 2.0F + (0.5F * std::sin(turn)), .z = 1.5F},
            lumens_for(mid_lux, 1.5F) / 40.0F));
    }
    const auto many = make_map(with_lights(box_map(), lights));
    // Each light of the ring is as far from the middle of the floor as the others, at the same
    // slant, so one of them alone, forty times as bright, lights it as much.
    auto one_light = lights.front();
    one_light.lumens = lumens_for(mid_lux, 1.5F);
    const auto one = make_map(with_lights(box_map(), {one_light}));

    const auto from_many = box_floor(many, assets_of(many), middle_of_floor);
    const auto from_one = box_floor(one, assets_of(one), middle_of_floor);

    CAPTURE(describe(from_many), describe(from_one));
    CHECK(matches(from_many, from_one));
    CHECK(!is_black(from_one));
}

TEST_CASE_METHOD(GpuTest,
                 "a spot light shines as a point light of its lumens within its inner angle, "
                 "gives no light beyond its outer angle, and fades between",
                 "[renderer]") {
    const auto spot = make_map(with_lights(box_map(), {downlight()}));
    auto as_point = downlight();
    as_point.type = LightType::point;
    const auto point = make_map(with_lights(box_map(), {as_point}));
    const auto dark = make_map(box_map());
    // Points of the floor 10°, 25° and 40° from the axis, seen from the light.
    const auto at_angle = [](float degrees) {
        return Vector3{.x = 2.0F + (1.5F * std::tan(degrees * pi / 180.0F)), .y = 2.0F, .z = 0.0F};
    };

    const auto within = box_floor(spot, assets_of(spot), at_angle(10.0F));
    const auto point_within = box_floor(point, assets_of(point), at_angle(10.0F));
    const auto fading = box_floor(spot, assets_of(spot), at_angle(25.0F));
    const auto point_fading = box_floor(point, assets_of(point), at_angle(25.0F));
    const auto beyond = box_floor(spot, assets_of(spot), at_angle(40.0F));
    const auto dark_beyond = box_floor(dark, assets_of(dark), at_angle(40.0F));

    CAPTURE(describe(within), describe(point_within), describe(fading), describe(point_fading),
            describe(beyond), describe(dark_beyond));
    CHECK(matches(within, point_within));
    CHECK(fading.at(1) + 8 < point_fading.at(1));
    CHECK(fading.at(1) > 8);
    CHECK(matches(beyond, dark_beyond));
}

TEST_CASE_METHOD(GpuTest, "a spot light's axis turns by its yaw and then its pitch", "[renderer]") {
    // Level with the eye in the middle of the box, a spot light pointing east lights the east wall
    // in front of the eye, and one turned to point west leaves it dark.
    const auto east_wall = [](float yaw) {
        auto light = downlight();
        light.yaw = Angle::degrees(yaw);
        light.pitch = Angle::degrees(0.0F);
        const auto map = make_map(with_lights(box_map(), {light}));
        const View seen(map, assets_of(map), "box", {.x = 1.0F, .y = 2.0F, .z = 1.5F},
                        Angle::degrees(0.0F), Angle::degrees(0.0F));
        return seen.at({.x = 4.0F, .y = 2.0F, .z = 1.5F});
    };
    // Pointing down at 45° toward +Y, it lights the floor there, and not the floor toward -Y.
    auto tilted = downlight();
    tilted.yaw = Angle::degrees(90.0F);
    tilted.pitch = Angle::degrees(-45.0F);
    const auto map = make_map(with_lights(box_map(), {tilted}));
    const View seen(map, assets_of(map), "box", {.x = 2.0F, .y = 2.0F, .z = 2.5F},
                    Angle::degrees(0.0F), Angle::degrees(-90.0F));

    const auto pointing_east = east_wall(0.0F);
    const auto pointing_west = east_wall(180.0F);
    const auto toward_plus_y = seen.at({.x = 2.0F, .y = 3.5F, .z = 0.0F});
    const auto toward_minus_y = seen.at({.x = 2.0F, .y = 0.5F, .z = 0.0F});

    CAPTURE(describe(pointing_east), describe(pointing_west), describe(toward_plus_y),
            describe(toward_minus_y));
    CHECK(pointing_east.at(1) > 32);
    CHECK(is_black(pointing_west));
    CHECK(toward_plus_y.at(1) > 32);
    CHECK(is_black(toward_minus_y));
}

TEST_CASE_METHOD(GpuTest,
                 "a light's colour multiplies its light, and a temperature gives it a black "
                 "body's colour",
                 "[renderer]") {
    const auto lit_floor = [](Color color, std::optional<float> temperature) {
        auto light =
            point_light("box", {.x = 2.0F, .y = 2.0F, .z = 1.5F}, lumens_for(mid_lux, 1.5F));
        light.color = color;
        light.temperature = temperature;
        const auto map = make_map(with_lights(box_map(), {light}));
        return box_floor(map, assets_of(map), middle_of_floor);
    };

    const auto red = lit_floor({.r = 1.0F}, std::nullopt);
    const auto warm = lit_floor(white, 2'700.0F);
    const auto cool = lit_floor(white, 12'000.0F);

    CAPTURE(describe(red), describe(warm), describe(cool));
    CHECK(red.at(0) > 32);
    CHECK(red.at(0) > red.at(1) + 32);
    CHECK(red.at(0) > red.at(2) + 32);
    CHECK(warm.at(0) > warm.at(1));
    CHECK(warm.at(1) > warm.at(2) + 16);
    CHECK(cool.at(2) > cool.at(0) + 16);
}

TEST_CASE_METHOD(GpuTest,
                 "a light's light floods from its sector through ordinary portals within its "
                 "range, round corners",
                 "[renderer]") {
    // Three rooms round a corner: the light's room from (0, 0) to (4, 4), a room east of it from
    // (4, 0) to (12, 4) through a doorway from y = 1 to 3, and a room north of that from (4, 4) to
    // (12, 8) through a doorway at its far end, from x = 10 to 11.
    const auto rooms = [](float range) {
        auto light = point_light("west", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 20'000.0F);
        light.range = range;
        return make_map(
            with_lights(
                {
                    .sectors =
                        {
                            sector("west",
                                   {
                                       {.start = {.x = 0.0F, .y = 0.0F}},
                                       {.start = {.x = 4.0F, .y = 0.0F}},
                                       {.start = {.x = 4.0F, .y = 1.0F}, .id = "west-door"},
                                       {.start = {.x = 4.0F, .y = 3.0F}},
                                       {.start = {.x = 4.0F, .y = 4.0F}},
                                       {.start = {.x = 0.0F, .y = 4.0F}},
                                   }),
                            sector("east",
                                   {
                                       {.start = {.x = 4.0F, .y = 0.0F}},
                                       {.start = {.x = 12.0F, .y = 0.0F}},
                                       {.start = {.x = 12.0F, .y = 4.0F}},
                                       {.start = {.x = 11.0F, .y = 4.0F}, .id = "east-north-door"},
                                       {.start = {.x = 10.0F, .y = 4.0F}},
                                       {.start = {.x = 4.0F, .y = 4.0F}},
                                       {.start = {.x = 4.0F, .y = 3.0F}, .id = "east-west-door"},
                                       {.start = {.x = 4.0F, .y = 1.0F}},
                                   }),
                            sector("north",
                                   {
                                       {.start = {.x = 4.0F, .y = 4.0F}},
                                       {.start = {.x = 10.0F, .y = 4.0F}, .id = "north-door"},
                                       {.start = {.x = 11.0F, .y = 4.0F}},
                                       {.start = {.x = 12.0F, .y = 4.0F}},
                                       {.start = {.x = 12.0F, .y = 8.0F}},
                                       {.start = {.x = 4.0F, .y = 8.0F}},
                                   }),
                        },
                    .portals =
                        {
                            {.a = {.id = "west-door"}, .b = {.id = "east-west-door"}},
                            {.a = {.id = "east-north-door"}, .b = {.id = "north-door"}},
                        },
                    .start = {.sector = "north", .point = {.x = 6.0F, .y = 6.0F}},
                },
                {light}));
    };
    // A corner of the north room's floor, seen straight down, 4.6 m from the light through the
    // wall, which the light can't see past the doorways.
    const auto north_floor = [](const wulfhilde::Map& map) {
        const View seen(map, assets_of(map), "north", {.x = 5.0F, .y = 5.5F, .z = 2.5F},
                        Angle::degrees(0.0F), Angle::degrees(-90.0F));
        return seen.at({.x = 4.5F, .y = 4.5F, .z = 0.0F});
    };
    // The north room's doorway lies 9.2 m from the light at its nearest.
    const auto far_enough = rooms(12.0F);
    const auto short_of_the_doorway = rooms(7.0F);

    const auto flooded = north_floor(far_enough);
    const auto beyond_reach = north_floor(short_of_the_doorway);

    CAPTURE(describe(flooded), describe(beyond_reach));
    CHECK(flooded.at(1) > 16);
    CHECK(is_black(beyond_reach));
}

TEST_CASE_METHOD(GpuTest,
                 "a light lights no sector beyond a solid wall, nor beyond an opening it lies "
                 "behind, however near",
                 "[renderer]") {
    // An L of two arms, from (0, 0) to (4, 2) and from (0, 2) to (2, 4), with a doorway from x
    // = 2.5 to 3.5 in the wall where the arms meet, which faces the southern arm, into a room from
    // (2, 2) to (4, 4). Beside the L to the west, behind its solid wall, is a closet from (-2, 0)
    // to (0, 4).
    const auto l_map = [](Vector3 light_point) {
        return make_map(
            with_lights(
                {
                    .sectors =
                        {
                            sector("arms",
                                   {
                                       {.start = {.x = 0.0F, .y = 0.0F}},
                                       {.start = {.x = 4.0F, .y = 0.0F}},
                                       {.start = {.x = 4.0F, .y = 2.0F}},
                                       {.start = {.x = 3.5F, .y = 2.0F}, .id = "arms-door"},
                                       {.start = {.x = 2.5F, .y = 2.0F}},
                                       {.start = {.x = 2.0F, .y = 2.0F}},
                                       {.start = {.x = 2.0F, .y = 4.0F}},
                                       {.start = {.x = 0.0F, .y = 4.0F}},
                                   }),
                            sector("room",
                                   {
                                       {.start = {.x = 2.0F, .y = 2.0F}},
                                       {.start = {.x = 2.5F, .y = 2.0F}, .id = "room-door"},
                                       {.start = {.x = 3.5F, .y = 2.0F}},
                                       {.start = {.x = 4.0F, .y = 2.0F}},
                                       {.start = {.x = 4.0F, .y = 4.0F}},
                                       {.start = {.x = 2.0F, .y = 4.0F}},
                                   }),
                            sector("closet",
                                   {
                                       {.start = {.x = -2.0F, .y = 0.0F}},
                                       {.start = {.x = 0.0F, .y = 0.0F}},
                                       {.start = {.x = 0.0F, .y = 4.0F}},
                                       {.start = {.x = -2.0F, .y = 4.0F}},
                                   }),
                        },
                    .portals = {{.a = {.id = "arms-door"}, .b = {.id = "room-door"}}},
                    .start = {.sector = "arms", .point = {.x = 1.0F, .y = 1.0F}},
                },
                {point_light("arms", light_point, 5'000.0F)}));
    };
    const auto floor_of = [](const wulfhilde::Map& map, std::string_view sector, Vector3 point) {
        const View seen(map, assets_of(map), sector, point + Vector3{.z = 2.5F},
                        Angle::degrees(0.0F), Angle::degrees(-90.0F));
        return seen.at(point);
    };
    // In the southern arm, in front of the doorway, the light reaches the room. In the western arm,
    // behind the doorway's plane, it doesn't, though the room's floor is as near.
    const auto in_front = l_map({.x = 3.0F, .y = 1.0F, .z = 1.5F});
    const auto behind = l_map({.x = 1.0F, .y = 3.0F, .z = 1.5F});

    const auto room_lit = floor_of(in_front, "room", {.x = 3.0F, .y = 3.0F, .z = 0.0F});
    const auto room_unlit = floor_of(behind, "room", {.x = 3.0F, .y = 3.0F, .z = 0.0F});
    const auto closet = floor_of(behind, "closet", {.x = -0.5F, .y = 3.0F, .z = 0.0F});

    CAPTURE(describe(room_lit), describe(room_unlit), describe(closet));
    CHECK(room_lit.at(1) > 16);
    CHECK(is_black(room_unlit));
    CHECK(is_black(closet));
}

TEST_CASE_METHOD(GpuTest,
                 "a light in a sector that shares space with another lights its own sector where "
                 "it is seen in a view of its own, and not the sector it shares space with",
                 "[renderer]") {
    // The yard, from (0, 0) to (10, 8), has a notch in its north side from x = 4 to 6, down to
    // y = 4, where a hut stands. A door in the hut's south face, from x = 4.5 to 5.5, leads into
    // the hall, a room from (2, 4) to (8, 7) wider than the hut, which shares the yard's space on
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
    // From the yard, looking north and down through the door.
    const View seen(map, assets_of(map), "yard", {.x = 5.0F, .y = 2.0F, .z = 2.0F},
                    Angle::degrees(90.0F), Angle::degrees(-30.0F));

    const auto hall_floor = seen.at({.x = 5.0F, .y = 4.6F, .z = 0.0F});
    const auto yard_floor = seen.at({.x = 5.0F, .y = 3.5F, .z = 0.0F});

    CAPTURE(describe(hall_floor), describe(yard_floor));
    CHECK(hall_floor.at(1) > 16);
    CHECK(is_black(yard_floor));
}

TEST_CASE_METHOD(GpuTest,
                 "a light lights no sector beyond a transformed portal, though the sector lies "
                 "within its range in its own coordinates",
                 "[renderer]") {
    // The room, from (0, 0) to (4, 4), has a door in its east wall from y = 1.5 to 2.5. Through a
    // portal that moves it 8 m west, the door opens into the west wall of the annex, from (-4, 0)
    // to (0, 4), which lies just beyond the room's solid west wall. The light hangs in the room,
    // in front of the door and 1.5 m from the annex's floor in the annex's own coordinates.
    const auto map = make_map(with_lights(
        {
            .sectors =
                {
                    sector("room",
                           {
                               {.start = {.x = 0.0F, .y = 0.0F}},
                               {.start = {.x = 4.0F, .y = 0.0F}},
                               {.start = {.x = 4.0F, .y = 1.5F}, .id = "room-door"},
                               {.start = {.x = 4.0F, .y = 2.5F}},
                               {.start = {.x = 4.0F, .y = 4.0F}},
                               {.start = {.x = 0.0F, .y = 4.0F}},
                           }),
                    sector("annex",
                           {
                               {.start = {.x = -4.0F, .y = 0.0F}},
                               {.start = {.x = 0.0F, .y = 0.0F}},
                               {.start = {.x = 0.0F, .y = 4.0F}},
                               {.start = {.x = -4.0F, .y = 4.0F}},
                               {.start = {.x = -4.0F, .y = 2.5F}, .id = "annex-door"},
                               {.start = {.x = -4.0F, .y = 1.5F}},
                           }),
                },
            .portals =
                {
                    {
                        .a = {.id = "room-door"},
                        .b = {.id = "annex-door"},
                        .transform =
                            wulfhilde::PortalTransformDescription{
                                .translation = {.x = -8.0F},
                            },
                    },
                },
            .start = {.sector = "room", .point = {.x = 2.0F, .y = 2.0F}},
        },
        {point_light("room", {.x = 1.0F, .y = 2.0F, .z = 1.5F}, 5'000.0F)}));
    const auto floor_of = [&map](std::string_view sector, Vector3 point) {
        const View seen(map, assets_of(map), sector, point + Vector3{.z = 2.5F},
                        Angle::degrees(0.0F), Angle::degrees(-90.0F));
        return seen.at(point);
    };

    const auto room_floor = floor_of("room", {.x = 1.5F, .y = 2.0F, .z = 0.0F});
    const auto annex_floor = floor_of("annex", {.x = -0.5F, .y = 2.0F, .z = 0.0F});

    CAPTURE(describe(room_floor), describe(annex_floor));
    CHECK(room_floor.at(1) > 16);
    CHECK(is_black(annex_floor));
}
