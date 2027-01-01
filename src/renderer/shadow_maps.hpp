// The shadow maps of a map's point and spot lights: the depth of what each light sees first, in the
// tiles of one atlas, rendered when a light comes into sight and kept as long as there is room.
#pragma once

#include "bindless_descriptors.hpp"
#include "device.hpp"
#include "light_views.hpp"
#include "memory.hpp"
#include "owned_handle.hpp"
#include "sector_geometry.hpp"
#include "shadow_atlas.hpp"
#include "vulkan.hpp"
#include <wulfhilde/core/rotation.hpp>
#include <wulfhilde/core/vector2.hpp>
#include <wulfhilde/renderer/device_error.hpp>
#include <wulfhilde/renderer/renderer_settings.hpp>
#include <wulfhilde/world/ids.hpp>
#include <wulfhilde/world/map.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace wulfhilde::detail {

/// The C++ twin of the shadow shaders' `ShadowMap`: where a light's shadow map lies in the atlas.
struct ShadowMap {
    Vector2 corner;
    Vector2 size;
    std::uint32_t first_layer = 0;
    std::uint32_t faces = 0;
    float texel = 0.0F;
};

/// What the sector shaders read shadows through.
struct ShadowShading {
    /// The address of each light's `ShadowMap`.
    std::uint64_t maps = 0;
    /// The address of the matrices each light's faces project by, `cube_faces` for each light.
    std::uint64_t projections = 0;
    DescriptorHandle atlas;
    DescriptorHandle sampler;
};

/// The ways that the six sides of a cube round a point look, in the order that the shaders have the
/// faces of a point light's shadow map: toward +X, +Y, -X, -Y, +Z and -Z.
[[nodiscard]] std::array<Rotation, cube_faces> cube_orientations();

/// The shadow maps of the lights of the map that is set.
///
/// Each light that casts shadows has one of its own: a point light's is the six faces of a cube
/// round it, drawn in one multiview pass, and a spot light's is one face that holds its cone, or a
/// cube's where its cone is too wide for one. What casts in it is every surface of the sectors its
/// light view holds, seen from either side, and never a sky or a portal's opening. Nothing in a map
/// moves, so a shadow map holds until its place in the atlas is taken.
class ShadowMaps {
  public:
    /// Makes the atlas, the pipeline that draws into it and the sampler that compares with it.
    [[nodiscard]] static std::expected<ShadowMaps, DeviceError>
    create(Device& device, const RendererSettings& settings);

    /// Takes a map's lights in place of any before, with no shadow map rendered.
    ///
    /// \param device The device this was made on.
    /// \param map The map.
    /// \param light_views Each of its lights' light views, in order of their IDs.
    /// \param geometry Its sectors as triangles.
    /// \param material_count How many of the geometry's shadings are the map's materials.
    [[nodiscard]] std::expected<void, DeviceError> set_map(Device& device, const Map& map,
                                                           std::span<const LightView> light_views,
                                                           const SectorGeometry& geometry,
                                                           std::size_t material_count);

    /// Gives places in the atlas to those of the lights a frame sees that cast shadows and have
    /// none, and tells the shaders where each light's shadow map lies, once no work that reads
    /// them is pending.
    ///
    /// \param seen The lights the frame sees, each once, nearest first.
    /// \param limit How many shadow maps may be rendered.
    /// \return The lights whose shadow maps are to be rendered before the frame reads them.
    [[nodiscard]] std::vector<LightId> choose(std::span<const LightId> seen, std::size_t limit);

    /// Records the rendering of shadow maps that `choose` returned, from the map's vertices at an
    /// address, ahead of the fragment shaders that read them.
    void record(const Device& device, VkCommandBuffer commands, std::span<const LightId> lights,
                std::uint64_t vertices) const;

    /// What the sector shaders read shadows through.
    [[nodiscard]] ShadowShading shading() const noexcept {
        return {
            .maps = maps_.address(),
            .projections = projections_.address(),
            .atlas = atlas_descriptor_,
            .sampler = sampler_descriptor_,
        };
    }

  private:
    // A view of each layer of the atlas, for shadow maps of one face.
    using LayerViews = std::array<ImageViewHandle, cube_faces>;

    // How many texels a side of a face is, for a point light's shadow map and for a spot light's.
    struct Sides {
        std::size_t point = 0;
        std::size_t spot = 0;
    };

    // The pipelines that draw the surfaces that face a light, and those it sees from behind.
    struct Pipelines {
        PipelineHandle facing;
        PipelineHandle from_behind;
    };

    // A light that casts shadows: how large its shadow map is, how wide a texel of it is at a
    // distance of 1 ahead of the light, and the vertices of what casts in it.
    struct Caster {
        ShadowMapSize size;
        float texel = 0.0F;
        std::vector<Range> vertices;
    };

    // Makes the pipelines that draw into a number of faces at once.
    [[nodiscard]] static std::expected<Pipelines, DeviceError>
    create_pipelines(const Device& device, std::size_t faces);

    ShadowMaps(ShadowAtlas atlas, GpuImage image, LayerViews layers,
               DescriptorHandle atlas_descriptor, Pipelines one_face, Pipelines cube,
               SamplerHandle sampler, DescriptorHandle sampler_descriptor, Buffer projections,
               Buffer maps, Sides sides) noexcept;

    ShadowAtlas atlas_;
    GpuImage image_;
    LayerViews layers_;
    DescriptorHandle atlas_descriptor_;
    // What draws into one face, and into the six of a cube at once.
    Pipelines one_face_;
    Pipelines cube_;
    SamplerHandle sampler_;
    DescriptorHandle sampler_descriptor_;
    Buffer projections_;
    Buffer maps_;
    Sides sides_;
    // Each of the map's lights, by its index, or nothing for one that casts no shadows.
    std::vector<std::optional<Caster>> casters_;
};

} // namespace wulfhilde::detail
