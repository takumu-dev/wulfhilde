// Draws what casts a light's shadows into its shadow map: the surfaces of the sectors its light
// view holds, into every face at once, keeping their depth alone.
#language slang 2026
import sector_vertices;

struct CasterConstants {
    SectorVertex* vertices;
    // From the coordinates of the light view's sectors into each face's clip space.
    float4x4* projections;
};

[vk::push_constant] ConstantBuffer<CasterConstants> casters;

[shader("vertex")]
float4 place_caster(uint vertex : SV_VulkanVertexID, uint face : SV_ViewID) : SV_Position {
    return mul(casters.projections[face], float4(casters.vertices[vertex].position, 1.0));
}
