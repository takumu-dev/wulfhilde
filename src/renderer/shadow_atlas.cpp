#include "shadow_atlas.hpp"

#include <wulfhilde/renderer/extent.hpp>
#include <wulfhilde/world/ids.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>

namespace wulfhilde::detail {

namespace {

// The most texels a side of the atlas has, which every device takes.
constexpr std::size_t max_side = 4096;

// The size of each layer of an atlas that takes no more than a number of bytes: as wide as the
// fewest of the largest maps that leave it no taller than it may be, and as tall as the bytes
// allow, in whole rows of the smallest maps.
Extent layer_extent(std::size_t budget, std::size_t largest_side, std::size_t smallest_side) {
    const auto texels = budget / smallest_shadow_atlas(1);
    auto width = largest_side;
    while (width < max_side && texels / width > max_side) {
        width *= 2;
    }
    const auto height = std::min(texels / width, max_side) / smallest_side * smallest_side;
    return {.width = width, .height = height};
}

// Whether two runs of a length each, from a start each, overlap.
bool overlap(std::size_t a, std::size_t a_length, std::size_t b, std::size_t b_length) {
    return a < b + b_length && b < a + a_length;
}

} // namespace

ShadowAtlas::ShadowAtlas(std::size_t budget, std::size_t first_side, std::size_t second_side)
    : largest_side_(std::max(first_side, second_side)),
      extent_(layer_extent(budget, largest_side_, std::min(first_side, second_side))) {}

void ShadowAtlas::reset(std::size_t light_count) {
    held_.assign(light_count, std::nullopt);
    wanted_.assign(light_count, 0);
    noted_ = 0;
}

void ShadowAtlas::want(LightId light) { wanted_.at(light.index()) = ++noted_; }

std::optional<ShadowPlace> ShadowAtlas::find(LightId light) const {
    return held_.at(light.index()).transform([](const Held& held) { return held.place; });
}

bool ShadowAtlas::fits_larger(const ShadowPlace& place) const {
    return (place.y / largest_side_ * largest_side_) + largest_side_ <= extent_.height;
}

std::optional<ShadowPlace> ShadowAtlas::place(LightId light, ShadowMapSize size) {
    const auto in_way = [&](const ShadowPlace& place) {
        return [&, place](const std::optional<Held>& held) {
            return held && overlap(place.x, size.side, held->place.x, held->size.side) &&
                   overlap(place.y, size.side, held->place.y, held->size.side) &&
                   overlap(place.layer, size.faces, held->place.layer, held->size.faces);
        };
    };
    // When the light wanted last of those whose maps lie in a place was wanted: 0 if none do.
    const auto last_wanted = [&](const ShadowPlace& place) {
        std::uint64_t last = 0;
        const auto is_in_way = in_way(place);
        for (const auto& [held, wanted] : std::views::zip(held_, wanted_)) {
            if (is_in_way(held)) {
                last = std::max(last, wanted);
            }
        }
        return last;
    };
    // Each place a map of the size may take, one layer after another before the next along, so that
    // maps of one face fill the layers of one place.
    std::optional<ShadowPlace> best;
    std::pair least{wanted_.at(light.index()), false};
    for (std::size_t y = 0; y + size.side <= extent_.height; y += size.side) {
        for (std::size_t x = 0; x + size.side <= extent_.width; x += size.side) {
            for (std::size_t layer = 0; layer + size.faces <= cube_faces; layer += size.faces) {
                const ShadowPlace place{.x = x, .y = y, .layer = layer};
                if (const std::pair cost{last_wanted(place), fits_larger(place)}; cost < least) {
                    best = place;
                    least = cost;
                }
            }
        }
    }
    if (best) {
        std::ranges::replace_if(held_, in_way(*best), std::nullopt);
        held_.at(light.index()) = {.place = *best, .size = size};
    }
    return best;
}

} // namespace wulfhilde::detail
