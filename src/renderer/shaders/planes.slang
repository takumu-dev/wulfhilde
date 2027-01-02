// Planes that cut space in two: what a view or a light view shows lies beyond the plane of the portal
// it starts at.
#language slang 2026
module planes;

// The points p where dot(normal, p) == distance, facing where its normal points. One with a normal
// of zero and a distance of -1 has every point beyond it.
public struct Plane {
    public float3 normal;
    public float distance;
};

// How far a point lies beyond a plane, which a clip distance keeps where it is 0 or more.
public float beyond(Plane plane, float3 point) {
    return dot(plane.normal, point) - plane.distance;
}
