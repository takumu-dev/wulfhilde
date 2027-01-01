#include "precondition_test.hpp"
#include <wulfhilde/renderer/renderer.hpp>

#include <cstddef>

void break_precondition() {
    [[maybe_unused]] const auto renderer = wulfhilde::Renderer::create_headless(
        {.shadow_atlas_budget = (std::size_t{6} * 1024 * 1024 * 4) - 1});
}
