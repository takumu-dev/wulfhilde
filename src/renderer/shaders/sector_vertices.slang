// The vertices that a map's sectors are drawn from, whichever pass draws them.
#language slang 2026
module sector_vertices;

// One corner of a triangle of a sector's surface or sky, in the sector's coordinates, with what
// shades it.
public struct SectorVertex {
    public float3 position;
    // Where the material's textures are sampled, in repeats from an image's top-left corner.
    public float2 texture_coordinates;
    // Out of the surface, into the sector.
    public float3 normal;
    // The way u runs on the surface, and in w, 1 where v runs the way of the normal's cross product
    // with it and -1 where it runs the other way.
    public float4 tangent;
    // What shades it, by its index among the materials: the surface's material, or the sky.
    public uint material;
    public uint sector;
};
