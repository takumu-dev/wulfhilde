// How much of a light reaches a point past what stands between them, from the light's shadow map:
// the depth of what the light sees first each way it shines, in tiles of an atlas.
#language slang 2026
module shadows;

// Where a light view's shadow map lies in the atlas.
public struct ShadowMap {
    // The corner of its tile nearest the atlas's origin, and the tile's size, in texture
    // coordinates.
    public float2 corner;
    public float2 size;
    // The layer of its first face. A point light's other faces lie in the layers after it, in tiles
    // at the same place.
    public uint first_layer;
    // How many faces it has: 6 for a cube round the light, 1 for a spot light's cone, and 0 for a
    // light without a shadow map, whose light nothing blocks.
    public uint faces;
    // How wide a texel is at a distance of 1 ahead of the light.
    public float texel;
};

// The faces a light's shadow map may have.
public static const uint shadow_faces = 6;

// How far along its normal a surface is taken to lie from where it is, in texels, so that a light
// that grazes it doesn't find it in its own shadow.
static const float normal_offset = 1.5;

// The face of a point light's shadow map that a way from the light lies in: toward +X, +Y, -X, -Y,
// +Z and -Z in turn.
uint face_toward(float3 from_light) {
    let size = abs(from_light);
    if (size.z > max(size.x, size.y)) {
        return from_light.z > 0.0 ? 4 : 5;
    }
    if (size.x > size.y) {
        return from_light.x > 0.0 ? 0 : 2;
    }
    return from_light.y > 0.0 ? 1 : 3;
}

// The fraction of a light's light that reaches a point of a surface: the share of its shadow map's
// texels round the point that hold nothing nearer the light, weighted by how near they lie.
//
// \param map Where the light's shadow map lies.
// \param projections From the coordinates the light shines in into each face's clip space.
// \param atlas The atlas.
// \param compare A sampler that filters whether a depth is at least what the atlas holds.
// \param light_position Where the light is.
// \param point The point, in the same coordinates.
// \param normal The surface's normal.
public float light_past_shadows(ShadowMap map, float4x4* projections, Texture2DArray<float> atlas,
                                SamplerComparisonState compare, float3 light_position, float3 point,
                                float3 normal) {
    if (map.faces == 0) {
        return 1.0;
    }
    let offset = normal * (normal_offset * map.texel * length(point - light_position));
    let receiver = point + offset;
    let face = map.faces == 1 ? 0 : face_toward(receiver - light_position);
    let clip = mul(projections[face], float4(receiver, 1.0));
    let depth = clip.z / clip.w;
    // Each sample filters between four texels, so four of them, each half a texel off both ways,
    // cover three texels each way. None reaches into another tile, for a face's share of what its
    // light sees ends a few texels short of its tile's edges.
    float3 atlas_size;
    atlas.GetDimensions(atlas_size.x, atlas_size.y, atlas_size.z);
    let texel = 1.0 / atlas_size.xy;
    let center = map.corner + (((clip.xy / clip.w * 0.5) + 0.5) * map.size);
    let layer = float(map.first_layer + face);
    var lit = 0.0;
    for (int corner = 0; corner < 4; ++corner) {
        let step = (float2(corner & 1, corner >> 1) - 0.5) * texel;
        lit += atlas.SampleCmpLevelZero(compare, float3(center + step, layer), depth);
    }
    return lit / 4.0;
}
