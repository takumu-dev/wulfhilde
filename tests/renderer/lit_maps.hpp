// What the tests of lights and their shadows share: maps of white walls with point and spot lights
// in them, and what a camera sees of them under the tests' pinned exposure.
#pragma once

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
#include <wulfhilde/renderer/renderer_settings.hpp>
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
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A pixel of an image: its red, green, blue and alpha.
using Pixel = std::array<std::uint8_t, 4>;

inline constexpr wulfhilde::Color white{.r = 1.0F, .g = 1.0F, .b = 1.0F};
inline constexpr wulfhilde::Color black{};

// The illuminance under which the tests' pinned exposure shows a mid-grey surface as a mid-grey.
inline constexpr float mid_lux = 250.0F;

inline constexpr auto pi = std::numbers::pi_v<float>;

// One wall of a sector's loop: where it starts, its material, and its id if it is a side of a
// portal.
struct WallSpec {
    wulfhilde::Vector2 start;
    std::string_view material = "wall";
    std::string_view id{};
};

// A sector bounded by a loop of walls, its floor 0 m up and its ceiling 3 m up.
inline wulfhilde::SectorDescription sector(std::string id, const std::vector<WallSpec>& walls,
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
inline wulfhilde::MapDescription box_map() {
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
inline wulfhilde::LightDescription point_light(std::string sector, wulfhilde::Vector3 point,
                                               float lumens) {
    return {
        .location = {.sector = std::move(sector), .point = point},
        .lumens = lumens,
        .range = 20.0F,
    };
}

// The lumens of a point light that gives an illuminance to a surface facing it at a distance.
inline float lumens_for(float lux, float distance) { return lux * 4.0F * pi * distance * distance; }

// A spot light in the box, 1.5 m above the middle of its floor, pointing straight down, as bright
// as a point light that gives the floor below it the tests' mid-grey illuminance, at its full
// level within 20° of its axis and fading to nothing at 30°.
inline wulfhilde::LightDescription downlight() {
    auto light = point_light("box", {.x = 2.0F, .y = 2.0F, .z = 1.5F}, lumens_for(mid_lux, 1.5F));
    light.type = wulfhilde::LightType::spot;
    light.pitch = wulfhilde::Angle::degrees(-90.0F);
    light.inner = wulfhilde::Angle::degrees(20.0F);
    light.outer = wulfhilde::Angle::degrees(30.0F);
    return light;
}

// A map with lights added to it.
inline wulfhilde::MapDescription with_lights(wulfhilde::MapDescription description,
                                             std::vector<wulfhilde::LightDescription> lights) {
    description.lights = std::move(lights);
    return description;
}

inline wulfhilde::Map make_map(wulfhilde::MapDescription description) {
    auto map = wulfhilde::Map::create(std::move(description));
    if (!map) {
        FAIL(std::format("the description has problems:\n{}", map.error()));
    }
    return *std::move(map);
}

// A material of a base colour, fully rough and not metal, without textures.
inline wulfhilde::Material plain(wulfhilde::Color color) {
    return {
        .color = {.factor = color},
        .roughness = {.factor = 1.0F},
        .metallic = {.factor = 0.0F},
    };
}

// The assets of a map, every material white but those given, and every backdrop white.
inline wulfhilde::MapAssets
assets_of(const wulfhilde::Map& map,
          const std::map<std::string, wulfhilde::Material>& materials = {}) {
    wulfhilde::MapAssets assets;
    for (const auto& path : map.materials()) {
        const auto given = materials.find(path);
        assets.materials.push_back(given != materials.end() ? given->second : plain(white));
    }
    if (!map.backdrops().empty()) {
        assets.images.push_back({
            .levels = {{.width = 1, .height = 1, .texels = {255, 255, 255, 255}}},
        });
        assets.backdrops.assign(map.backdrops().size(), {.nits = 1.0F, .image = 0});
    }
    return assets;
}

inline constexpr wulfhilde::Extent image_extent{.width = 128, .height = 128};

// What a camera with a field of view of 90° sees of a map, from a point in a sector, in an image.
class View {
  public:
    // Sees a map that a renderer of its own draws.
    View(const wulfhilde::Map& map, const wulfhilde::MapAssets& assets, std::string_view sector,
         wulfhilde::Vector3 eye, wulfhilde::Angle yaw, wulfhilde::Angle pitch,
         const wulfhilde::RendererSettings& settings = gpu_test_settings)
        : camera_(camera_in(map, sector, eye, yaw, pitch)) {
        auto renderer = wulfhilde::Renderer::create_headless(settings);
        require_value(renderer);
        require_value(renderer->set_map(map, assets));
        see(*renderer);
    }

    // Sees the map that is set in a renderer.
    View(wulfhilde::Renderer& renderer, const wulfhilde::Map& map, std::string_view sector,
         wulfhilde::Vector3 eye, wulfhilde::Angle yaw, wulfhilde::Angle pitch)
        : camera_(camera_in(map, sector, eye, yaw, pitch)) {
        see(renderer);
    }

    // The pixel a point of the map lies in, projected as the renderer projects it.
    [[nodiscard]] Pixel at(wulfhilde::Vector3 point) const {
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

    // The most that any channel of any pixel differs from the same one of another view.
    [[nodiscard]] int largest_difference(const View& other) const {
        int largest = 0;
        for (const auto [a, b] : std::views::zip(image_.pixels(), other.image_.pixels())) {
            largest = std::max(largest, std::abs(int{a} - int{b}));
        }
        return largest;
    }

  private:
    static wulfhilde::Camera camera_in(const wulfhilde::Map& map, std::string_view sector,
                                       wulfhilde::Vector3 eye, wulfhilde::Angle yaw,
                                       wulfhilde::Angle pitch) {
        return {
            .location =
                {
                    .sector = map.find_sector(sector).value_or(wulfhilde::SectorId(0)),
                    .point = eye,
                },
            .orientation = wulfhilde::Rotation::from_yaw_pitch_roll(yaw, pitch, wulfhilde::Angle{}),
            .vertical_field_of_view = wulfhilde::Angle::degrees(90.0F),
        };
    }

    void see(wulfhilde::Renderer& renderer) {
        auto image = renderer.render_image(camera_, image_extent);
        require_value(image);
        image_ = *std::move(image);
    }

    wulfhilde::Camera camera_;
    wulfhilde::Image image_{{.width = 1, .height = 1}, std::vector<std::uint8_t>(4)};
};

// A point of the box's floor, seen straight down from 1.5 m above its middle.
inline Pixel box_floor(const wulfhilde::Map& map, const wulfhilde::MapAssets& assets,
                       wulfhilde::Vector3 point) {
    const View seen(map, assets, "box", {.x = 2.0F, .y = 2.0F, .z = 1.5F},
                    wulfhilde::Angle::degrees(0.0F), wulfhilde::Angle::degrees(-90.0F));
    return seen.at(point);
}

inline constexpr wulfhilde::Vector3 middle_of_floor{.x = 2.0F, .y = 2.0F, .z = 0.0F};

inline std::string describe(const Pixel& pixel) {
    return std::format("({}, {}, {}, {})", pixel.at(0), pixel.at(1), pixel.at(2), pixel.at(3));
}

// Whether two pixels match in every channel, give or take a step of rounding.
inline bool matches(const Pixel& a, const Pixel& b) {
    return std::ranges::all_of(std::array{0, 1, 2}, [&](std::size_t channel) {
        return std::abs(int{a.at(channel)} - int{b.at(channel)}) <= 1;
    });
}

// Whether a pixel is black in every channel.
inline bool is_black(const Pixel& pixel) {
    return pixel.at(0) == 0 && pixel.at(1) == 0 && pixel.at(2) == 0;
}
