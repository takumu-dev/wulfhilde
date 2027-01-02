// Draws what casts a light's shadows in one of its light views into the light view's shadow map:
// the surfaces of the sectors it holds, into every face at once, keeping their depth alone. Where
// the light view starts at a portal, its map is cleared to shadow, the opening that the light comes
// through is drawn into it first, infinitely far away, and so are the surfaces on the light's side
// of the portal, each in its own sector's coordinates.
#language slang 2026
import planes;
import sector_vertices;

struct CasterConstants {
    SectorVertex* vertices;
    // From the coordinates of the casters' sectors into each face's clip space.
    float4x4* projections;
    // The corners of the triangles of the opening that the light comes through, in the coordinates of
    // the light view's sectors.
    float3* opening;
    // The planes that the casters are drawn beyond: that of the portal that the light comes to them
    // through, facing away from the light, and that of the portal it leaves them by, facing back.
    // Where there is no such portal, every point lies beyond the plane.
    Plane entry;
    Plane exit;
};

[vk::push_constant] ConstantBuffer<CasterConstants> casters;

struct Placed {
    float4 position : SV_Position;
    float clip[2] : SV_ClipDistance;
};

[shader("vertex")]
Placed place_caster(uint vertex : SV_VulkanVertexID, uint face : SV_ViewID) {
    let corner = casters.vertices[vertex].position;
    Placed placed;
    placed.position = mul(casters.projections[face], float4(corner, 1.0));
    placed.clip[0] = beyond(casters.entry, corner);
    placed.clip[1] = beyond(casters.exit, corner);
    return placed;
}

[shader("vertex")]
float4 place_light_opening(uint vertex : SV_VulkanVertexID, uint face : SV_ViewID) : SV_Position {
    var position = mul(casters.projections[face], float4(casters.opening[vertex], 1.0));
    position.z = 0.0;
    return position;
}
