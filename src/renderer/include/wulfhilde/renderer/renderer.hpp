/// \file
/// The renderer, which draws with the GPU through Vulkan.

#pragma once

#include <wulfhilde/assets/map_assets.hpp>
#include <wulfhilde/platform/window.hpp>
#include <wulfhilde/renderer/camera.hpp>
#include <wulfhilde/renderer/device_error.hpp>
#include <wulfhilde/renderer/extent.hpp>
#include <wulfhilde/renderer/frame_measurement.hpp>
#include <wulfhilde/renderer/image.hpp>
#include <wulfhilde/renderer/renderer_settings.hpp>
#include <wulfhilde/world/map.hpp>

#include <expected>
#include <memory>
#include <string_view>

namespace wulfhilde {

namespace detail {

/// The Vulkan device a renderer draws with, and everything it owns on it.
class Device;

/// What a renderer draws with on its device: its pipelines, the map's geometry, and its targets.
class Drawing;

/// How a renderer shows its frames in a window: the window's surface and swapchain.
class Presentation;

} // namespace detail

/// Draws with the GPU, through Vulkan 1.3 or newer.
///
/// It comes up only on a device that has every feature it needs: descriptor indexing,
/// `multiDrawIndirect` and `drawIndirectCount`, `shaderClipDistance`, `scalarBlockLayout`,
/// `samplerAnisotropy`, a 32-bit float depth format with stencil, one without that samplers can
/// compare and filter, and what Vulkan 1.3 guarantees.
/// It takes up Vulkan 1.4 where the device has it, and never needs it. Like every module, it is
/// used from one thread. It draws frames into a window, or images into memory, or both.
///
/// It draws only what a camera can see of a map. Walking from the camera's sector through each
/// opening it sees into the sector beyond, it finds the part of the image each sector may be seen
/// in, which shrinks at each opening. It then leaves out each of those sectors' surfaces that lies
/// wholly outside its sector's part of the image, and draws the rest, one draw for each.
///
/// It shades with the map's point and spot lights in clustered forward shading. Each view's screen
/// is cut into tiles, and its depth into slices that widen with distance, and a compute pass finds
/// which of the view's lights reach into each of those clusters. A view's lights are those whose
/// light views hold any sector it sees, and of more than 256, the 256 whose range reaches nearest
/// its eye. Each surface then shades with the lights of its cluster whose light views hold its
/// sector.
///
/// A light's shadows come from its shadow map: how far the light sees each way it shines, in a cube
/// of six faces for a point light, or a spot light wider than 60° from its axis to its edge, and in
/// one face for any other spot light. Shadow maps are kept in one atlas of a fixed size, which the
/// settings give, and rendered only when their light comes into sight without one, a few a frame.
/// When the atlas is full, those of the lights seen least recently give up their places.
///
/// It draws a map in linear light into a multisampled target of 16-bit floats, with 32-bit float
/// depth, reversed so that it is 1 at the near plane, 5 cm from the eye, and 0 infinitely far
/// away. It meters the exposure from a histogram of the luminance of each pixel's first sample,
/// within the map's exposure range, and moves the exposure toward that, less the map's
/// compensation, at the adaptation speed its settings give, unless they pin it. AgX then
/// tone-maps each sample at that exposure, averages a pixel's samples, and writes the image in
/// sRGB.
class Renderer {
  public:
    /// Creates a renderer that draws frames into a window, and images too.
    ///
    /// It takes the first device that has every feature it needs and can show frames in the
    /// window, preferring a GPU of its own to one built into the processor, and either of those to
    /// any other.
    ///
    /// \param window The window, which must outlive the renderer.
    /// \param settings How the renderer is set up.
    /// \return The renderer, or why it couldn't come up, naming what each device lacks when none
    ///         has every feature it needs, or the sample counts the device has when it lacks the
    ///         one asked for.
    [[nodiscard]] static std::expected<Renderer, DeviceError> create(Window& window,
                                                                     RendererSettings settings);

    /// Creates a renderer that draws into images, with no window.
    ///
    /// It takes the first device that has every feature it needs, preferring a GPU of its own to
    /// one built into the processor, and either of those to any other.
    ///
    /// \param settings How the renderer is set up.
    /// \return The renderer, or why it couldn't come up, naming what each device lacks when none
    ///         has every feature it needs, or the sample counts the device has when it lacks the
    ///         one asked for.
    [[nodiscard]] static std::expected<Renderer, DeviceError>
    create_headless(RendererSettings settings);

    /// Takes over another renderer's device, leaving that renderer empty, fit only to be destroyed
    /// or assigned to.
    ///
    /// \param other The renderer to take from.
    Renderer(Renderer&& other) noexcept;

    /// Takes over another renderer's device, releasing this one's first.
    ///
    /// \param other The renderer to take from.
    /// \return This renderer.
    Renderer& operator=(Renderer&& other) noexcept;

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    /// Waits for the device to finish its work, then releases it.
    ~Renderer();

    /// Returns the name of the device the renderer draws with, as its driver gives it.
    [[nodiscard]] std::string_view device_name() const noexcept;

    /// Returns the device's driver: its name, then what it says of itself, such as its version.
    [[nodiscard]] std::string_view driver() const noexcept;

    /// Uploads a map to the device, in place of any map set before, to draw from then on.
    ///
    /// Each sector is triangulated into a range of vertices of its own: its walls, and its floor
    /// and ceiling, concave or not. Every surface is drawn opaque, from the front only, with its
    /// material's glTF metallic-roughness properties, each its factor times its texture: its
    /// sector's ambient light, a uniform environment of light from every direction, is reflected as
    /// glTF's BRDF reflects it, darkened by the material's ambient occlusion, and its normal
    /// texture tilts the surface's normal along the material's u and v. Roughness is widened where
    /// the normal changes faster than the pixels can show, so that highlights don't sparkle. The
    /// material's emission glows on top, at the surface's nits or else the material's, and lights
    /// nothing else. Each of the map's images is uploaded with its mip chain, and repeats across
    /// the surfaces whose materials read it, laid on them as the map says: on a wall, u runs from
    /// the wall's start to the right, as the wall is seen from its sector, and v is height; on a
    /// floor or a ceiling, u and v are X and Y; and each surface's offset, rotation and scale move
    /// the material from there. A floor or a ceiling that is a sky shows its backdrop instead,
    /// infinitely far away: each pixel shows the backdrop's image in the direction it is seen, in
    /// the sector's coordinates, at the sky's nits or else the backdrop's.
    ///
    /// Each point and spot light floods once, from its sector through each opening it lies in front
    /// of and that lies partly within its range, into the sector beyond and on from there, and
    /// these sectors are its light view. Where a view starts, at a transformed portal or at an
    /// opening into space another sector shares, a light view nested in that one starts, as deep as
    /// the settings' nested light view limit: beyond a transformed portal the light shines on as a
    /// virtual light, its image under the portal transform, and lights only what lies beyond the
    /// portal's plane. A light that reaches a surface from one place in more than one of its light
    /// views, such as through two doors, falls on it once.
    /// A surface in one of its light views reflects its light as glTF's BRDF does, if the light
    /// lies in front of the surface: its lumens spread over the whole sphere, so that a spot light
    /// is as bright within its cone as a point light of the same lumens, in its colour, over the
    /// square of its distance, windowed to fall smoothly to nothing at its range, and across a spot
    /// light's cone, faded from its full level at its inner angle to nothing at its outer one.
    ///
    /// A light casts shadows unless its `shadows` is false: what reaches a surface is what the
    /// light sees past everything that casts in the sectors of its light view, which is every
    /// surface but a sky, from either side. In a nested light view it sees only through the
    /// portal's opening, and past what casts in the light views that one is nested in, as far as
    /// the portals it leaves them by. Shadows are filtered over three texels of the light's
    /// shadow map. The shadow maps of the lights that an eye 1.65 m above the start position may
    /// see, whichever way it looks, are rendered here, nearest first, as many as the settings'
    /// shadow atlas holds. The rest are rendered as their lights come into sight, and a light
    /// shines without shadows while it has no shadow map: until a frame within its limit renders
    /// it, or while those of nearer lights leave it no place in the atlas.
    ///
    /// \param map The map. The renderer keeps a reference to it, so it must outlive the renderer,
    ///            or the next call of `set_map`.
    /// \param assets The map's assets, loaded for this map. The renderer copies what it needs.
    /// \return Nothing, or what failed on the device, which leaves no map set.
    [[nodiscard]] std::expected<void, DeviceError> set_map(const Map& map, const MapAssets& assets);

    /// Draws a frame of the map that is set, as a camera sees it, and shows it in the window.
    ///
    /// The frame fills the window's drawable area, at its pixels. When the window's size has
    /// changed, the renderer first makes its swapchain and targets anew at the new size. A window
    /// with no area, such as one minimised, shows nothing, and the frame is skipped. A frame is
    /// shown at the display's next refresh, which paces a program that draws in a loop.
    ///
    /// \param camera Where the frame is seen from, in a sector of the map that is set.
    /// \return Nothing, or what failed on the device.
    [[nodiscard]] std::expected<void, DeviceError> draw(const Camera& camera);

    /// Draws an image of the map that is set, as a camera sees it.
    ///
    /// An image is drawn as a frame is, and its exposure adapts from the frame or image before it,
    /// as a frame's does.
    ///
    /// \param camera Where the image is seen from, in a sector of the map that is set.
    /// \param extent The image's size, neither side of it zero.
    /// \return The image, or what failed on the device.
    [[nodiscard]] std::expected<Image, DeviceError> render_image(const Camera& camera,
                                                                 Extent extent);

    /// Draws a frame of the map that is set, as a camera sees it, into an image of the renderer's
    /// own that is neither shown nor read back, and measures what it cost.
    ///
    /// The frame is drawn as an image is, and its exposure adapts as an image's does. The frame is
    /// done when this returns, so its GPU time is all of the GPU's work, with none of the work of
    /// the frames around it. Only a renderer created to measure frames measures them.
    ///
    /// \param camera Where the frame is seen from, in a sector of the map that is set.
    /// \param extent The frame's size, neither side of it zero.
    /// \return What the frame cost, or what failed on the device.
    [[nodiscard]] std::expected<FrameMeasurement, DeviceError> measure_frame(const Camera& camera,
                                                                             Extent extent);

  private:
    /// Makes a renderer on a device, for a window or for none.
    ///
    /// \param window The window to draw frames into, or none.
    /// \param settings How the renderer is set up.
    /// \return The renderer, or why it couldn't come up.
    [[nodiscard]] static std::expected<Renderer, DeviceError> create_for(Window* window,
                                                                         RendererSettings settings);

    /// Makes a renderer of a device that has come up, with what it draws with there.
    ///
    /// \param device The device.
    /// \param drawing What the renderer draws with on the device.
    /// \param presentation How it shows frames in its window, or none for a renderer without one.
    Renderer(std::unique_ptr<detail::Device> device, std::unique_ptr<detail::Drawing> drawing,
             std::unique_ptr<detail::Presentation> presentation) noexcept;

    /// The device the renderer draws with, which outlives what is made on it.
    std::unique_ptr<detail::Device> device_;

    /// What the renderer draws with on its device.
    std::unique_ptr<detail::Drawing> drawing_;

    /// How the renderer shows frames in its window, or none for a renderer without one.
    std::unique_ptr<detail::Presentation> presentation_;

    /// The map that is set, or none.
    const Map* map_ = nullptr;
};

} // namespace wulfhilde
