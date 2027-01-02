// Finds which of each view's lights may reach each of its clusters: those whose range reaches into
// the box that holds the cluster's piece of the view's frustum, in the eye's own axes. Each cluster
// keeps a bit for each of its view's lights.
#language slang 2026
import lights;

struct ClusteringConstants {
    ViewLighting* views;
    LightShading* lights;
    // Each view's lights, by the indices of their light views among the map's.
    uint* view_lights;
    // Each cluster's words of bits, view by view.
    uint* clusters;
};

[vk::push_constant] ConstantBuffer<ClusteringConstants> clustering;

static const uint group_size = 64;

// One thread for each cluster, and a row of groups for each view.
[shader("compute")]
[numthreads(group_size, 1, 1)]
void assign_lights(uint3 thread : SV_DispatchThreadID) {
    let cluster = thread.x;
    if (cluster >= clusters_per_view) {
        return;
    }
    let view = clustering.views[thread.y];
    let column = cluster % cluster_columns;
    let row = (cluster / cluster_columns) % cluster_rows;
    let slice = cluster / (cluster_columns * cluster_rows);
    let grid = float2(cluster_columns, cluster_rows);
    let screen_min = ((float2(column, row) / grid) * 2.0) - 1.0;
    let screen_max = ((float2(column + 1, row + 1) / grid) * 2.0) - 1.0;
    let near = slice_start(slice);
    let far = slice_start(slice + 1);
    // The eye's own axes run to the right, down and ahead, so that a point's normalised device
    // coordinates are its first two over its third, times the focal factors.
    let lowest = float3(min(screen_min * near, screen_min * far) / view.focal, near);
    let highest = float3(max(screen_max * near, screen_max * far) / view.focal, far);

    let first_word = (view.first_cluster + cluster) * cluster_words;
    for (uint word = 0; word < cluster_words; ++word) {
        uint bits = 0;
        for (uint bit = 0; bit < 32 && (word * 32) + bit < view.light_count; ++bit) {
            let index = (word * 32) + bit;
            let light = clustering.lights[clustering.view_lights[view.first_light + index]];
            let clip = mul(view.view_projection, float4(light.position, 1.0));
            let centre = float3(clip.xy / view.focal, clip.w);
            let gap = centre - clamp(centre, lowest, highest);
            if (dot(gap, gap) < light.range * light.range) {
                bits |= 1u << bit;
            }
        }
        clustering.clusters[first_word + word] = bits;
    }
}
