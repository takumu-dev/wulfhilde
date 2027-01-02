// Point and spot lights as the shaders shade them, and the clusters each view is cut into, which
// hold the lights that may reach each one. A view's screen is cut into columns and rows, and its
// depth into slices that grow wider with distance, so that each cluster is a piece of its frustum
// about as deep as it is wide.
#language slang 2026
module lights;
import planes;

// A point or spot light in one of its light views, in the coordinates of the sectors it reaches
// there: where it is, or its image through the portals between.
public struct LightShading {
    public float3 position;
    // How far its light reaches.
    public float range;
    // Its luminous intensity in candelas, in each channel.
    public float3 intensity;
    // The way a spot light's axis points, a unit vector.
    public float3 direction;
    // What a spot light's attenuation takes from the cosine of the angle from its axis: the
    // cosine times the scale plus the offset, which is 0 at its outer angle and 1 at its inner one.
    // A point light's scale is 0 and its offset 1.
    public float cone_scale;
    public float cone_offset;
    // The plane of the portal the light view starts at, facing beyond it, where its light falls. The
    // light's own light view has every point beyond it.
    public Plane clip;
};

// What clustering and shading know of a view's lights.
public struct ViewLighting {
    // From the coordinates of the view's sectors into clip space.
    public float4x4 view_projection;
    // What a point's distance to the right and down of the eye, over its distance ahead, is
    // multiplied by to give its normalised device coordinates.
    public float2 focal;
    // The size of the frame, in pixels.
    public float2 extent;
    // The view's lights among the frame's, each as `light_view_of` and `place_of` read it. Those of
    // one light at one place come one after another.
    public uint first_light;
    public uint light_count;
    // The view's clusters among the frame's.
    public uint first_cluster;
    // How many words of 32 bits each light's bits for the sectors its light view holds take.
    public uint sector_words;
};

public static const uint cluster_columns = 16;
public static const uint cluster_rows = 9;
public static const uint cluster_slices = 24;
public static const uint clusters_per_view = cluster_columns * cluster_rows * cluster_slices;

// How many lights a view may have, and the words that a cluster's bit for each of them takes.
public static const uint lights_per_view = 256;
public static const uint cluster_words = lights_per_view / 32;

// The distances ahead of the eye that the slices run between: from the near plane to farther than
// anything in a map, the last slice reaching on without end.
static const float slices_near = 0.05;
static const float slices_far = 16384.0;

// The light view that an entry of a view's list of lights names, by its index among the map's.
public uint light_view_of(uint listed) {
    return listed & 0xFFFFFF;
}

// Which of the places that the view's lights are at an entry's is: the same for the light views
// that have one light at one place.
public uint place_of(uint listed) {
    return listed >> 24;
}

// The slice a distance ahead of the eye lies in.
public uint slice_of(float depth) {
    let fraction = log2(max(depth, slices_near) / slices_near) / log2(slices_far / slices_near);
    return min(uint(fraction * float(cluster_slices)), cluster_slices - 1);
}

// The distance ahead of the eye where a slice begins, which is where the slice before it ends.
public float slice_start(uint slice) {
    return slices_near * exp2(log2(slices_far / slices_near) * float(slice) / float(cluster_slices));
}

// The light a light gives a point on a surface facing it, in lux in each channel: its intensity
// over the square of the distance, windowed so that it falls smoothly to 0 at its range, as
// Karis gives it, and faded across a spot light's cone, by the square of its attenuation's line,
// as glTF has it. Within a centimetre, it is as at a centimetre. Whether it falls there at all is
// for `falls_on` to say.
//
// \param toward_light The way from the point to the light, a unit vector.
public float3 light_reaching(LightShading light, float3 point, out float3 toward_light) {
    let to_light = light.position - point;
    let exact_squared = dot(to_light, to_light);
    toward_light = to_light * rsqrt(max(exact_squared, 1e-12));
    let distance_squared = max(exact_squared, 0.0001);
    let reach = distance_squared / (light.range * light.range);
    let window = saturate(1.0 - (reach * reach));
    let cone =
        saturate((dot(-toward_light, light.direction) * light.cone_scale) + light.cone_offset);
    return light.intensity * (window * window * cone * cone / distance_squared);
}

// Whether a light's light falls on a point in its light view: beyond the plane of the portal it
// comes through, if it comes through one.
public bool falls_on(LightShading light, float3 point) {
    return beyond(light.clip, point) >= 0.0;
}
