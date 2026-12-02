Texture2D panel : register(t0);
SamplerState panelSampler : register(s0);

// The settings panel is drawn as a textured quad.
struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Vertex panelVertex(uint id : SV_VertexID) {
    Vertex vertex;
    vertex.uv = float2(id & 1, id >> 1);
    vertex.position = float4(vertex.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return vertex;
}

float4 panelPixel(Vertex vertex) : SV_Target {
    return float4(panel.Sample(panelSampler, vertex.uv).rgb, 1);
}
