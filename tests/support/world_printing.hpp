// How Catch2 prints the world's types when a check fails.
//
// Every test file whose checks or captures hold one of them includes this, for the reason
// math_printing.hpp gives.
#pragma once

#include "math_printing.hpp"
#include <wulfhilde/core/id.hpp>
#include <wulfhilde/world/ambient_light.hpp>
#include <wulfhilde/world/exposure.hpp>
#include <wulfhilde/world/light.hpp>
#include <wulfhilde/world/location.hpp>
#include <wulfhilde/world/map_problem.hpp>
#include <wulfhilde/world/opening.hpp>
#include <wulfhilde/world/portal_link.hpp>
#include <wulfhilde/world/sector.hpp>
#include <wulfhilde/world/sky.hpp>
#include <wulfhilde/world/surface.hpp>
#include <wulfhilde/world/surface_ref.hpp>

#include <catch2/catch_tostring.hpp>

#include <format>
#include <string>
#include <utility>
#include <variant>

template <typename Tag> struct Catch::StringMaker<wulfhilde::Id<Tag>> {
    static std::string convert(wulfhilde::Id<Tag> id) { return std::format("#{}", id.index()); }
};

template <> struct Catch::StringMaker<wulfhilde::MapProblem> {
    static std::string convert(const wulfhilde::MapProblem& problem) {
        return std::format("{} [code {}]", problem, std::to_underlying(problem.code));
    }
};

template <> struct Catch::StringMaker<wulfhilde::Surface> {
    static std::string convert(const wulfhilde::Surface& surface) {
        using Catch::StringMaker;
        return std::format("material #{}, offset {}, scale {}, rotation {}",
                           surface.material.index(),
                           StringMaker<wulfhilde::Vector2>::convert(surface.offset),
                           StringMaker<wulfhilde::Vector2>::convert(surface.scale),
                           StringMaker<wulfhilde::Angle>::convert(surface.rotation));
    }
};

template <> struct Catch::StringMaker<wulfhilde::Sky> {
    static std::string convert(const wulfhilde::Sky& sky) {
        return std::format("sky of backdrop #{} at {}", sky.backdrop.index(),
                           sky.nits ? std::format("{} nits", *sky.nits) : "the backdrop's nits");
    }
};

template <> struct Catch::StringMaker<wulfhilde::Cover> {
    static std::string convert(const wulfhilde::Cover& cover) {
        if (const auto* sky = std::get_if<wulfhilde::Sky>(&cover)) {
            return Catch::StringMaker<wulfhilde::Sky>::convert(*sky);
        }
        return Catch::StringMaker<wulfhilde::Surface>::convert(std::get<wulfhilde::Surface>(cover));
    }
};

template <> struct Catch::StringMaker<wulfhilde::AmbientLight> {
    static std::string convert(const wulfhilde::AmbientLight& ambient) {
        return std::format("{} at {} lux",
                           Catch::StringMaker<wulfhilde::Color>::convert(ambient.color),
                           ambient.lux);
    }
};

template <> struct Catch::StringMaker<wulfhilde::Exposure> {
    static std::string convert(const wulfhilde::Exposure& exposure) {
        return std::format("{} to {} EV100, compensated by {} stops", exposure.min, exposure.max,
                           exposure.compensation);
    }
};

template <> struct Catch::StringMaker<wulfhilde::Location> {
    static std::string convert(const wulfhilde::Location& location) {
        return std::format("{} in sector #{}",
                           Catch::StringMaker<wulfhilde::Vector3>::convert(location.point),
                           location.sector.index());
    }
};

template <> struct Catch::StringMaker<wulfhilde::SpotCone> {
    static std::string convert(const wulfhilde::SpotCone& cone) {
        return std::format("cone about yaw {} and pitch {}, from {} to {}",
                           Catch::StringMaker<wulfhilde::Angle>::convert(cone.yaw),
                           Catch::StringMaker<wulfhilde::Angle>::convert(cone.pitch),
                           Catch::StringMaker<wulfhilde::Angle>::convert(cone.inner),
                           Catch::StringMaker<wulfhilde::Angle>::convert(cone.outer));
    }
};

template <> struct Catch::StringMaker<wulfhilde::SurfaceRef> {
    static std::string convert(const wulfhilde::SurfaceRef& surface) {
        if (const auto* floor = std::get_if<wulfhilde::SectorFloor>(&surface)) {
            return std::format("the floor of sector #{}", floor->sector.index());
        }
        if (const auto* ceiling = std::get_if<wulfhilde::SectorCeiling>(&surface)) {
            return std::format("the ceiling of sector #{}", ceiling->sector.index());
        }
        return std::format("wall #{}", std::get<wulfhilde::WallId>(surface).index());
    }
};

template <> struct Catch::StringMaker<wulfhilde::PortalLink> {
    static std::string convert(const wulfhilde::PortalLink& link) {
        return std::format("through portal #{} to wall #{}", link.portal.index(),
                           link.wall.index());
    }
};

template <> struct Catch::StringMaker<wulfhilde::Opening> {
    static std::string convert(const wulfhilde::Opening& opening) {
        return std::format("from {} m to {} m", opening.bottom, opening.top);
    }
};
