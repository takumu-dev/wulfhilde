#include "shadow_maps.hpp"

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
#include "sector_geometry.hpp"
#include "shadow_atlas.hpp"
#include "vulkan.hpp"
#include <wulfhilde/core/angle.hpp>
#include <wulfhilde/core/matrix4.hpp>
#include <wulfhilde/core/narrow.hpp>
#include <wulfhilde/core/plane.hpp>
#include <wulfhilde/core/rigid_transform.hpp>
#include <wulfhilde/core/rotation.hpp>
#include <wulfhilde/core/vector3.hpp>
#include <wulfhilde/core/vector4.hpp>
#include <wulfhilde/renderer/device_error.hpp>
#include <wulfhilde/renderer/renderer_settings.hpp>
#include <wulfhilde/world/light.hpp>
#include <wulfhilde/world/map.hpp>
#include <wulfhilde/world/sky.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace wulfhilde::detail {

namespace {

#include "casters_spirv.h"

// The C++ twin of the caster shaders' push constants, with `Plane` as its twin of theirs.
struct CasterConstants {
    std::uint64_t vertices = 0;
    std::uint64_t projections = 0;
    std::uint64_t opening = 0;
    Plane entry;
    Plane exit;
};

#include "casters_layout.hpp" // IWYU pragma: keep

// How near a light a surface can be and still cast its shadow, in metres. Reversed depth is as
// precise however near this is.
constexpr float near_plane = 0.0001F;

// The depth that holds shadow until an opening is drawn: nearer a light than anything it lights. It
// falls short of 1, as near as depth goes, because an Intel GPU hung in Mesa 26.2.7 when a shadow
// map of one face was cleared to that. Why it hung isn't known.
constexpr float shadowed_depth = 0.999F;

// How many texels inside each edge of a face its share of what the light sees ends, so that the
// shaders' filtering round a point there, a texel and a half off along its surface's normal, finds
// what lies beyond it, and nothing of another shadow map.
constexpr float face_border = 3.0F;

// How much farther away than it lies a surface that faces the light is taken to be, by its slope,
// so that neither it nor what meets it at its edges finds it in the texels that the filtering takes
// in round a point there. A surface seen from behind, the far side of what the light can't pass, is
// taken to be where it is: moved back, it would let light in at the foot of a wall.
constexpr float slope_scaled_bias = 2.0F;

// How many texels wider on every side than it is an opening is drawn that a light comes through, so
// that the filtering round a point of a surface that runs on through it finds no shadow beside it.
// The walls round the opening cast in the sector beyond too, and keep the light from coming through
// them there.
constexpr float opening_border = 2.0F;

// The widest that a spot light's cone may be from its axis to its edge for one face to hold what it
// sees. A wider one's texels would be too coarse, up to where no face holds it.
constexpr Angle widest_face = Angle::degrees(60.0F);

// The views that a shadow map's faces are drawn in at once, a bit for each.
constexpr std::uint32_t views_of(std::size_t faces) { return (1U << faces) - 1U; }

// How a light sees along a face of its shadow map's x, forward: into Vulkan's clip space, from
// where the light is, with what lies at a tangent of 1 to either side at a share of the way to the
// face's edge. Depth is reversed, as a camera's is, with no far plane.
Matrix4 face_projection(const Vector3& position, const Rotation& orientation, float focal) {
    const auto view =
        to_matrix(inverse(RigidTransform{.rotation = orientation, .translation = position}));
    const Matrix4 projection{
        .columns =
            {
                Vector4{.w = 1.0F},
                Vector4{.x = -focal},
                Vector4{.y = -focal},
                Vector4{.z = near_plane},
            },
    };
    return projection * view;
}

// How many texels a face's share of what its light sees is across, over how many it has.
float share_within_border(std::size_t side) {
    const auto texels = static_cast<float>(side);
    return (texels - (2.0F * face_border)) / texels;
}

// The corners of a convex polygon, each at a distance of about 1 from a point, seen from there
// wider on every side by a small angle, in radians. The polygon lies in a plane that faces away
// from the point.
std::vector<Vector3> widened(std::span<const Vector3> polygon, const Plane& plane,
                             const Vector3& from, float angle) {
    // Corners that lie as good as on one another have no edge between them to widen by.
    constexpr float least_edge = 1e-4F;
    std::vector<Vector3> toward;
    Vector3 middle;
    for (const auto& corner : polygon) {
        const auto direction = normalize(corner - from);
        if (toward.empty() || (distance(direction, toward.back()) > least_edge &&
                               distance(direction, toward.front()) > least_edge)) {
            toward.push_back(direction);
            middle += direction;
        }
    }
    if (toward.size() < 3) {
        return {};
    }
    // The way out of the polygon across the edge from a corner to the next, along the sphere.
    const auto outward = [&](std::size_t corner) {
        const auto across =
            normalize(cross(toward.at(corner), toward.at((corner + 1) % toward.size())));
        return dot(across, middle) > 0.0F ? -across : across;
    };
    std::vector<Vector3> wide;
    for (std::size_t corner = 0; corner < toward.size(); ++corner) {
        const auto before = outward((corner + toward.size() - 1) % toward.size());
        const auto after = outward(corner);
        // As far as takes the corner past both its edges, but no farther than four times the angle
        // where they meet in a sharp point.
        const auto past_both = (before + after) / std::max(1.0F + dot(before, after), 0.125F);
        auto direction = toward.at(corner) + (past_both * angle);
        // Seen from close by, a corner lies nearly along the plane, and is kept from turning back
        // past it, to where the polygon would be seen from behind.
        const auto least_onward = dot(plane.normal, toward.at(corner)) / 2.0F;
        direction += plane.normal * std::max(least_onward - dot(plane.normal, direction), 0.0F);
        wide.push_back(from + direction);
    }
    return wide;
}

// The corners of the triangles of a convex polygon, a fan from its first corner.
std::vector<Vector3> fan_of(std::span<const Vector3> polygon) {
    std::vector<Vector3> triangles;
    for (const auto& [from, to] :
         std::views::zip(polygon | std::views::drop(1), polygon | std::views::drop(2))) {
        triangles.append_range(std::array{polygon.front(), from, to});
    }
    return triangles;
}

// The vertices of each of a map's sectors that cast shadows: all but those of skies, in runs as
// long as they can be.
std::vector<std::vector<Range>> casting_vertices(const SectorGeometry& geometry,
                                                 std::size_t material_count) {
    const auto is_sky = [&](const SurfaceTriangles& surface) {
        const std::size_t shading = geometry.vertices.at(surface.vertices.first).material;
        return shading >= material_count &&
               std::holds_alternative<Sky>(geometry.shadings.at(shading - material_count));
    };
    std::vector<std::vector<Range>> casting;
    casting.reserve(geometry.sectors.size());
    for (const auto& sector : geometry.sectors) {
        auto& runs = casting.emplace_back();
        for (const auto& surface :
             std::span(geometry.surfaces).subspan(sector.first, sector.count)) {
            if (surface.vertices.count == 0 || is_sky(surface)) {
                continue;
            }
            if (!runs.empty() && runs.back().first + runs.back().count == surface.vertices.first) {
                runs.back().count += surface.vertices.count;
            } else {
                runs.push_back(surface.vertices);
            }
        }
    }
    return casting;
}

// Makes a pipeline that draws what casts into a number of faces at once: the surfaces that face the
// light, or those seen from behind.
std::expected<PipelineHandle, DeviceError>
create_caster_pipeline(const Device& device, std::size_t faces, bool facing_light) {
    return create_graphics_pipeline(
        device,
        {
            .spirv = casters_spirv,
            .vertex_entry_point = "place_caster",
            .depth_stencil_format = shadow_depth_format,
            .cull_mode = flags_of(facing_light ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT),
            .slope_scaled_bias = facing_light ? slope_scaled_bias : 0.0F,
            .view_mask = views_of(faces),
        });
}

// Makes a pipeline that draws the opening that a light comes through into a number of faces at
// once, taking away the shadow that lies there.
std::expected<PipelineHandle, DeviceError> create_opening_pipeline(const Device& device,
                                                                   std::size_t faces) {
    return create_graphics_pipeline(device, {
                                                .spirv = casters_spirv,
                                                .vertex_entry_point = "place_light_opening",
                                                .depth_stencil_format = shadow_depth_format,
                                                .ignores_depth = true,
                                                .view_mask = views_of(faces),
                                            });
}

// Makes a view of one layer of the atlas.
std::expected<ImageViewHandle, DeviceError>
create_layer_view(const Device& device, const GpuImage& image, std::size_t layer) {
    const VkImageViewCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image.get(),
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        .format = shadow_depth_format,
        .subresourceRange =
            {
                .aspectMask = aspects_of(shadow_depth_format),
                .levelCount = 1,
                .baseArrayLayer = narrow<std::uint32_t>(layer),
                .layerCount = 1,
            },
    };
    VkImageView view = VK_NULL_HANDLE;
    if (const auto error = failure(vkCreateImageView(device.get(), &info, nullptr, &view),
                                   "creating a view of a layer of the shadow maps")) {
        return std::unexpected(*error);
    }
    return ImageViewHandle(device.get(), view);
}

// Makes a sampler that compares a depth with each of the four texels round a point, and filters
// between how many of them it is nearer than, or as near as.
std::expected<SamplerHandle, DeviceError> create_comparison_sampler(const Device& device) {
    const VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .compareEnable = VK_TRUE,
        .compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL,
    };
    VkSampler sampler = VK_NULL_HANDLE;
    if (const auto error = failure(vkCreateSampler(device.get(), &info, nullptr, &sampler),
                                   "creating the sampler of shadow maps")) {
        return std::unexpected(*error);
    }
    return SamplerHandle(device.get(), sampler);
}

constexpr BarrierScope shadow_read{
    .stages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
};

} // namespace

std::array<Rotation, cube_faces> cube_orientations() {
    const auto toward = [](float yaw, float pitch) {
        return Rotation::from_yaw_pitch_roll(Angle::degrees(yaw), Angle::degrees(pitch), Angle{});
    };
    return {
        toward(0.0F, 0.0F),   toward(90.0F, 0.0F), toward(180.0F, 0.0F),
        toward(270.0F, 0.0F), toward(0.0F, 90.0F), toward(0.0F, -90.0F),
    };
}

std::expected<ShadowMaps::Pipelines, DeviceError> ShadowMaps::create_pipelines(const Device& device,
                                                                               std::size_t faces) {
    auto opening = create_opening_pipeline(device, faces);
    if (!opening) {
        return std::unexpected(std::move(opening).error());
    }
    auto facing = create_caster_pipeline(device, faces, true);
    if (!facing) {
        return std::unexpected(std::move(facing).error());
    }
    auto from_behind = create_caster_pipeline(device, faces, false);
    if (!from_behind) {
        return std::unexpected(std::move(from_behind).error());
    }
    return Pipelines{
        .opening = std::move(*opening),
        .facing = std::move(*facing),
        .from_behind = std::move(*from_behind),
    };
}

std::expected<ShadowMaps, DeviceError> ShadowMaps::create(Device& device,
                                                          const RendererSettings& settings) {
    const ShadowAtlas atlas(settings.shadow_atlas_budget, settings.point_shadow_resolution,
                            settings.spot_shadow_resolution);
    auto image = GpuImage::create(
        device.allocator(), device.get(), shadow_depth_format, atlas.extent(),
        flags_of(VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_USAGE_SAMPLED_BIT),
        VK_SAMPLE_COUNT_1_BIT, 1, cube_faces);
    if (!image) {
        return std::unexpected(std::move(image).error());
    }
    LayerViews layers;
    for (std::size_t index = 0; auto& layer : layers) {
        auto view = create_layer_view(device, *image, index);
        if (!view) {
            return std::unexpected(std::move(view).error());
        }
        layer = std::move(*view);
        ++index;
    }
    auto one_face = create_pipelines(device, 1);
    if (!one_face) {
        return std::unexpected(std::move(one_face).error());
    }
    auto cube = create_pipelines(device, cube_faces);
    if (!cube) {
        return std::unexpected(std::move(cube).error());
    }
    auto sampler = create_comparison_sampler(device);
    if (!sampler) {
        return std::unexpected(std::move(sampler).error());
    }
    auto projections = buffer_of<FaceProjections>(device, 1);
    if (!projections) {
        return std::unexpected(std::move(projections).error());
    }
    auto openings = buffer_of<Vector3>(device, 1);
    if (!openings) {
        return std::unexpected(std::move(openings).error());
    }
    auto maps = buffer_of<ShadowMap>(device, 1);
    if (!maps) {
        return std::unexpected(std::move(maps).error());
    }
    // Shaders find the atlas as they read it from the first frame on, whether or not it holds any
    // shadow map yet.
    if (auto readied = device.execute([&](VkCommandBuffer commands) {
            record_image_barrier(commands, image->get(), VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, no_earlier_work,
                                 shadow_read, aspects_of(shadow_depth_format));
        });
        !readied) {
        return std::unexpected(std::move(readied).error());
    }
    const auto atlas_descriptor = device.descriptors().add_sampled_image(image->view());
    const auto sampler_descriptor = device.descriptors().add_sampler(sampler->get());
    return ShadowMaps(atlas, std::move(*image), std::move(layers), atlas_descriptor,
                      std::move(*one_face), std::move(*cube), std::move(*sampler),
                      sampler_descriptor, std::move(*projections), std::move(*openings),
                      std::move(*maps),
                      {
                          .point = settings.point_shadow_resolution,
                          .spot = settings.spot_shadow_resolution,
                      });
}

ShadowMaps::ShadowMaps(ShadowAtlas atlas, GpuImage image, LayerViews layers,
                       DescriptorHandle atlas_descriptor, Pipelines one_face, Pipelines cube,
                       SamplerHandle sampler, DescriptorHandle sampler_descriptor,
                       Buffer projections, Buffer openings, Buffer maps, Sides sides) noexcept
    : atlas_(std::move(atlas)), image_(std::move(image)), layers_(std::move(layers)),
      atlas_descriptor_(atlas_descriptor), one_face_(std::move(one_face)), cube_(std::move(cube)),
      sampler_(std::move(sampler)), sampler_descriptor_(sampler_descriptor),
      projections_(std::move(projections)), openings_(std::move(openings)), maps_(std::move(maps)),
      sides_(sides) {}

std::vector<ShadowMaps::Casters> ShadowMaps::casters_in(std::span<const LightView> light_views,
                                                        std::size_t index,
                                                        std::span<const std::vector<Range>> casting,
                                                        const FaceProjections& faces,
                                                        std::vector<FaceProjections>& projections) {
    const auto view_at = [&](std::size_t at) -> const LightView& {
        return light_views.subspan(at, 1).front();
    };
    const auto casters_of = [&](const LightView& view, std::size_t projected_by,
                                const Plane& exit) {
        Casters casters{
            .vertices = {},
            .projections = projected_by,
            .entry = view.clip.value_or(everything_beyond),
            .exit = exit,
        };
        for (const auto sector : view.sectors) {
            casters.vertices.append_range(casting.subspan(sector.index(), 1).front());
        }
        return casters;
    };
    const auto& view = view_at(index);
    std::vector<Casters> casters{casters_of(view, index, everything_beyond)};
    // Light reaches the opening past what stands in the light views before it, as far as the portal
    // that it leaves each of them by.
    for (auto at = index; view_at(at).places_after_parent;) {
        const auto& left_for = view_at(at);
        at -= left_for.places_after_parent.value_or(0);
        const auto& parent = view_at(at);
        const auto back = parent.from_light * inverse(left_for.from_light);
        const auto entry = transform(back, left_for.clip.value_or(everything_beyond));
        casters.push_back(casters_of(parent, projections.size(),
                                     {.normal = -entry.normal, .distance = -entry.distance}));
        const auto onward = to_matrix(view.from_light * inverse(parent.from_light));
        auto& carried = projections.emplace_back();
        for (const auto& [from_parent, face] : std::views::zip(carried, faces)) {
            from_parent = face * onward;
        }
    }
    return casters;
}

std::expected<void, DeviceError> ShadowMaps::set_map(Device& device, const Map& map,
                                                     std::span<const LightView> light_views,
                                                     const SectorGeometry& geometry,
                                                     std::size_t material_count) {
    const auto casting = casting_vertices(geometry, material_count);
    std::vector<std::optional<ShadowedView>> shadowed_views(light_views.size());
    // One for each light view, and then those that `casters_in` adds.
    std::vector<FaceProjections> projections(light_views.size());
    // Never empty, so that there is a buffer of it.
    std::vector<Vector3> openings(1);
    for (std::size_t index = 0; index < light_views.size(); ++index) {
        const auto& view = light_views.subspan(index, 1).front();
        const auto& light = map.light(view.light);
        if (!light.shadows) {
            continue;
        }
        auto& shadowed = shadowed_views.at(index).emplace();
        const bool is_one_face = light.cone && light.cone->outer <= widest_face;
        shadowed.size = is_one_face ? ShadowMapSize{.side = sides_.spot, .faces = 1}
                                    : ShadowMapSize{.side = sides_.point, .faces = cube_faces};
        // A cube's face spans 45° to either side, and a spot light's its cone.
        const auto span = is_one_face ? tan(light.cone->outer) : 1.0F;
        const auto focal = share_within_border(shadowed.size.side) / span;
        shadowed.texel = 2.0F / (focal * static_cast<float>(shadowed.size.side));
        const auto point = transform_point(view.from_light, light.location.point);
        FaceProjections faces;
        if (is_one_face) {
            const auto axis =
                Rotation::from_yaw_pitch_roll(light.cone->yaw, light.cone->pitch, Angle{});
            faces.front() = face_projection(point, view.from_light.rotation * axis, focal);
        } else {
            for (const auto& [face, orientation] : std::views::zip(faces, cube_orientations())) {
                face = face_projection(point, orientation, focal);
            }
        }
        projections.at(index) = faces;
        shadowed.casters = casters_in(light_views, index, casting, faces, projections);
        if (const auto portal = view.clip) {
            const auto triangles =
                fan_of(widened(view.opening, *portal, point, opening_border * shadowed.texel));
            shadowed.opening = Range{.first = openings.size(), .count = triangles.size()};
            openings.append_range(triangles);
        }
    }
    auto projection_buffer = upload<FaceProjections>(device, projections);
    if (!projection_buffer) {
        return std::unexpected(std::move(projection_buffer).error());
    }
    auto opening_buffer = upload<Vector3>(device, openings);
    if (!opening_buffer) {
        return std::unexpected(std::move(opening_buffer).error());
    }
    // One more than there are light views, for shaders that read ahead.
    auto map_buffer = upload<ShadowMap>(device, std::vector<ShadowMap>(light_views.size() + 1));
    if (!map_buffer) {
        return std::unexpected(std::move(map_buffer).error());
    }
    projections_ = std::move(*projection_buffer);
    openings_ = std::move(*opening_buffer);
    maps_ = std::move(*map_buffer);
    shadowed_views_ = std::move(shadowed_views);
    atlas_.reset(shadowed_views_.size());
    return {};
}

std::vector<LightViewId> ShadowMaps::choose(std::span<const LightViewId> seen, std::size_t limit) {
    const auto casts = [this](LightViewId view) {
        return shadowed_views_.at(view.index()).has_value();
    };
    for (const auto view : seen | std::views::filter(casts) | std::views::reverse) {
        atlas_.want(view);
    }
    std::vector<LightViewId> chosen;
    // Where one light view finds no place for a map of some number of faces, none that is wanted
    // less does either.
    std::array<bool, cube_faces + 1> is_full{};
    for (const auto view : seen) {
        if (chosen.size() == limit) {
            break;
        }
        const auto& shadowed = shadowed_views_.at(view.index());
        if (!shadowed || is_full.at(shadowed->size.faces) || atlas_.find(view)) {
            continue;
        }
        if (atlas_.place(view, shadowed->size)) {
            chosen.push_back(view);
        } else {
            is_full.at(shadowed->size.faces) = true;
        }
    }
    const auto [width, height] = atlas_.extent();
    std::vector<ShadowMap> maps(shadowed_views_.size());
    for (std::uint32_t index = 0; auto&& [map, shadowed] : std::views::zip(maps, shadowed_views_)) {
        if (const auto place = atlas_.find(LightViewId(index)); shadowed && place) {
            const auto side = static_cast<float>(shadowed->size.side);
            map = {
                .corner =
                    {
                        .x = static_cast<float>(place->x) / static_cast<float>(width),
                        .y = static_cast<float>(place->y) / static_cast<float>(height),
                    },
                .size =
                    {
                        .x = side / static_cast<float>(width),
                        .y = side / static_cast<float>(height),
                    },
                .first_layer = narrow<std::uint32_t>(place->layer),
                .faces = narrow<std::uint32_t>(shadowed->size.faces),
                .texel = shadowed->texel,
            };
        }
        ++index;
    }
    std::ranges::copy(std::as_bytes(std::span(maps)), maps_.memory().begin());
    return chosen;
}

void ShadowMaps::record(const Device& device, VkCommandBuffer commands,
                        std::span<const LightViewId> views, std::uint64_t vertices) const {
    if (views.empty()) {
        return;
    }
    record_image_barrier(commands, image_.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, shadow_read,
                         depth_attachment_access, aspects_of(shadow_depth_format));
    for (const auto view : views) {
        const auto& shadowed = shadowed_views_.at(view.index());
        const auto place = atlas_.find(view);
        if (!shadowed || !place) {
            continue;
        }
        const auto side = narrow<std::uint32_t>(shadowed->size.side);
        const VkRect2D tile{
            .offset = {.x = narrow<std::int32_t>(place->x), .y = narrow<std::int32_t>(place->y)},
            .extent = {.width = side, .height = side},
        };
        const bool is_cube = shadowed->size.faces == cube_faces;
        // Depth is cleared to infinitely far away, in the tile alone, or for a light view that
        // starts at a portal, near enough to shadow everything until its opening is drawn.
        const VkRenderingAttachmentInfo depth{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = is_cube ? image_.view() : layers_.at(place->layer).get(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.depthStencil = {.depth = shadowed->opening ? shadowed_depth : 0.0F}},
        };
        const VkRenderingInfo rendering{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = tile,
            .viewMask = views_of(shadowed->size.faces),
            .pDepthAttachment = &depth,
        };
        vkCmdBeginRendering(commands, &rendering);
        const VkViewport viewport{
            .x = static_cast<float>(place->x),
            .y = static_cast<float>(place->y),
            .width = static_cast<float>(side),
            .height = static_cast<float>(side),
            .maxDepth = 1.0F,
        };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &tile);
        const auto& pipelines = is_cube ? cube_ : one_face_;
        // Draws runs of vertices of some casters, or of the opening, which takes the light view's
        // own projections, as its first casters do.
        const auto draw = [&](const PipelineHandle& pipeline, const Casters& casters,
                              std::span<const Range> runs) {
            const CasterConstants constants{
                .vertices = vertices,
                .projections =
                    projections_.address() + (casters.projections * sizeof(FaceProjections)),
                .opening = openings_.address(),
                .entry = casters.entry,
                .exit = casters.exit,
            };
            device.record_binding(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.get(),
                                  std::as_bytes(std::span(&constants, 1)));
            for (const auto& run : runs) {
                vkCmdDraw(commands, narrow<std::uint32_t>(run.count), 1,
                          narrow<std::uint32_t>(run.first), 0);
            }
        };
        if (shadowed->opening) {
            draw(pipelines.opening, shadowed->casters.front(), std::span(&*shadowed->opening, 1));
        }
        for (const auto& casters : shadowed->casters) {
            draw(pipelines.facing, casters, casters.vertices);
            draw(pipelines.from_behind, casters, casters.vertices);
        }
        vkCmdEndRendering(commands);
    }
    record_image_barrier(commands, image_.get(), VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depth_attachment_access,
                         shadow_read, aspects_of(shadow_depth_format));
}

} // namespace wulfhilde::detail
