#include "drawing.hpp"

#include "barriers.hpp"
#include "bindless_descriptors.hpp"
#include "buffers.hpp"
#include "device.hpp"
#include "formats.hpp"
#include "light_views.hpp"
#include "memory.hpp"
#include "owned_handle.hpp"
#include "pipelines.hpp"
#include "portal_openings.hpp"
#include "portal_traversal.hpp"
#include "presentation.hpp"
#include "sector_geometry.hpp"
#include "shadow_atlas.hpp"
#include "shadow_maps.hpp"
#include "vulkan.hpp"
#include <wulfhilde/assets/map_assets.hpp>
#include <wulfhilde/assets/material.hpp>
#include <wulfhilde/assets/texture_image.hpp>
#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/assertion.hpp>
#include <wulfhilde/core/color.hpp>
#include <wulfhilde/core/matrix4.hpp>
#include <wulfhilde/core/narrow.hpp>
#include <wulfhilde/core/plane.hpp>
#include <wulfhilde/core/rigid_transform.hpp>
#include <wulfhilde/core/rotation.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/renderer/camera.hpp>
#include <wulfhilde/renderer/device_error.hpp>
#include <wulfhilde/renderer/extent.hpp>
#include <wulfhilde/renderer/frame_measurement.hpp>
#include <wulfhilde/renderer/image.hpp>
#include <wulfhilde/renderer/renderer_settings.hpp>
#include <wulfhilde/world/exposure.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/light.hpp>
#include <wulfhilde/world/location.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/sky.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace wulfhilde::detail {

namespace {

#include "clusters_spirv.h"
#include "culling_spirv.h"
#include "fills_spirv.h"
#include "metering_spirv.h"
#include "openings_spirv.h"
#include "resolve_spirv.h"
#include "sectors_spirv.h"

// The C++ twin of the sector shaders' `ValueShading`.
struct ValueShading {
    float factor = 1.0F;
    DescriptorHandle texture;
    std::uint32_t channel = 0;
};

// The C++ twin of the sector shaders' `MaterialShading`.
struct MaterialShading {
    Color base_color;
    DescriptorHandle color_texture;
    ValueShading roughness;
    ValueShading metallic;
    ValueShading occlusion;
    float occlusion_strength = 0.0F;
    DescriptorHandle normal_texture;
    float normal_scale = 0.0F;
    Color emission;
    DescriptorHandle emission_texture;
    std::uint32_t sky = 0;
};

// The C++ twin of the sector shaders' `SectorShading`.
struct SectorShading {
    Color ambient;
};

// The C++ twin of the view shaders' `ViewShading`, with `Plane` as its twin of theirs.
struct ViewShading {
    Matrix4 view_projection;
    Vector3 eye;
    Plane clip;
    std::array<Vector3, 6> opening{};
    std::uint32_t opening_at_eye = 0;
};

// The C++ twin of the light shaders' `LightShading`, with `Plane` as its twin of theirs.
struct LightShading {
    Vector3 position;
    float range = 0.0F;
    Color intensity;
    Vector3 direction;
    float cone_scale = 0.0F;
    float cone_offset = 1.0F;
    Plane clip;
};

// The C++ twin of the light shaders' `ViewLighting`.
struct ViewLighting {
    Matrix4 view_projection;
    Vector2 focal;
    Vector2 extent;
    std::uint32_t first_light = 0;
    std::uint32_t light_count = 0;
    std::uint32_t first_cluster = 0;
    std::uint32_t sector_words = 0;
};

// The C++ twin of the sector shaders' push constants.
struct SceneConstants {
    std::uint64_t view = 0;
    std::uint64_t vertices = 0;
    std::uint64_t materials = 0;
    std::uint64_t sectors = 0;
    DescriptorHandle texture_sampler;
    DescriptorHandle backdrop_sampler;
    std::uint64_t lighting = 0;
    std::uint64_t lights = 0;
    std::uint64_t view_lights = 0;
    std::uint64_t clusters = 0;
    std::uint64_t light_sectors = 0;
    std::uint64_t shadow_maps = 0;
    std::uint64_t shadow_projections = 0;
    DescriptorHandle shadow_atlas;
    DescriptorHandle shadow_sampler;
};

// The C++ twin of the clustering shader's push constants.
struct ClusteringConstants {
    std::uint64_t views = 0;
    std::uint64_t lights = 0;
    std::uint64_t view_lights = 0;
    std::uint64_t clusters = 0;
};

// The C++ twin of the opening shaders' push constants.
struct OpeningConstants {
    std::uint64_t view = 0;
    std::uint64_t seen_from = 0;
};

// The C++ twin of the fill shaders' `FillShading`.
struct FillShading {
    std::array<Vector3, 6> opening{};
    Color radiance;
    std::uint32_t opening_at_eye = 0;
};

// The C++ twin of the fill shaders' push constants.
struct FillConstants {
    std::uint64_t view = 0;
    std::uint64_t fill = 0;
};

// The C++ twin of the resolve shaders' push constants.
struct ResolveConstants {
    DescriptorHandle scene;
    std::uint64_t ev100 = 0;
};

// The C++ twin of the metering shaders' push constants.
struct MeteringConstants {
    DescriptorHandle scene;
    std::uint64_t histogram = 0;
    std::uint64_t ev100 = 0;
    std::array<std::uint32_t, 2> extent{};
    float min_ev100 = 0.0F;
    float max_ev100 = 0.0F;
    float compensation = 0.0F;
    float blend = 0.0F;
};

// The C++ twin of the culling shader's `SurfaceDraw`.
struct SurfaceDraw {
    std::uint32_t first_vertex = 0;
    std::uint32_t vertex_count = 0;
    Vector3 lowest;
    Vector3 highest;
};

// The C++ twin of the culling shader's `SectorInView`.
struct SectorInView {
    Vector2 window_min;
    Vector2 window_max;
    std::uint32_t first_surface = 0;
    std::uint32_t surface_count = 0;
    std::uint32_t first_candidate = 0;
};

// The C++ twin of the culling shader's `ViewCulling`.
struct ViewCulling {
    Matrix4 view_projection;
    std::uint32_t first_sector = 0;
    std::uint32_t sector_count = 0;
    std::uint32_t first_draw = 0;
    std::uint32_t candidate_count = 0;
};

// The C++ twin of the culling shader's `DrawCommand`, which is Vulkan's own.
struct DrawCommand {
    std::uint32_t vertex_count = 0;
    std::uint32_t instance_count = 0;
    std::uint32_t first_vertex = 0;
    std::uint32_t first_instance = 0;
};

static_assert(sizeof(DrawCommand) == sizeof(VkDrawIndirectCommand));

// The C++ twin of the culling shader's push constants.
struct CullingConstants {
    std::uint64_t views = 0;
    std::uint64_t sectors = 0;
    std::uint64_t surfaces = 0;
    std::uint64_t draws = 0;
    std::uint64_t draw_counts = 0;
};

#include "clusters_layout.hpp" // IWYU pragma: keep
#include "culling_layout.hpp"  // IWYU pragma: keep
#include "fills_layout.hpp"    // IWYU pragma: keep
#include "metering_layout.hpp" // IWYU pragma: keep
#include "openings_layout.hpp" // IWYU pragma: keep
#include "resolve_layout.hpp"  // IWYU pragma: keep
#include "sectors_layout.hpp"  // IWYU pragma: keep

// The bins of the histogram that metering counts pixels into, as the metering shaders have them.
constexpr std::size_t histogram_bins = 256;

// The pixels on each side of the tile that one group of the histogram's shaders counts, as they
// have it.
constexpr std::uint32_t histogram_tile = 16;

// The clusters each view is cut into, how many lights a view may have, and the words of bits for
// them that each cluster takes, as the light shaders have them.
constexpr std::size_t clusters_per_view = std::size_t{16} * 9 * 24;
constexpr std::size_t lights_per_view = 256;
constexpr std::size_t cluster_words = lights_per_view / 32;

// The clusters that one group of the clustering shader takes, as it has it.
constexpr std::uint32_t clustering_group_size = 64;

// The passes a measured frame times, in the order they run. A timestamp is written before the
// first and after each.
constexpr std::array<std::string_view, 6> timed_passes{
    "culling", "clustering", "shadows", "main", "exposure", "resolve",
};

constexpr auto timestamp_count = narrow<std::uint32_t>(timed_passes.size() + 1);

// How many timestamps the pool has room for. Mesa's software driver writes the one after the shadow
// maps once for each of the views they were drawn in, in as many of the pool's places, and crashes
// where the pool has none left. Those after it are then written over with their own.
constexpr auto timestamp_room = timestamp_count + narrow<std::uint32_t>(cube_faces - 1);

VkExtent2D vulkan_extent(Extent extent) {
    return {
        .width = narrow<std::uint32_t>(extent.width),
        .height = narrow<std::uint32_t>(extent.height),
    };
}

void set_viewport(VkCommandBuffer commands, VkExtent2D size) {
    const VkViewport viewport{
        .width = static_cast<float>(size.width),
        .height = static_cast<float>(size.height),
        .maxDepth = 1.0F,
    };
    const VkRect2D scissor{.extent = size};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
}

constexpr BarrierScope color_attachment_write{
    .stages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    .access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
};

// The format a texture image is uploaded in, which decodes its texels as its colour space says
// whenever it is sampled.
VkFormat texture_format(ColorSpace color_space) {
    return color_space == ColorSpace::srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
}

// The image that a material without a colour texture is read through, which changes nothing.
const TextureImage& white_image() {
    static const TextureImage white{
        .color_space = ColorSpace::srgb,
        .levels = {{.width = 1, .height = 1, .texels = {255, 255, 255, 255}}},
    };
    return white;
}

// Makes images on the device and copies their mip chains into them, all in one batch of work,
// leaving each ready for shaders to sample.
std::expected<std::vector<GpuImage>, DeviceError>
upload_textures(Device& device, std::span<const TextureImage* const> images) {
    std::size_t bytes = 0;
    for (const auto* image : images) {
        for (const auto& level : image->levels) {
            bytes += level.texels.size();
        }
    }
    auto staging =
        Buffer::create(device.allocator(), device.get(), bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (!staging) {
        return std::unexpected(std::move(staging).error());
    }

    std::vector<GpuImage> textures;
    textures.reserve(images.size());
    // Each image's copies, one for each level, from where its texels lie in the staging buffer.
    std::vector<std::vector<VkBufferImageCopy>> copies;
    copies.reserve(images.size());
    std::size_t offset = 0;
    for (const auto* image : images) {
        WULFHILDE_ASSERT(!image->levels.empty(), "a texture image has at least one mip level");
        const auto& full = image->levels.front();
        auto texture =
            GpuImage::create(device.allocator(), device.get(), texture_format(image->color_space),
                             {.width = full.width, .height = full.height},
                             flags_of(VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_USAGE_TRANSFER_DST_BIT),
                             VK_SAMPLE_COUNT_1_BIT, narrow<std::uint32_t>(image->levels.size()));
        if (!texture) {
            return std::unexpected(std::move(texture).error());
        }
        textures.push_back(std::move(*texture));

        auto& regions = copies.emplace_back();
        for (std::uint32_t mip = 0; const auto& level : image->levels) {
            std::memcpy(staging->memory().subspan(offset).data(), level.texels.data(),
                        level.texels.size());
            regions.push_back({
                .bufferOffset = offset,
                .imageSubresource =
                    {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .mipLevel = mip,
                        .layerCount = 1,
                    },
                .imageExtent =
                    {
                        .width = narrow<std::uint32_t>(level.width),
                        .height = narrow<std::uint32_t>(level.height),
                        .depth = 1,
                    },
            });
            offset += level.texels.size();
            ++mip;
        }
    }

    constexpr BarrierScope copy_write{
        .stages = VK_PIPELINE_STAGE_2_COPY_BIT,
        .access = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    };
    const auto executed = device.execute([&](VkCommandBuffer commands) {
        for (const auto& [texture, regions] : std::views::zip(textures, copies)) {
            record_image_barrier(commands, texture.get(), VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, no_earlier_work, copy_write);
            vkCmdCopyBufferToImage(commands, staging->get(), texture.get(),
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   narrow<std::uint32_t>(regions.size()), regions.data());
            record_image_barrier(commands, texture.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, copy_write,
                                 {
                                     .stages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                     .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                 });
        }
    });
    if (!executed) {
        return std::unexpected(executed.error());
    }
    return textures;
}

// Makes a sampler that reads textures, filtered trilinearly between mip levels, and anisotropically
// with up to the given number of samples, where more than one. Textures repeat along u, and along v
// as the address mode says.
std::expected<SamplerHandle, DeviceError>
create_texture_sampler(const Device& device, std::size_t anisotropy,
                       VkSamplerAddressMode address_v = VK_SAMPLER_ADDRESS_MODE_REPEAT) {
    const VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = address_v,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .anisotropyEnable = anisotropy > 1 ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = static_cast<float>(anisotropy),
        .maxLod = VK_LOD_CLAMP_NONE,
    };
    VkSampler sampler = VK_NULL_HANDLE;
    if (const auto error = failure(vkCreateSampler(device.get(), &info, nullptr, &sampler),
                                   "creating a sampler of textures")) {
        return std::unexpected(*error);
    }
    return SamplerHandle(device.get(), sampler);
}

// Makes the timestamps that a measured frame writes.
std::expected<QueryPoolHandle, DeviceError> create_timestamps(const Device& device) {
    const VkQueryPoolCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType = VK_QUERY_TYPE_TIMESTAMP,
        .queryCount = timestamp_room,
    };
    VkQueryPool pool = VK_NULL_HANDLE;
    if (const auto error = failure(vkCreateQueryPool(device.get(), &info, nullptr, &pool),
                                   "creating the timestamps that measure a frame")) {
        return std::unexpected(*error);
    }
    return QueryPoolHandle(device.get(), pool);
}

// Writes a timestamp once every command recorded before it is done.
void record_timestamp(VkCommandBuffer commands, VkQueryPool timestamps, std::uint32_t index) {
    if (timestamps != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, timestamps, index);
    }
}

// Writes what the sector shaders read of each of a frame's views, the main view clipping nowhere.
void write_view_shading(const PortalTraversal& traversal, const Buffer& buffer) {
    std::vector<ViewShading> views;
    views.reserve(traversal.views.size());
    for (const auto& view : traversal.views) {
        views.push_back({
            .view_projection = view.view_projection,
            .eye = view.eye,
            .clip = view.clip.value_or(everything_beyond),
            .opening = view.opening,
            .opening_at_eye = view.opening_at_eye ? 1U : 0U,
        });
    }
    WULFHILDE_DEBUG_ASSERT(std::span(views).size_bytes() <= buffer.memory().size(),
                           "the buffer holds the frame's views");
    std::memcpy(buffer.memory().data(), views.data(), std::span(views).size_bytes());
}

// How much of the light arriving from every direction a grey surface reflects, which an opening
// filled flat gives back of its sector's ambient light, as a photographer's grey card does.
constexpr float fill_reflectance = 0.18F;

// Writes what the fill shaders read of each opening that a frame fills flat: the ambient light of
// the sector beyond it, as a grey surface reflects it.
void write_fill_shading(const PortalTraversal& traversal, const Map& map, const Buffer& buffer) {
    if (traversal.fills.empty()) {
        return;
    }
    std::vector<FillShading> fills;
    fills.reserve(traversal.fills.size());
    for (const auto& fill : traversal.fills) {
        const auto& ambient = map.sector(fill.sector).ambient;
        // A uniform environment that gives an illuminance to a surface facing any way has a
        // radiance of that illuminance over pi, of which the surface reflects its share.
        fills.push_back({
            .opening = fill.opening,
            .radiance =
                ambient.color * (ambient.lux * fill_reflectance / std::numbers::pi_v<float>),
            .opening_at_eye = fill.opening_at_eye ? 1U : 0U,
        });
    }
    WULFHILDE_DEBUG_ASSERT(std::span(fills).size_bytes() <= buffer.memory().size(),
                           "the buffer holds the frame's fills");
    std::memcpy(buffer.memory().data(), fills.data(), std::span(fills).size_bytes());
}

// Writes what culling reads for a frame's views and the sectors each sees, given each sector's
// surfaces, and returns each view's culling, with the room its draws take, one after another.
std::vector<ViewCulling> write_culling(const PortalTraversal& traversal,
                                       std::span<const Range> sector_surfaces,
                                       const Buffer& view_buffer, const Buffer& sector_buffer) {
    std::vector<ViewCulling> views;
    views.reserve(traversal.views.size());
    for (const auto& view : traversal.views) {
        views.push_back({.view_projection = view.view_projection});
    }
    // The records come view by view, so each view's sectors, and its draws after them, follow the
    // view before's.
    std::vector<SectorInView> sectors;
    sectors.reserve(traversal.sectors.size());
    std::uint32_t draws = 0;
    for (const auto& record : traversal.sectors) {
        auto& view = views.at(record.view);
        if (view.sector_count == 0) {
            view.first_sector = narrow<std::uint32_t>(sectors.size());
            view.first_draw = draws;
        }
        const auto surfaces = sector_surfaces.subspan(record.sector.index(), 1).front();
        sectors.push_back({
            .window_min = record.window.min,
            .window_max = record.window.max,
            .first_surface = narrow<std::uint32_t>(surfaces.first),
            .surface_count = narrow<std::uint32_t>(surfaces.count),
            .first_candidate = view.candidate_count,
        });
        ++view.sector_count;
        view.candidate_count += narrow<std::uint32_t>(surfaces.count);
        draws += narrow<std::uint32_t>(surfaces.count);
    }
    WULFHILDE_DEBUG_ASSERT(std::span(views).size_bytes() <= view_buffer.memory().size() &&
                               std::span(sectors).size_bytes() <= sector_buffer.memory().size(),
                           "the buffers hold the frame's views and sectors");
    std::memcpy(view_buffer.memory().data(), views.data(), std::span(views).size_bytes());
    std::memcpy(sector_buffer.memory().data(), sectors.data(), std::span(sectors).size_bytes());
    return views;
}

// What the light shaders read of a light in one of its light views: where it is or its image is,
// its intensity in candelas, a point light's lumens spread over the whole sphere, which a spot
// light of the same lumens shares, a spot light's axis and the line its attenuation follows across
// its cone, and the plane its light falls beyond.
LightShading light_shading(const Light& light, const LightView& view) {
    LightShading shading{
        .position = transform_point(view.from_light, light.location.point),
        .range = light.range,
        .intensity = light.color * (light.lumens / (4.0F * std::numbers::pi_v<float>)),
        .clip = view.clip.value_or(everything_beyond),
    };
    if (light.cone) {
        shading.direction = transform_direction(
            view.from_light,
            Rotation::from_yaw_pitch_roll(light.cone->yaw, light.cone->pitch, Angle{}).forward());
        const auto inner = cos(light.cone->inner);
        const auto outer = cos(light.cone->outer);
        shading.cone_scale = 1.0F / std::max(inner - outer, 1e-4F);
        shading.cone_offset = -outer * shading.cone_scale;
    }
    return shading;
}

// Whether one of a light's light views has it where another does, shining the same way.
bool at_same_place(const LightShading& a, const LightShading& b) {
    // Portals may lie a few millimetres off one another, so a light that comes back through them
    // may too. Shading takes a surface nearer a light than a centimetre as a centimetre from it, so
    // lights closer together than that are as good as one.
    constexpr float nearest = 0.01F;
    constexpr float least_turn = 1e-3F;
    return distance(a.position, b.position) < nearest &&
           distance(a.direction, b.direction) < least_turn;
}

// What the shaders read of a map's lights, and what the CPU keeps to choose each view's lights.
struct MapLighting {
    // The light views of every light, in the order of the lights.
    std::vector<LightView> light_views;
    // Each light view's light, as the sectors it holds see it.
    std::vector<LightShading> lights;
    // The first light view that has each one's light at the same place, which may be itself.
    std::vector<std::uint32_t> places;
    // Each light view's bit for each sector it holds, light view by light view, in as many words of
    // 32 as the sectors take, for at least one: shaders may read ahead of the lights a cluster
    // holds, on some devices, so every buffer they index by light view holds one.
    std::vector<std::uint32_t> light_sectors;
    std::uint32_t sector_words = 0;
    // The light views that hold each sector, by the sector's ID.
    std::vector<std::vector<std::uint32_t>> sector_lights;
};

// Floods each of a map's lights through it once, since nothing in it moves, with light views nested
// in each light's own as deep as a limit.
MapLighting light_map(const Map& map, std::size_t nested_limit) {
    std::vector<LightView> light_views;
    for (std::uint32_t index = 0; index < map.lights().size(); ++index) {
        std::ranges::move(flood_light(map, LightId{index}, nested_limit),
                          std::back_inserter(light_views));
    }
    const auto sector_words = (map.sectors().size() + 31) / 32;
    MapLighting lighting{
        .light_views = {},
        .lights = {},
        .places = {},
        .light_sectors =
            std::vector<std::uint32_t>(std::max<std::size_t>(light_views.size(), 1) * sector_words),
        .sector_words = narrow<std::uint32_t>(sector_words),
        .sector_lights = std::vector<std::vector<std::uint32_t>>(map.sectors().size()),
    };
    lighting.lights.reserve(light_views.size());
    lighting.places.reserve(light_views.size());
    for (std::uint32_t index = 0; const auto& light_view : light_views) {
        const auto shading = light_shading(map.light(light_view.light), light_view);
        auto place = index;
        for (const auto& [earlier, light, its_place] :
             std::views::zip(light_views, lighting.lights, lighting.places)) {
            if (earlier.light == light_view.light && at_same_place(light, shading)) {
                place = its_place;
                break;
            }
        }
        lighting.lights.push_back(shading);
        lighting.places.push_back(place);
        for (const auto sector : light_view.sectors) {
            lighting.light_sectors.at((index * sector_words) + (sector.index() / 32)) |=
                1U << (sector.index() % 32);
            lighting.sector_lights.at(sector.index()).push_back(index);
        }
        ++index;
    }
    lighting.light_views = std::move(light_views);
    return lighting;
}

// What a view's projection multiplies a point's distances to the right and down of the eye by,
// over its distance ahead: the lengths of the first two rows of its rotation, which the view turns
// by without scaling.
Vector2 focal_of(const Matrix4& view_projection) {
    const auto& [x, y, z, w] = view_projection.columns;
    return {
        .x = length(Vector3{.x = x.x, .y = y.x, .z = z.x}),
        .y = length(Vector3{.x = x.y, .y = y.y, .z = z.y}),
    };
}

// How far a light's range falls short of an eye, in metres: less than 0 within it.
float shortfall(const LightShading& light, const Vector3& eye) {
    return length(light.position - eye) - light.range;
}

// The lights that each of a frame's views may see, by the indices of their light views, given the
// light views that hold each sector: each that holds any of the view's sectors, or of more than a
// view may have, those whose range reaches nearest its eye.
std::vector<std::vector<std::uint32_t>>
lights_of_views(const PortalTraversal& traversal,
                std::span<const std::vector<std::uint32_t>> sector_lights,
                std::span<const LightShading> lights) {
    std::vector<std::vector<std::uint32_t>> lights_of_view(traversal.views.size());
    // The view each light view was last taken into, so that each view takes it once.
    std::vector<std::size_t> taken_into(lights.size(), std::numeric_limits<std::size_t>::max());
    for (const auto& record : traversal.sectors) {
        for (const auto light : sector_lights.subspan(record.sector.index(), 1).front()) {
            if (std::exchange(taken_into.at(light), record.view) != record.view) {
                lights_of_view.at(record.view).push_back(light);
            }
        }
    }
    for (const auto& [view, taken] : std::views::zip(traversal.views, lights_of_view)) {
        if (taken.size() > lights_per_view) {
            std::ranges::nth_element(
                taken, taken.begin() + lights_per_view, {}, [&](std::uint32_t light) {
                    return shortfall(lights.subspan(light, 1).front(), view.eye);
                });
            taken.resize(lights_per_view);
        }
    }
    return lights_of_view;
}

// The light views that any of a frame's views may see, each once, those whose lights are nearest
// the eye of a view that may see them first.
std::vector<LightViewId> nearest_first(const PortalTraversal& traversal,
                                       std::span<const std::vector<std::uint32_t>> lights_of_view,
                                       std::span<const LightShading> lights) {
    std::vector<float> nearest(lights.size(), std::numeric_limits<float>::infinity());
    std::vector<LightViewId> seen;
    for (const auto& [view, taken] : std::views::zip(traversal.views, lights_of_view)) {
        for (const auto light : taken) {
            auto& least = nearest.at(light);
            if (std::isinf(least)) {
                seen.emplace_back(light);
            }
            const auto& position = lights.subspan(light, 1).front().position;
            least = std::min(least, distance(position, view.eye));
        }
    }
    std::ranges::sort(seen, {}, [&](LightViewId view) {
        return std::pair(nearest.at(view.index()), view.index());
    });
    return seen;
}

// Where the eye of someone standing at a map's start position is: 1.65 m up, or at a ceiling lower
// than that.
Location eye_at_start(const Map& map) {
    constexpr float eye_height = 1.65F;
    return map.trace(map.start().location, {.z = eye_height}).end;
}

// Writes what clustering and shading read of each of a frame's views and the lights it may see,
// given the place of each light view's light. Each light view's bits for sectors take a number of
// words.
void write_view_lighting(const PortalTraversal& traversal,
                         std::span<const std::vector<std::uint32_t>> lights_of_view,
                         std::span<const std::uint32_t> places, Extent extent,
                         std::uint32_t sector_words, const Buffer& view_buffer,
                         const Buffer& light_buffer) {
    // A view's list names each light view in its lower bits, and which of the view's places its
    // light is at in the 8 above them, as many as its lights may take.
    constexpr std::uint32_t light_view_bits = 24;
    static_assert(lights_per_view <= 1U << (32U - light_view_bits));
    const auto place_of = [&](std::uint32_t light) { return places.subspan(light, 1).front(); };
    std::vector<ViewLighting> views;
    views.reserve(traversal.views.size());
    std::vector<std::uint32_t> view_lights;
    for (auto&& [index, view, taken] :
         std::views::zip(std::views::iota(std::size_t{0}), traversal.views, lights_of_view)) {
        views.push_back({
            .view_projection = view.view_projection,
            .focal = focal_of(view.view_projection),
            .extent =
                {
                    .x = static_cast<float>(extent.width),
                    .y = static_cast<float>(extent.height),
                },
            .first_light = narrow<std::uint32_t>(view_lights.size()),
            .light_count = narrow<std::uint32_t>(taken.size()),
            .first_cluster = narrow<std::uint32_t>(index * clusters_per_view),
            .sector_words = sector_words,
        });
        auto by_place = taken;
        std::ranges::sort(by_place, {},
                          [&](std::uint32_t light) { return std::pair(place_of(light), light); });
        std::optional<std::uint32_t> before;
        for (std::uint32_t place = 0; const auto light : by_place) {
            if (before && *before != place_of(light)) {
                ++place;
            }
            before = place_of(light);
            view_lights.push_back(light | (place << light_view_bits));
        }
    }
    WULFHILDE_DEBUG_ASSERT(std::span(views).size_bytes() <= view_buffer.memory().size() &&
                               std::span(view_lights).size_bytes() <= light_buffer.memory().size(),
                           "the buffers hold the frame's views and their lights");
    std::memcpy(view_buffer.memory().data(), views.data(), std::span(views).size_bytes());
    // A frame may see no lights, whose list has no data to copy from.
    std::ranges::copy(std::as_bytes(std::span(view_lights)), light_buffer.memory().begin());
}

// Puts a map's textures, of which the last is the white one, in the places of the bindless set that
// hold textures, adding places as the map needs them.
void describe_textures(Device& device, std::span<const GpuImage> textures,
                       std::vector<DescriptorHandle>& places) {
    for (std::size_t index = 0; const auto& texture : textures) {
        if (index < places.size()) {
            device.descriptors().replace_sampled_image(places.at(index), texture.view());
        } else {
            places.push_back(device.descriptors().add_sampled_image(texture.view()));
        }
        ++index;
    }
    // Places left over from a map with more images show the white one, so that none names an image
    // that is gone.
    for (const auto place : places | std::views::drop(textures.size())) {
        device.descriptors().replace_sampled_image(place, textures.back().view());
    }
}

} // namespace

struct Drawing::Pipelines {
    // Culling each view's surfaces into its draws.
    PipelineHandle cull;
    // Finding which of each view's lights may reach each of its clusters.
    PipelineHandle assign_lights;
    PipelineHandle scene;
    // Drawing a view's opening as the view it is seen from sees it: marking where it shows in the
    // stencil, a level deeper, then taking away the depth within it, and once the view is drawn,
    // putting its own depth there and the stencil a level back.
    PipelineHandle mark_opening;
    PipelineHandle clear_opening;
    PipelineHandle close_opening;
    // Filling an opening past the view limits flat, in the view it is seen in.
    PipelineHandle fill;
    // Metering: counting the scene's pixels into the histogram, then the exposure it meters.
    PipelineHandle gather;
    PipelineHandle meter;
    PipelineHandle resolve;
    // The AgX pass into a window's images, or none without a window.
    PipelineHandle present;
};

// What metering keeps between frames: the histogram, which it leaves empty, and the exposure in
// EV100 that each frame is seen at, which it moves, or which stays where it is pinned.
struct Drawing::Metering {
    Buffer histogram;
    Buffer ev100;
    float adaptation_speed = 0.0F;
    bool pinned = false;
    // The exposures of the map that is set.
    Exposure exposure;
    // When the last frame was metered, or none before the first frame after a map is set.
    std::optional<std::chrono::steady_clock::time_point> last_frame;

    // Makes the histogram, empty, and the exposure, where it is pinned if it is.
    static std::expected<std::unique_ptr<Metering>, DeviceError>
    create(const Device& device, const RendererSettings& settings) {
        auto histogram =
            Buffer::create(device.allocator(), device.get(), histogram_bins * sizeof(std::uint32_t),
                           shader_buffer_usage);
        if (!histogram) {
            return std::unexpected(std::move(histogram).error());
        }
        auto ev100 =
            Buffer::create(device.allocator(), device.get(), sizeof(float), shader_buffer_usage);
        if (!ev100) {
            return std::unexpected(std::move(ev100).error());
        }
        std::ranges::fill(histogram->memory(), std::byte{0});
        const float pinned_ev100 = settings.pinned_exposure.value_or(0.0F);
        std::memcpy(ev100->memory().data(), &pinned_ev100, sizeof(pinned_ev100));
        return std::make_unique<Metering>(std::move(*histogram), std::move(*ev100),
                                          settings.exposure_adaptation_speed,
                                          settings.pinned_exposure.has_value());
    }
};

struct Drawing::Geometry {
    // The map, which the renderer's caller keeps alive while it is set.
    const Map* map = nullptr;
    Buffer vertices;
    Buffer materials;
    Buffer sectors;
    // Each surface's vertices and the box that holds them, and each sector's surfaces among them.
    Buffer surfaces;
    std::vector<Range> sector_surfaces;
    // What the sector and opening shaders read of a frame's views, which the CPU writes, as many
    // as a frame may have.
    Buffer view_shading;
    // What the fill shaders read of a frame's openings filled flat, which the CPU writes: as many
    // as each view may see, one for each side of each portal.
    Buffer fill_shading;
    // What culling reads and writes for a frame: its views and the sectors each sees, which the CPU
    // writes, then a draw for each surface in sight, and how many draws each view makes. Each holds
    // as many as a frame of as many views as it may have can need.
    Buffer views;
    Buffer sectors_in_view;
    Buffer draws;
    Buffer draw_counts;
    // The map's images, in the order of its assets, then the white one that stands in for the
    // colour texture of a material without one.
    std::vector<GpuImage> textures;
    // The light of each of the light views of the map's lights, and each light view's bit for each
    // sector it holds, with how many words its bits take. The CPU keeps the lights too, and the
    // light views that hold each sector, to choose each view's lights.
    Buffer lights;
    Buffer light_sectors;
    std::uint32_t sector_words = 0;
    std::vector<LightShading> light_shadings;
    std::vector<std::uint32_t> light_places;
    std::vector<std::vector<std::uint32_t>> sector_lights;
    // What clustering and shading read of a frame's views and the lights each may see, which the
    // CPU writes, and the bits of each view's clusters, which clustering writes, as many as a frame
    // may have.
    Buffer view_lighting;
    Buffer view_lights;
    Buffer clusters;
};

// What a frame draws: the views and the sectors that the walk through the portals finds, the lights
// that each view may see, the light views whose shadow maps are rendered before it, and how far the
// exposure moves toward what it meters.
struct Drawing::FrameWork {
    PortalTraversal traversal;
    std::vector<std::vector<std::uint32_t>> lights_of_view;
    std::vector<LightViewId> shadow_maps;
    float blend = 1.0F;
};

// The targets of one size: the scene's colour and its depth and stencil, multisampled, and the
// image the tone-mapping pass writes, with a buffer to read it back through.
struct Drawing::Targets {
    Extent extent;
    GpuImage scene;
    GpuImage depth;
    GpuImage output;
    Buffer readback;
    DescriptorHandle scene_descriptor;

    // Makes the targets of a size, and puts the scene's colour in the bindless set, in the place
    // it had before if it had one.
    static std::expected<std::unique_ptr<Targets>, DeviceError>
    create(Device& device, Extent extent, VkSampleCountFlagBits samples,
           std::optional<DescriptorHandle>& scene_descriptor) {
        auto scene = GpuImage::create(
            device.allocator(), device.get(), scene_color_format, extent,
            flags_of(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_USAGE_SAMPLED_BIT), samples);
        if (!scene) {
            return std::unexpected(std::move(scene).error());
        }
        auto depth = GpuImage::create(device.allocator(), device.get(), scene_depth_format, extent,
                                      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, samples);
        if (!depth) {
            return std::unexpected(std::move(depth).error());
        }
        auto output = GpuImage::create(
            device.allocator(), device.get(), output_format, extent,
            flags_of(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
        if (!output) {
            return std::unexpected(std::move(output).error());
        }
        auto readback = Buffer::create(device.allocator(), device.get(),
                                       extent.width * extent.height * Image::bytes_per_pixel,
                                       VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        if (!readback) {
            return std::unexpected(std::move(readback).error());
        }
        DescriptorHandle descriptor{};
        if (scene_descriptor) {
            descriptor = *scene_descriptor;
            device.descriptors().replace_sampled_image(descriptor, scene->view());
        } else {
            descriptor = device.descriptors().add_sampled_image(scene->view());
            scene_descriptor = descriptor;
        }
        return std::make_unique<Targets>(extent, std::move(*scene), std::move(*depth),
                                         std::move(*output), std::move(*readback), descriptor);
    }
};

namespace {

// What shades a surface of a material, at its emission's own nits or at a surface's, with the
// textures by their places in the bindless set, the last of them the white image. A material
// without a texture reads white; without a normal texture, white flattened by a scale of 0; and
// without occlusion or emission, white at a strength or a brightness of 0.
MaterialShading material_shading(const Material& material,
                                 std::span<const DescriptorHandle> textures,
                                 std::optional<float> nits = std::nullopt) {
    const auto white = textures.back();
    const auto texture_or_white = [&](std::optional<std::size_t> texture) {
        return texture ? textures.subspan(*texture, 1).front() : white;
    };
    const auto value = [&](const ValueProperty& property) {
        return ValueShading{
            .factor = property.factor,
            .texture = texture_or_white(property.texture),
            .channel = static_cast<std::uint32_t>(property.channel),
        };
    };
    MaterialShading shading{
        .base_color = material.color.factor,
        .color_texture = texture_or_white(material.color.texture),
        .roughness = value(material.roughness),
        .metallic = value(material.metallic),
        .occlusion = {.texture = white},
        .normal_texture = white,
        .emission_texture = white,
    };
    if (material.occlusion) {
        shading.occlusion = value(material.occlusion->value);
        shading.occlusion_strength = material.occlusion->strength;
    }
    if (material.normal) {
        shading.normal_texture = texture_or_white(material.normal->texture);
        shading.normal_scale = material.normal->scale;
    }
    if (material.emission) {
        shading.emission = material.emission->color * nits.value_or(material.emission->nits);
        shading.emission_texture = texture_or_white(material.emission->texture);
    }
    return shading;
}

// What shades a sky: its backdrop's image at the sky's own nits or else the backdrop's.
MaterialShading sky_shading(const Sky& sky, const MapAssets& assets,
                            std::span<const DescriptorHandle> textures) {
    const auto white = textures.back();
    const auto& backdrop = assets.backdrops.at(sky.backdrop.index());
    const auto nits = sky.nits.value_or(backdrop.nits);
    return {
        .base_color = {.r = nits, .g = nits, .b = nits},
        .color_texture = textures.subspan(backdrop.image, 1).front(),
        .occlusion = {.texture = white},
        .normal_texture = white,
        .emission_texture = white,
        .sky = 1,
    };
}

// The map's materials, then each of the geometry's other shadings, with the textures by their
// places in the bindless set, the white image's after the map's images.
std::vector<MaterialShading> material_shadings(const MapAssets& assets,
                                               std::span<const Shading> shadings,
                                               std::span<const DescriptorHandle> descriptors) {
    const auto textures = descriptors.first(assets.images.size() + 1);
    std::vector<MaterialShading> materials;
    materials.reserve(assets.materials.size() + shadings.size());
    for (const auto& material : assets.materials) {
        materials.push_back(material_shading(material, textures));
    }
    for (const auto& shading : shadings) {
        if (const auto* const sky = std::get_if<Sky>(&shading)) {
            materials.push_back(sky_shading(*sky, assets, textures));
        } else {
            const auto& at_nits = std::get<MaterialAtNits>(shading);
            materials.push_back(material_shading(assets.materials.at(at_nits.material.index()),
                                                 textures, at_nits.nits));
        }
    }
    return materials;
}

// Makes the AgX pass for a sample count, writing an 8-bit format that encodes sRGB as it stores
// it, or one into which the pass encodes it.
std::expected<PipelineHandle, DeviceError>
create_resolve_pipeline(const Device& device, VkSampleCountFlagBits samples, WindowFormat format) {
    // A scene of one sample a pixel isn't a multisampled image, so it is read another way.
    const std::array<std::uint32_t, 2> constants{
        static_cast<std::uint32_t>(samples),
        format.encodes_srgb ? VK_TRUE : VK_FALSE,
    };
    return create_graphics_pipeline(
        device, {
                    .spirv = resolve_spirv,
                    .vertex_entry_point = "cover",
                    .fragment_entry_point =
                        samples == VK_SAMPLE_COUNT_1_BIT ? "resolve_sample" : "resolve_samples",
                    .specialization_constants = constants,
                    .color_format = format.format,
                });
}

// Makes a pipeline that draws a view's opening for a sample count into the stencil and the depth
// alone, with a vertex entry point of the opening shaders, doing to the stencil and the depth as
// the pipeline's description says.
std::expected<PipelineHandle, DeviceError>
create_opening_pipeline(const Device& device, VkSampleCountFlagBits samples,
                        std::string_view vertex_entry_point, VkStencilOp stencil_op,
                        bool ignores_depth, bool writes_depth) {
    return create_graphics_pipeline(device, {
                                                .spirv = openings_spirv,
                                                .vertex_entry_point = vertex_entry_point,
                                                .fragment_entry_point = "cover",
                                                .color_format = scene_color_format,
                                                .depth_stencil_format = scene_depth_format,
                                                .samples = samples,
                                                .stencil_op = stencil_op,
                                                .ignores_depth = ignores_depth,
                                                .writes_depth = writes_depth,
                                                .writes_color = false,
                                            });
}

} // namespace

std::expected<std::unique_ptr<Drawing>, DeviceError>
Drawing::create(Device& device, VkSampleCountFlagBits samples, const RendererSettings& settings,
                std::optional<WindowFormat> window_format) {
    auto scene = create_graphics_pipeline(device, {
                                                      .spirv = sectors_spirv,
                                                      .vertex_entry_point = "place",
                                                      .fragment_entry_point = "shade",
                                                      .color_format = scene_color_format,
                                                      .depth_stencil_format = scene_depth_format,
                                                      .samples = samples,
                                                      .cull_mode = VK_CULL_MODE_BACK_BIT,
                                                  });
    if (!scene) {
        return std::unexpected(std::move(scene).error());
    }
    // Where the opening shows in front of what the view it is seen from holds there.
    auto mark_opening = create_opening_pipeline(device, samples, "place_opening",
                                                VK_STENCIL_OP_INCREMENT_AND_CLAMP, false, false);
    if (!mark_opening) {
        return std::unexpected(std::move(mark_opening).error());
    }
    auto clear_opening = create_opening_pipeline(device, samples, "place_opening_far",
                                                 VK_STENCIL_OP_KEEP, true, true);
    if (!clear_opening) {
        return std::unexpected(std::move(clear_opening).error());
    }
    auto close_opening = create_opening_pipeline(device, samples, "place_opening",
                                                 VK_STENCIL_OP_DECREMENT_AND_CLAMP, true, true);
    if (!close_opening) {
        return std::unexpected(std::move(close_opening).error());
    }
    auto fill = create_graphics_pipeline(device, {
                                                     .spirv = fills_spirv,
                                                     .vertex_entry_point = "place_fill",
                                                     .fragment_entry_point = "fill_flat",
                                                     .color_format = scene_color_format,
                                                     .depth_stencil_format = scene_depth_format,
                                                     .samples = samples,
                                                 });
    if (!fill) {
        return std::unexpected(std::move(fill).error());
    }
    auto cull = create_compute_pipeline(device, culling_spirv, "cull");
    if (!cull) {
        return std::unexpected(std::move(cull).error());
    }
    auto assign_lights = create_compute_pipeline(device, clusters_spirv, "assign_lights");
    if (!assign_lights) {
        return std::unexpected(std::move(assign_lights).error());
    }
    // A scene of one sample a pixel isn't a multisampled image, so it is read another way.
    auto gather = create_compute_pipeline(device, metering_spirv,
                                          samples == VK_SAMPLE_COUNT_1_BIT ? "gather_sample"
                                                                           : "gather_samples");
    if (!gather) {
        return std::unexpected(std::move(gather).error());
    }
    auto meter = create_compute_pipeline(device, metering_spirv, "meter_exposure");
    if (!meter) {
        return std::unexpected(std::move(meter).error());
    }
    auto resolve = create_resolve_pipeline(device, samples, {.format = output_format});
    if (!resolve) {
        return std::unexpected(std::move(resolve).error());
    }
    PipelineHandle present;
    if (window_format) {
        auto made = create_resolve_pipeline(device, samples, *window_format);
        if (!made) {
            return std::unexpected(std::move(made).error());
        }
        present = std::move(*made);
    }
    auto sampler = create_texture_sampler(device, settings.anisotropy);
    if (!sampler) {
        return std::unexpected(std::move(sampler).error());
    }
    // A backdrop's image goes once around, but only from straight up to straight down.
    auto backdrop_sampler =
        create_texture_sampler(device, settings.anisotropy, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    if (!backdrop_sampler) {
        return std::unexpected(std::move(backdrop_sampler).error());
    }
    auto metering = Metering::create(device, settings);
    if (!metering) {
        return std::unexpected(std::move(metering).error());
    }
    auto shadow_maps = ShadowMaps::create(device, settings);
    if (!shadow_maps) {
        return std::unexpected(std::move(shadow_maps).error());
    }
    QueryPoolHandle timestamps;
    if (settings.measures_frames) {
        auto made = create_timestamps(device);
        if (!made) {
            return std::unexpected(std::move(made).error());
        }
        timestamps = std::move(*made);
    }
    const auto sampler_descriptor = device.descriptors().add_sampler(sampler->get());
    const auto backdrop_sampler_descriptor =
        device.descriptors().add_sampler(backdrop_sampler->get());
    return std::make_unique<Drawing>(
        Key{}, samples,
        std::make_unique<Pipelines>(std::move(*cull), std::move(*assign_lights), std::move(*scene),
                                    std::move(*mark_opening), std::move(*clear_opening),
                                    std::move(*close_opening), std::move(*fill), std::move(*gather),
                                    std::move(*meter), std::move(*resolve), std::move(present)),
        std::move(*sampler), sampler_descriptor, std::move(*backdrop_sampler),
        backdrop_sampler_descriptor, std::move(*metering),
        std::make_unique<ShadowMaps>(std::move(*shadow_maps)), std::move(timestamps),
        ViewLimits{.nested = settings.nested_view_limit, .views = settings.view_limit},
        settings.nested_light_view_limit, settings.shadow_maps_per_frame);
}

Drawing::Drawing(Key /*key*/, VkSampleCountFlagBits samples, std::unique_ptr<Pipelines> pipelines,
                 SamplerHandle texture_sampler, DescriptorHandle sampler_descriptor,
                 SamplerHandle backdrop_sampler, DescriptorHandle backdrop_sampler_descriptor,
                 std::unique_ptr<Metering> metering, std::unique_ptr<ShadowMaps> shadow_maps,
                 QueryPoolHandle timestamps, ViewLimits view_limits,
                 std::size_t nested_light_view_limit, std::size_t shadow_maps_per_frame) noexcept
    : samples_(samples), view_limits_(view_limits),
      nested_light_view_limit_(nested_light_view_limit),
      shadow_maps_per_frame_(shadow_maps_per_frame), pipelines_(std::move(pipelines)),
      texture_sampler_(std::move(texture_sampler)), sampler_descriptor_(sampler_descriptor),
      backdrop_sampler_(std::move(backdrop_sampler)),
      backdrop_sampler_descriptor_(backdrop_sampler_descriptor), metering_(std::move(metering)),
      shadow_maps_(std::move(shadow_maps)), timestamps_(std::move(timestamps)) {}

Drawing::~Drawing() = default;

std::expected<void, DeviceError> Drawing::set_map(Device& device, const Map& map,
                                                  const MapAssets& assets) {
    // Nothing reads the old map's textures now, since every batch of work is waited for.
    geometry_.reset();
    auto triangles = triangulate(map, assets.materials);

    std::vector<const TextureImage*> images;
    images.reserve(assets.images.size() + 1);
    for (const auto& image : assets.images) {
        images.push_back(&image);
    }
    images.push_back(&white_image());
    auto textures = upload_textures(device, images);
    if (!textures) {
        return std::unexpected(std::move(textures).error());
    }
    describe_textures(device, *textures, texture_descriptors_);

    const auto materials = material_shadings(assets, triangles.shadings, texture_descriptors_);
    std::vector<SectorShading> sectors;
    sectors.reserve(map.sectors().size());
    for (const auto& sector : map.sectors()) {
        sectors.push_back({.ambient = sector.ambient.color * sector.ambient.lux});
    }

    auto vertex_buffer = upload<SectorVertex>(device, triangles.vertices);
    if (!vertex_buffer) {
        return std::unexpected(std::move(vertex_buffer).error());
    }
    auto material_buffer = upload<MaterialShading>(device, materials);
    if (!material_buffer) {
        return std::unexpected(std::move(material_buffer).error());
    }
    auto sector_buffer = upload<SectorShading>(device, sectors);
    if (!sector_buffer) {
        return std::unexpected(std::move(sector_buffer).error());
    }
    std::vector<SurfaceDraw> surfaces;
    surfaces.reserve(triangles.surfaces.size());
    for (const auto& surface : triangles.surfaces) {
        surfaces.push_back({
            .first_vertex = narrow<std::uint32_t>(surface.vertices.first),
            .vertex_count = narrow<std::uint32_t>(surface.vertices.count),
            .lowest = surface.lowest,
            .highest = surface.highest,
        });
    }
    auto surface_buffer = upload<SurfaceDraw>(device, surfaces);
    if (!surface_buffer) {
        return std::unexpected(std::move(surface_buffer).error());
    }
    // Each view sees each sector once at most, and draws each of their surfaces once at most.
    constexpr VkBufferUsageFlags indirect_usage =
        shader_buffer_usage | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    const auto view_limit = view_limits_.views;
    auto view_shading = buffer_of<ViewShading>(device, view_limit);
    if (!view_shading) {
        return std::unexpected(std::move(view_shading).error());
    }
    // Each view fills each side of each portal flat once at most.
    auto fill_shading = buffer_of<FillShading>(
        device, view_limit * std::max(std::size_t{1}, 2 * map.portals().size()));
    if (!fill_shading) {
        return std::unexpected(std::move(fill_shading).error());
    }
    auto views = buffer_of<ViewCulling>(device, view_limit);
    if (!views) {
        return std::unexpected(std::move(views).error());
    }
    auto sectors_in_view = buffer_of<SectorInView>(device, view_limit * map.sectors().size());
    if (!sectors_in_view) {
        return std::unexpected(std::move(sectors_in_view).error());
    }
    auto draws = buffer_of<DrawCommand>(device, view_limit * surfaces.size(), indirect_usage);
    if (!draws) {
        return std::unexpected(std::move(draws).error());
    }
    auto draw_counts = buffer_of<std::uint32_t>(device, view_limit, indirect_usage);
    if (!draw_counts) {
        return std::unexpected(std::move(draw_counts).error());
    }
    auto lighting = light_map(map, nested_light_view_limit_);
    const LightShading no_light{};
    auto light_buffer = upload<LightShading>(
        device, lighting.lights.empty() ? std::span(&no_light, 1)
                                        : std::span<const LightShading>(lighting.lights));
    if (!light_buffer) {
        return std::unexpected(std::move(light_buffer).error());
    }
    if (auto set = shadow_maps_->set_map(device, map, lighting.light_views, triangles,
                                         assets.materials.size());
        !set) {
        return set;
    }
    auto light_sector_buffer = upload<std::uint32_t>(device, lighting.light_sectors);
    if (!light_sector_buffer) {
        return std::unexpected(std::move(light_sector_buffer).error());
    }
    auto view_lighting = buffer_of<ViewLighting>(device, view_limit);
    if (!view_lighting) {
        return std::unexpected(std::move(view_lighting).error());
    }
    auto view_lights = buffer_of<std::uint32_t>(device, view_limit * lights_per_view);
    if (!view_lights) {
        return std::unexpected(std::move(view_lights).error());
    }
    auto clusters =
        buffer_of<std::uint32_t>(device, view_limit * clusters_per_view * cluster_words);
    if (!clusters) {
        return std::unexpected(std::move(clusters).error());
    }
    // Nothing but zeros lies where nothing is written, for shaders that read ahead.
    std::ranges::fill(view_lights->memory(), std::byte{0});
    std::ranges::fill(clusters->memory(), std::byte{0});
    geometry_ = std::make_unique<Geometry>(
        &map, std::move(*vertex_buffer), std::move(*material_buffer), std::move(*sector_buffer),
        std::move(*surface_buffer), std::move(triangles.sectors), std::move(*view_shading),
        std::move(*fill_shading), std::move(*views), std::move(*sectors_in_view), std::move(*draws),
        std::move(*draw_counts), std::move(*textures), std::move(*light_buffer),
        std::move(*light_sector_buffer), lighting.sector_words, std::move(lighting.lights),
        std::move(lighting.places), std::move(lighting.sector_lights), std::move(*view_lighting),
        std::move(*view_lights), std::move(*clusters));
    metering_->exposure = map.exposure();
    metering_->last_frame.reset();
    return render_first_shadow_maps(device);
}

std::expected<void, DeviceError> Drawing::render_first_shadow_maps(Device& device) {
    // The light views that an eye may see from the start position, whichever way it looks: those
    // seen through the six sides of a cube round it.
    const auto& map = *geometry_->map;
    constexpr Extent extent{.width = 1024, .height = 1024};
    PortalTraversal all_round;
    std::vector<std::vector<std::uint32_t>> lights_of_view;
    for (const auto& orientation : cube_orientations()) {
        const auto side = traverse_portals(map,
                                           {
                                               .location = eye_at_start(map),
                                               .orientation = orientation,
                                               .vertical_field_of_view = Angle::degrees(90.0F),
                                           },
                                           extent, view_limits_);
        lights_of_view.append_range(
            lights_of_views(side, geometry_->sector_lights, geometry_->light_shadings));
        all_round.views.append_range(side.views);
    }
    const auto light_views =
        shadow_maps_->choose(nearest_first(all_round, lights_of_view, geometry_->light_shadings),
                             std::numeric_limits<std::size_t>::max());
    return device.execute([&](VkCommandBuffer commands) {
        shadow_maps_->record(device, commands, light_views, geometry_->vertices.address());
    });
}

std::expected<void, DeviceError> Drawing::fit_targets(Device& device, Extent extent) {
    if (targets_ && targets_->extent == extent) {
        return {};
    }
    // Nothing reads the old targets now, since every batch of work is waited for.
    targets_.reset();
    auto made = Targets::create(device, extent, samples_, scene_descriptor_);
    if (!made) {
        return std::unexpected(std::move(made).error());
    }
    targets_ = std::move(*made);
    return {};
}

float Drawing::next_blend() {
    const auto now = std::chrono::steady_clock::now();
    const auto last = std::exchange(metering_->last_frame, now);
    const auto speed = metering_->adaptation_speed;
    if (!last || std::isinf(speed)) {
        return 1.0F;
    }
    const std::chrono::duration<float> elapsed = now - *last;
    return 1.0F - std::exp(-speed * elapsed.count());
}

Drawing::FrameWork Drawing::ready_frame(const Camera& camera, Extent extent) {
    FrameWork work{
        .traversal = traverse_portals(*geometry_->map, camera, extent, view_limits_),
        .blend = next_blend(),
    };
    work.lights_of_view =
        lights_of_views(work.traversal, geometry_->sector_lights, geometry_->light_shadings);
    work.shadow_maps = shadow_maps_->choose(
        nearest_first(work.traversal, work.lights_of_view, geometry_->light_shadings),
        shadow_maps_per_frame_);
    return work;
}

void Drawing::record_passes(const Device& device, VkCommandBuffer commands, const FrameWork& work,
                            VkPipeline resolve, VkImageView output, VkQueryPool timestamps) const {
    const auto& traversal = work.traversal;
    write_view_shading(traversal, geometry_->view_shading);
    write_fill_shading(traversal, *geometry_->map, geometry_->fill_shading);
    const auto views = write_culling(traversal, geometry_->sector_surfaces, geometry_->views,
                                     geometry_->sectors_in_view);
    write_view_lighting(traversal, work.lights_of_view, geometry_->light_places, targets_->extent,
                        geometry_->sector_words, geometry_->view_lighting, geometry_->view_lights);
    const ClusteringConstants clustering_constants{
        .views = geometry_->view_lighting.address(),
        .lights = geometry_->lights.address(),
        .view_lights = geometry_->view_lights.address(),
        .clusters = geometry_->clusters.address(),
    };
    const CullingConstants culling_constants{
        .views = geometry_->views.address(),
        .sectors = geometry_->sectors_in_view.address(),
        .surfaces = geometry_->surfaces.address(),
        .draws = geometry_->draws.address(),
        .draw_counts = geometry_->draw_counts.address(),
    };
    const ResolveConstants resolve_constants{
        .scene = targets_->scene_descriptor,
        .ev100 = metering_->ev100.address(),
    };
    const auto size = vulkan_extent(targets_->extent);
    const bool meters = !metering_->pinned;
    constexpr BarrierScope metering_access{
        .stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
    };
    if (timestamps != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(commands, timestamps, 0, timestamp_room);
    }
    record_timestamp(commands, timestamps, 0);
    if (meters) {
        // The frame before may still be metering into the histogram and the exposure, or reading
        // the exposure in its AgX pass.
        record_memory_barrier(commands,
                              {
                                  .stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                  .access = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                              },
                              metering_access);
    }

    device.record_binding(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_->cull.get(),
                          std::as_bytes(std::span(&culling_constants, 1)));
    vkCmdDispatch(commands, narrow<std::uint32_t>(traversal.views.size()), 1, 1);
    // The draws are read to draw, and their counts by the CPU too, once a measured frame is done.
    record_memory_barrier(
        commands,
        {
            .stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .access = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        },
        {
            .stages = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_HOST_BIT,
            .access = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_HOST_READ_BIT,
        });
    record_timestamp(commands, timestamps, 1);

    device.record_binding(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_->assign_lights.get(),
                          std::as_bytes(std::span(&clustering_constants, 1)));
    vkCmdDispatch(commands,
                  narrow<std::uint32_t>((clusters_per_view + clustering_group_size - 1) /
                                        clustering_group_size),
                  narrow<std::uint32_t>(traversal.views.size()), 1);
    // The clusters are read as the scene is shaded.
    record_memory_barrier(commands,
                          {
                              .stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                              .access = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                          },
                          {
                              .stages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                              .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                          });
    record_timestamp(commands, timestamps, 2);

    shadow_maps_->record(device, commands, work.shadow_maps, geometry_->vertices.address());
    record_timestamp(commands, timestamps, 3);

    record_image_barrier(commands, targets_->scene.get(), VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, no_earlier_work,
                         color_attachment_write);
    record_image_barrier(commands, targets_->depth.get(), VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, no_earlier_work,
                         depth_attachment_access, aspects_of(scene_depth_format));
    const VkRenderingAttachmentInfo scene_color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = targets_->scene.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    // Depth is cleared to infinitely far away, and nothing after this pass reads it.
    const VkRenderingAttachmentInfo scene_depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = targets_->depth.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0F, .stencil = 0}},
    };
    const VkRenderingInfo scene_rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = size},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &scene_color,
        .pDepthAttachment = &scene_depth,
        .pStencilAttachment = &scene_depth,
    };
    vkCmdBeginRendering(commands, &scene_rendering);
    set_viewport(commands, size);
    const auto view_address = [this](std::size_t index) {
        return geometry_->view_shading.address() + (index * sizeof(ViewShading));
    };
    // Draws a view's opening with a pipeline, as the view it is seen from sees it, where the
    // stencil holds a level.
    const auto draw_opening = [&](const PipelineHandle& pipeline, std::size_t index,
                                  std::size_t level) {
        const OpeningConstants opening_constants{
            .view = view_address(index),
            .seen_from = view_address(traversal.views.at(index).parent.value_or(0)),
        };
        device.record_binding(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.get(),
                              std::as_bytes(std::span(&opening_constants, 1)));
        vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK,
                                 narrow<std::uint32_t>(level));
        vkCmdDraw(commands, 12, 1, 0, 0);
    };
    // Each view comes after the one it is seen from. Its opening is marked in the stencil a level
    // deeper than that view's, where it shows, and the depth there is taken away, so that the view
    // draws there alone, as far as it sees. Once a view and those nested in it are drawn, its
    // opening is closed: its own depth is put back there and the stencil a level back, so that the
    // openings marked after it meet it as a surface. Nothing after this pass reads depth or
    // stencil, so the openings still open at its end are left so.
    const auto shadows = shadow_maps_->shading();
    std::vector<std::size_t> open;
    std::size_t next_fill = 0;
    for (std::size_t index = 0; const auto& view : views) {
        const auto& record = traversal.views.at(index);
        while (!open.empty() && std::optional(open.back()) != record.parent) {
            draw_opening(pipelines_->close_opening, open.back(),
                         traversal.views.at(open.back()).depth);
            open.pop_back();
        }
        if (record.parent) {
            draw_opening(pipelines_->mark_opening, index, record.depth - 1);
            draw_opening(pipelines_->clear_opening, index, record.depth);
        }
        const SceneConstants scene_constants{
            .view = view_address(index),
            .vertices = geometry_->vertices.address(),
            .materials = geometry_->materials.address(),
            .sectors = geometry_->sectors.address(),
            .texture_sampler = sampler_descriptor_,
            .backdrop_sampler = backdrop_sampler_descriptor_,
            .lighting = geometry_->view_lighting.address() + (index * sizeof(ViewLighting)),
            .lights = geometry_->lights.address(),
            .view_lights = geometry_->view_lights.address(),
            .clusters = geometry_->clusters.address(),
            .light_sectors = geometry_->light_sectors.address(),
            .shadow_maps = shadows.maps,
            .shadow_projections = shadows.projections,
            .shadow_atlas = shadows.atlas,
            .shadow_sampler = shadows.sampler,
        };
        device.record_binding(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_->scene.get(),
                              std::as_bytes(std::span(&scene_constants, 1)));
        vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK,
                                 narrow<std::uint32_t>(record.depth));
        vkCmdDrawIndirectCount(commands, geometry_->draws.get(),
                               view.first_draw * sizeof(DrawCommand), geometry_->draw_counts.get(),
                               index * sizeof(std::uint32_t), view.candidate_count,
                               sizeof(DrawCommand));
        // The view's openings past the limits are filled flat where they show in it, in front of
        // what it holds behind them, and the openings marked after meet them as surfaces.
        for (; next_fill < traversal.fills.size() && traversal.fills.at(next_fill).view == index;
             ++next_fill) {
            const FillConstants fill_constants{
                .view = view_address(index),
                .fill = geometry_->fill_shading.address() + (next_fill * sizeof(FillShading)),
            };
            device.record_binding(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_->fill.get(),
                                  std::as_bytes(std::span(&fill_constants, 1)));
            vkCmdDraw(commands, 12, 1, 0, 0);
        }
        open.push_back(index);
        ++index;
    }
    vkCmdEndRendering(commands);
    record_timestamp(commands, timestamps, 4);

    record_image_barrier(commands, targets_->scene.get(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, color_attachment_write,
                         {
                             .stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                                       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                             .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                         });
    if (meters) {
        const MeteringConstants metering_constants{
            .scene = targets_->scene_descriptor,
            .histogram = metering_->histogram.address(),
            .ev100 = metering_->ev100.address(),
            .extent = {size.width, size.height},
            .min_ev100 = metering_->exposure.min,
            .max_ev100 = metering_->exposure.max,
            .compensation = metering_->exposure.compensation,
            .blend = work.blend,
        };
        const auto metering_bytes = std::as_bytes(std::span(&metering_constants, 1));
        device.record_binding(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_->gather.get(),
                              metering_bytes);
        vkCmdDispatch(commands, (size.width + histogram_tile - 1) / histogram_tile,
                      (size.height + histogram_tile - 1) / histogram_tile, 1);
        record_memory_barrier(commands, metering_access, metering_access);
        device.record_binding(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_->meter.get(),
                              metering_bytes);
        vkCmdDispatch(commands, 1, 1, 1);
        record_memory_barrier(commands, metering_access,
                              {
                                  .stages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                  .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                              });
    }
    record_timestamp(commands, timestamps, 5);
    const VkRenderingAttachmentInfo output_attachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = output,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo output_rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = size},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &output_attachment,
    };
    vkCmdBeginRendering(commands, &output_rendering);
    device.record_binding(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, resolve,
                          std::as_bytes(std::span(&resolve_constants, 1)));
    set_viewport(commands, size);
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
    record_timestamp(commands, timestamps, 6);
}

std::expected<Image, DeviceError> Drawing::render_image(Device& device, const Camera& camera,
                                                        Extent extent) {
    if (auto fitted = fit_targets(device, extent); !fitted) {
        return std::unexpected(std::move(fitted).error());
    }
    const auto size = vulkan_extent(extent);
    const auto work = ready_frame(camera, extent);
    const auto executed = device.execute([&](VkCommandBuffer commands) {
        record_image_barrier(commands, targets_->output.get(), VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, no_earlier_work,
                             color_attachment_write);
        record_passes(device, commands, work, pipelines_->resolve.get(), targets_->output.view());

        record_image_barrier(
            commands, targets_->output.get(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, color_attachment_write,
            {.stages = VK_PIPELINE_STAGE_2_COPY_BIT, .access = VK_ACCESS_2_TRANSFER_READ_BIT});
        const VkBufferImageCopy copy{
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageExtent = {.width = size.width, .height = size.height, .depth = 1},
        };
        vkCmdCopyImageToBuffer(commands, targets_->output.get(),
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, targets_->readback.get(), 1,
                               &copy);
        record_memory_barrier(
            commands,
            {.stages = VK_PIPELINE_STAGE_2_COPY_BIT, .access = VK_ACCESS_2_TRANSFER_WRITE_BIT},
            {.stages = VK_PIPELINE_STAGE_2_HOST_BIT, .access = VK_ACCESS_2_HOST_READ_BIT});
    });
    if (!executed) {
        return std::unexpected(executed.error());
    }
    const auto memory = targets_->readback.memory();
    std::vector<std::uint8_t> pixels(memory.size());
    std::memcpy(pixels.data(), memory.data(), memory.size());
    return Image(extent, std::move(pixels));
}

std::expected<FrameMeasurement, DeviceError>
Drawing::measure_frame(Device& device, const Camera& camera, Extent extent) {
    const auto start = std::chrono::steady_clock::now();
    if (auto fitted = fit_targets(device, extent); !fitted) {
        return std::unexpected(std::move(fitted).error());
    }
    const auto work = ready_frame(camera, extent);
    const auto submitted = device.submit([&](VkCommandBuffer commands) {
        record_image_barrier(commands, targets_->output.get(), VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, no_earlier_work,
                             color_attachment_write);
        record_passes(device, commands, work, pipelines_->resolve.get(), targets_->output.view(),
                      timestamps_.get());
    });
    if (!submitted) {
        return std::unexpected(submitted.error());
    }
    const auto submission = std::chrono::steady_clock::now() - start;
    if (auto waited = device.wait(); !waited) {
        return std::unexpected(waited.error());
    }

    std::array<std::uint64_t, timestamp_count> ticks{};
    if (const auto error =
            failure(vkGetQueryPoolResults(device.get(), timestamps_.get(), 0, timestamp_count,
                                          sizeof(ticks), ticks.data(), sizeof(std::uint64_t),
                                          VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
                    "reading the timestamps that measure a frame")) {
        return std::unexpected(*error);
    }
    FrameMeasurement measurement{
        .submission = std::chrono::duration_cast<std::chrono::nanoseconds>(submission),
        .views = work.traversal.views.size(),
        .shadow_maps = work.shadow_maps.size(),
        .device_memory = device.allocated_bytes(),
    };
    std::vector<std::uint32_t> draw_counts(work.traversal.views.size());
    std::memcpy(draw_counts.data(), geometry_->draw_counts.memory().data(),
                std::span(draw_counts).size_bytes());
    for (const auto count : draw_counts) {
        measurement.draws += count;
    }
    measurement.passes.reserve(timed_passes.size());
    // A timestamp counts in steps of the device's period, in as many bits as the queue writes, so
    // each pass is the steps between two of them, wrapping around.
    for (const auto [name, before, after] :
         std::views::zip(timed_passes, ticks, ticks | std::views::drop(1))) {
        const auto steps = (after - before) & device.timestamp_mask();
        const std::chrono::nanoseconds time{std::llround(
            static_cast<double>(steps) * static_cast<double>(device.timestamp_period()))};
        measurement.passes.push_back({.name = name, .time = time});
        measurement.gpu += time;
    }
    return measurement;
}

std::expected<void, DeviceError> Drawing::draw(Device& device, const Camera& camera,
                                               const Frame& frame) {
    if (auto fitted = fit_targets(device, frame.extent); !fitted) {
        return fitted;
    }
    const auto work = ready_frame(camera, frame.extent);
    return device.execute(
        [&](VkCommandBuffer commands) {
            // The image is written once the semaphore that the submission waits for at this stage
            // says it is acquired.
            record_image_barrier(commands, frame.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 {.stages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT},
                                 color_attachment_write);
            record_passes(device, commands, work, pipelines_->present.get(), frame.view);
            // The semaphore that the submission signals, after every command, makes the image's
            // new layout visible to the present that waits for it.
            record_image_barrier(commands, frame.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, color_attachment_write,
                                 no_later_work);
        },
        {.wait = frame.acquired, .signal = frame.rendered});
}

} // namespace wulfhilde::detail
