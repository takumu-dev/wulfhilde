// Pipelines made from the SPIR-V modules that the build embeds, each over the device's one pipeline
// layout.
#pragma once

#include "device.hpp"
#include "owned_handle.hpp"
#include "vulkan.hpp"
#include <wulfhilde/renderer/device_error.hpp>

#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace wulfhilde::detail {

/// Creates a compute pipeline from an entry point of a SPIR-V module, with the values of its
/// 32-bit specialisation constants, the one with ID `i` taking value `i`.
[[nodiscard]] std::expected<PipelineHandle, DeviceError>
create_compute_pipeline(const Device& device, std::span<const std::uint32_t> spirv,
                        std::string_view entry_point,
                        std::span<const std::uint32_t> specialization_constants = {});

/// What a graphics pipeline that draws triangles into a colour target, or a depth and perhaps
/// stencil target, or both, is made from.
struct GraphicsPipelineDescription {
    /// The SPIR-V module that holds the entry points.
    std::span<const std::uint32_t> spirv;
    std::string_view vertex_entry_point;
    /// The fragment shader, or empty for a pipeline that draws depth alone, without one.
    std::string_view fragment_entry_point{};
    /// The values of the module's 32-bit specialisation constants, the one with ID `i` taking
    /// value `i`, which every stage sees.
    std::span<const std::uint32_t> specialization_constants;
    /// The format of the colour target, drawn into by dynamic rendering, or none for a pipeline
    /// without colour.
    VkFormat color_format = VK_FORMAT_UNDEFINED;
    /// The format of the depth target, or none for a pipeline without depth. Depth is reversed, so
    /// a fragment is drawn where it is greater than what the target holds, and written. Where the
    /// format has stencil too, it is drawn only where the stencil holds the reference set while
    /// drawing.
    VkFormat depth_stencil_format = VK_FORMAT_UNDEFINED;
    /// How many samples each pixel of the targets holds.
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    /// Whether triangles that face away are drawn, which a surface seen from behind isn't. A
    /// triangle faces the eye when its corners run anticlockwise in the image.
    VkCullModeFlags cull_mode = VK_CULL_MODE_NONE;
    /// What a fragment that is drawn does to the stencil, with depth: keeps it as it is, or counts
    /// it up or down.
    VkStencilOp stencil_op = VK_STENCIL_OP_KEEP;
    /// Whether a fragment is drawn whatever depth the target holds, with depth.
    bool ignores_depth = false;
    /// Whether a fragment that is drawn writes its depth, with depth.
    bool writes_depth = true;
    /// Whether a fragment that is drawn writes its colour.
    bool writes_color = true;
    /// How much farther away than it lies a fragment's depth is taken to be: this many times the
    /// most that depth changes from one pixel to the next across its triangle.
    float slope_scaled_bias = 0.0F;
    /// The views that each triangle is drawn into at once, a bit for each layer of the targets, or
    /// none for targets of one layer, without multiview.
    std::uint32_t view_mask = 0;
};

/// Creates a graphics pipeline with no vertex input and no blending, whose viewport and scissor
/// are set when it draws.
[[nodiscard]] std::expected<PipelineHandle, DeviceError>
create_graphics_pipeline(const Device& device, const GraphicsPipelineDescription& description);

} // namespace wulfhilde::detail
