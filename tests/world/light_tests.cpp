// A map's point and spot lights: how a map holds them, and each rule their descriptions must keep.
#include <wulfhilde/world/light.hpp>

#include "descriptions.hpp"
#include "world_printing.hpp" // IWYU pragma: keep
#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/color.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/location.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/map_description.hpp>
#include <wulfhilde/world/map_problem.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <format>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using wulfhilde::Angle;
using wulfhilde::Color;
using wulfhilde::LightDescription;
using wulfhilde::LightType;
using wulfhilde::MapDescription;
using wulfhilde::MapProblemCode;
using wulfhilde::Vector3;

namespace {

constexpr auto not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<float>::infinity();

// A point light of 800 lumens reaching 10 m, 2 m up in the middle of the hall.
LightDescription bulb() {
    return {
        .location = {.sector = "hall", .point = {.x = 2.0F, .y = 2.0F, .z = 2.0F}},
        .lumens = 800.0F,
        .range = 10.0F,
    };
}

// A spot light as the bulb, pointing down at 45° toward +Y, at full level within 20° of its axis
// and fading to nothing at 30°.
LightDescription spot() {
    auto light = bulb();
    light.type = LightType::spot;
    light.yaw = Angle::degrees(90.0F);
    light.pitch = Angle::degrees(-45.0F);
    light.inner = Angle::degrees(20.0F);
    light.outer = Angle::degrees(30.0F);
    return light;
}

// The hall with one light.
MapDescription lit_hall(const LightDescription& light) {
    auto description = hall_map();
    description.lights.push_back(light);
    return description;
}

} // namespace

TEST_CASE("a map holds its lights in the order its description lists them, each at its ID",
          "[world]") {
    auto description = doorway_map();
    auto warm = bulb();
    warm.temperature = 2'700.0F;
    warm.shadows = false;
    warm.properties = R"({ "flicker": true })";
    auto red_spot = spot();
    red_spot.location = {.sector = "gallery", .point = {.x = 1.0F, .y = 6.0F, .z = 2.5F}};
    red_spot.color = {.r = 1.0F, .g = 0.25F, .b = 0.0F};
    description.lights = {warm, red_spot};

    const auto map = make_map(description);

    REQUIRE(map.lights().size() == 2);
    const auto& first = map.light(wulfhilde::LightId{0});
    CHECK(first.location == wulfhilde::Location{.sector = wulfhilde::SectorId{0},
                                                .point = {.x = 2.0F, .y = 2.0F, .z = 2.0F}});
    CHECK(first.lumens == 800.0F);
    CHECK(first.range == 10.0F);
    CHECK(first.color == Color::from_temperature(2'700.0F));
    CHECK(!first.shadows);
    CHECK(first.cone == std::nullopt);
    CHECK(first.properties == R"({ "flicker": true })");

    const auto& second = map.light(wulfhilde::LightId{1});
    CHECK(second.location == wulfhilde::Location{.sector = wulfhilde::SectorId{1},
                                                 .point = {.x = 1.0F, .y = 6.0F, .z = 2.5F}});
    CHECK(second.color == Color{.r = 1.0F, .g = 0.25F, .b = 0.0F});
    CHECK(second.shadows);
    CHECK(second.cone == wulfhilde::SpotCone{
                             .yaw = Angle::degrees(90.0F),
                             .pitch = Angle::degrees(-45.0F),
                             .inner = Angle::degrees(20.0F),
                             .outer = Angle::degrees(30.0F),
                         });
    CHECK(second.properties.empty());
    CHECK(&map.lights().back() == &second);
}

TEST_CASE("a map may have no lights, and a light is white by default", "[world]") {
    CHECK(make_map(hall_map()).lights().empty());
    CHECK(make_map(lit_hall(bulb())).lights().front().color ==
          Color{.r = 1.0F, .g = 1.0F, .b = 1.0F});
}

TEST_CASE("a light in a sector that doesn't exist is a problem at its sector", "[world]") {
    auto light = bulb();
    light.location.sector = "yard";

    const auto problem = only_problem_in(lit_hall(light));
    CHECK(problem.code == MapProblemCode::unknown_sector);
    CHECK(problem.pointer == "/lights/0/location/sector");
    CHECK(problem.message == R"(no sector has the id "yard")");
}

TEST_CASE("a light's point beyond the map's bounds is a problem at each coordinate", "[world]") {
    auto light = bulb();
    light.location.point = {.x = 5'000.0F, .y = 2.0F, .z = not_a_number};

    CHECK(problems_in(lit_hall(light)) ==
          std::vector<Problem>{
              {MapProblemCode::coordinate_out_of_range, "/lights/0/location/point/0"},
              {MapProblemCode::coordinate_out_of_range, "/lights/0/location/point/2"},
          });
}

TEST_CASE("a light's point outside its sector, seen from above or below its floor or above its "
          "ceiling, is a problem at the point",
          "[world]") {
    for (const auto& point : {
             Vector3{.x = 5.0F, .y = 2.0F, .z = 2.0F},
             Vector3{.x = 2.0F, .y = -0.5F, .z = 2.0F},
             Vector3{.x = 2.0F, .y = 2.0F, .z = -0.25F},
             Vector3{.x = 2.0F, .y = 2.0F, .z = 3.25F},
         }) {
        CAPTURE(point);
        auto light = bulb();
        light.location.point = point;

        CHECK(problems_in(lit_hall(light)) ==
              std::vector<Problem>{
                  {MapProblemCode::light_outside_sector, "/lights/0/location/point"},
              });
    }
    auto light = bulb();
    light.location.point = {.x = 5.0F, .y = 2.0F, .z = 2.0F};
    CHECK(only_problem_in(lit_hall(light)).message ==
          R"(the light's point, (5, 2, 2), lies outside its sector "hall")");
}

TEST_CASE("a light's point lies between its sector's floor and ceiling where they slope",
          "[world]") {
    // The hall's ceiling, hinged on its south wall at 3 m, falls 0.5 m for each metre north, to
    // 1 m at its north wall; its floor, hinged on its west wall at 0 m, rises 0.25 m for each metre
    // east.
    auto description = hall_map();
    auto& hall = description.sectors.at(0);
    hall.loops.at(0).at(0).id = "hall-south";
    hall.loops.at(0).at(3).id = "hall-west";
    hall.ceiling.slope = wulfhilde::SlopeDescription{.hinge = "hall-south", .gradient = -0.5F};
    hall.floor.slope = wulfhilde::SlopeDescription{.hinge = "hall-west", .gradient = 0.25F};
    const auto problems_at = [&description](Vector3 point) {
        auto light = bulb();
        light.location.point = point;
        auto lit = description;
        lit.lights.push_back(light);
        return problems_in(lit);
    };
    const std::vector<Problem> outside{
        {.code = MapProblemCode::light_outside_sector, .pointer = "/lights/0/location/point"},
    };

    // Under the ceiling near the south wall, and above the floor near the west wall.
    CHECK(problems_at({.x = 0.5F, .y = 0.5F, .z = 2.5F}).empty());
    // Above the ceiling near the north wall, where it is 1.25 m up.
    CHECK(problems_at({.x = 0.5F, .y = 3.5F, .z = 1.5F}) == outside);
    // Below the floor near the east wall, where it is 0.875 m up.
    CHECK(problems_at({.x = 3.5F, .y = 0.5F, .z = 0.5F}) == outside);
    // On the sloped floor itself.
    CHECK(problems_at({.x = 2.0F, .y = 1.0F, .z = 0.5F}).empty());
}

TEST_CASE("a light's point in the hole of an inner loop lies outside its sector", "[world]") {
    auto description = pillared_hall_map();
    auto light = bulb();
    light.location.point = {.x = 1.5F, .y = 1.5F, .z = 1.0F};
    description.lights.push_back(light);

    CHECK(problems_in(description) ==
          std::vector<Problem>{
              {MapProblemCode::light_outside_sector, "/lights/0/location/point"},
          });
}

TEST_CASE("a light's point may lie on its sector's walls, floor and ceiling, and in a concave "
          "sector",
          "[world]") {
    for (const auto& point : {
             Vector3{.x = 4.0F, .y = 2.0F, .z = 1.0F},
             Vector3{.x = 0.0F, .y = 0.0F, .z = 0.0F},
             Vector3{.x = 2.0F, .y = 2.0F, .z = 3.0F},
         }) {
        CAPTURE(point);
        auto light = bulb();
        light.location.point = point;

        CHECK(problems_in(lit_hall(light)).empty());
    }
    auto description = l_shaped_hall_map();
    auto light = bulb();
    light.location.point = {.x = 0.5F, .y = 3.5F, .z = 1.0F};
    description.lights.push_back(light);
    CHECK(problems_in(description).empty());
    description.lights.at(0).location.point = {.x = 3.0F, .y = 3.0F, .z = 1.0F};
    CHECK(problems_in(description) ==
          std::vector<Problem>{
              {MapProblemCode::light_outside_sector, "/lights/0/location/point"},
          });
}

TEST_CASE("a light in a sector whose own loops are a problem isn't also checked for its point",
          "[world]") {
    auto description = lit_hall(bulb());
    description.sectors.at(0).loops.at(0).pop_back();
    description.sectors.at(0).loops.at(0).pop_back();

    CHECK(problems_in(description) == std::vector<Problem>{
                                          {MapProblemCode::too_few_walls, "/sectors/0/loops/0"},
                                      });
}

TEST_CASE("a light's lumens are a problem below 0, or if they aren't a finite number", "[world]") {
    for (const float lumens : {-1.0F, infinity, not_a_number}) {
        CAPTURE(lumens);
        auto light = bulb();
        light.lumens = lumens;

        CHECK(problems_in(lit_hall(light)) ==
              std::vector<Problem>{
                  {MapProblemCode::light_level_out_of_range, "/lights/0/lumens"},
              });
    }
    auto light = spot();
    light.lumens = -1.0F;
    CHECK(only_problem_in(lit_hall(light)).message ==
          "-1 lumens isn't a light level, which is 0 or more");
    light.lumens = 0.0F;
    CHECK(problems_in(lit_hall(light)).empty());
}

TEST_CASE("a light's range is a problem unless it is a finite number above 0", "[world]") {
    for (const float range : {0.0F, -2.0F, infinity, not_a_number}) {
        CAPTURE(range);
        auto light = bulb();
        light.range = range;

        CHECK(problems_in(lit_hall(light)) ==
              std::vector<Problem>{
                  {MapProblemCode::range_out_of_range, "/lights/0/range"},
              });
    }
    auto light = bulb();
    light.range = 0.0F;
    CHECK(only_problem_in(lit_hall(light)).message ==
          "0 m isn't a light's range, which is a distance above 0");
}

TEST_CASE("a light's colour is a problem at each component outside 0 to 1", "[world]") {
    auto light = bulb();
    light.color = {.r = 1.5F, .g = 0.5F, .b = not_a_number};

    CHECK(problems_in(lit_hall(light)) ==
          std::vector<Problem>{
              {MapProblemCode::color_out_of_range, "/lights/0/color/0"},
              {MapProblemCode::color_out_of_range, "/lights/0/color/2"},
          });
}

TEST_CASE("a light's temperature is a problem outside 1,000 to 40,000 K, and its colour then "
          "doesn't apply",
          "[world]") {
    for (const float kelvin : {999.0F, 40'001.0F, not_a_number}) {
        CAPTURE(kelvin);
        auto light = bulb();
        light.temperature = kelvin;

        CHECK(problems_in(lit_hall(light)) ==
              std::vector<Problem>{
                  {MapProblemCode::temperature_out_of_range, "/lights/0/temperature"},
              });
    }
    auto light = bulb();
    light.temperature = 500.0F;
    CHECK(only_problem_in(lit_hall(light)).message ==
          "500 K is outside a colour temperature's range, 1,000 to 40,000 K");

    light.temperature = 1'000.0F;
    light.color = {.r = 2.0F};
    CHECK(problems_in(lit_hall(light)).empty());
    light.temperature = 40'000.0F;
    CHECK(problems_in(lit_hall(light)).empty());
}

TEST_CASE("a spot light's cone is a problem unless its inner angle is from 0 degrees up to its "
          "outer angle, and that is 90 degrees at most",
          "[world]") {
    struct Case {
        float inner;
        float outer;
        std::vector<Problem> problems;
    };

    const auto at = [](const char* name) {
        return Problem{
            .code = MapProblemCode::cone_out_of_range,
            .pointer = std::format("/lights/0/{}", name),
        };
    };
    for (const auto& [inner, outer, problems] : {
             Case{.inner = -1.0F, .outer = 30.0F, .problems = {at("inner")}},
             Case{.inner = not_a_number, .outer = 30.0F, .problems = {at("inner")}},
             Case{.inner = 20.0F, .outer = 91.0F, .problems = {at("outer")}},
             Case{.inner = 20.0F, .outer = not_a_number, .problems = {at("outer")}},
             Case{.inner = 30.0F, .outer = 30.0F, .problems = {at("inner")}},
             Case{.inner = 40.0F, .outer = 30.0F, .problems = {at("inner")}},
             Case{.inner = -5.0F, .outer = 95.0F, .problems = {at("inner"), at("outer")}},
             Case{.inner = 0.0F, .outer = 90.0F, .problems = {}},
             Case{.inner = 0.0F, .outer = 0.5F, .problems = {}},
         }) {
        CAPTURE(inner, outer);
        auto light = spot();
        light.inner = Angle::degrees(inner);
        light.outer = Angle::degrees(outer);

        CHECK(problems_in(lit_hall(light)) == problems);
    }
    const auto message = [](float inner, float outer) {
        auto light = spot();
        light.inner = Angle::degrees(inner);
        light.outer = Angle::degrees(outer);
        return only_problem_in(lit_hall(light)).message;
    };
    CHECK(message(-1.0F, 30.0F) == "a spot light's inner angle, -1°, is below 0°");
    CHECK(message(20.0F, 91.0F) == "a spot light's outer angle, 91°, is above 90°");
    CHECK(message(40.0F, 30.0F) ==
          "a spot light's inner angle, 40°, isn't narrower than its outer angle, 30°");
}

TEST_CASE("a point light's cone doesn't apply, so it isn't checked", "[world]") {
    auto light = bulb();
    light.inner = Angle::degrees(120.0F);
    light.outer = Angle::degrees(-5.0F);

    CHECK(problems_in(lit_hall(light)).empty());
    CHECK(make_map(lit_hall(light)).lights().front().cone == std::nullopt);
}

TEST_CASE("problems in lights come after the portals' and before the start position's, light by "
          "light",
          "[world]") {
    auto description = doorway_map();
    description.portals.at(0).a.id = "front-door";
    auto dim = bulb();
    dim.lumens = -1.0F;
    auto far = bulb();
    far.range = 0.0F;
    description.lights = {dim, far};
    description.start.sector = "yard";

    CHECK(problems_in(description) ==
          std::vector<Problem>{
              {MapProblemCode::unknown_wall, "/portals/0/a/wall"},
              {MapProblemCode::light_level_out_of_range, "/lights/0/lumens"},
              {MapProblemCode::range_out_of_range, "/lights/1/range"},
              {MapProblemCode::unknown_sector, "/start/sector"},
          });
}
