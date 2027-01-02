#include "precondition_test.hpp"
#include <wulfhilde/renderer/renderer.hpp>

#include <cstddef>

void break_precondition() {
    // The atlas has room for such a shadow map, so nothing but its resolution is wrong.
    [[maybe_unused]] const auto renderer = wulfhilde::Renderer::create_headless({
        .shadow_atlas_budget = std::size_t{6} * 8192 * 8192 * 4,
        .spot_shadow_resolution = 8192,
    });
}
