// Draws a textured rectangle into the render target. The vertex stage is also used by
// viewport_composite.slang, which supplies its own fragment stage.

struct ComposePush
{
  float4 rect;
  float2 targetSize;
};

[[vk::push_constant]] ConstantBuffer<ComposePush> pushData;

[[vk::binding(0, 0)]] Sampler2D panelTexture;

struct VertexOutput
{
  float4 position : SV_Position;
  [[vk::location(0)]] float2 uv : TEXCOORD0;
};

static const float2 kQuad[6] = {
  float2(0.0, 0.0),
  float2(1.0, 0.0),
  float2(1.0, 1.0),
  float2(0.0, 0.0),
  float2(1.0, 1.0),
  float2(0.0, 1.0),
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIndex : SV_VertexID)
{
  float2 quad = kQuad[vertexIndex];
  float2 position = pushData.rect.xy + quad * pushData.rect.zw;
  float2 ndc = float2((position.x / pushData.targetSize.x) * 2.0 - 1.0,
                      (position.y / pushData.targetSize.y) * 2.0 - 1.0);

  VertexOutput output;
  output.position = float4(ndc, 0.0, 1.0);
  output.uv = float2(quad.x, 1.0 - quad.y);
  return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target
{
  return panelTexture.Sample(input.uv);
}
