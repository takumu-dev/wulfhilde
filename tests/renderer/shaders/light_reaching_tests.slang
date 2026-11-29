// Evaluates the light the renderer's point and spot lights give points, over a table of lights and
// points: the illuminance in each channel, and the way from the point to the light.
#language slang 2026
import lights;

struct LightRow {
    LightShading light;
    float3 point;
};

struct LightReached {
    float3 illuminance;
    float3 toward_light;
};

struct LightTable {
    uint row_count;
    LightRow* inputs;
    LightReached* results;
};

[vk::push_constant] ConstantBuffer<LightTable> table;

[shader("compute")]
[numthreads(64, 1, 1)]
void light_reaching_rows(uint3 id : SV_DispatchThreadID) {
    if (id.x < table.row_count) {
        let row = table.inputs[id.x];
        LightReached reached;
        reached.illuminance = light_reaching(row.light, row.point, reached.toward_light);
        table.results[id.x] = reached;
    }
}
