struct RectPush
{
  float4 rect;
  float4 color;
  float2 canvasSize;
  // Direction of the rect's width edge; (1, 0) for axis-aligned rects, anything else rotates about rect.xy.
  float2 axis;
};

[[vk::push_constant]] ConstantBuffer<RectPush> pushData;

struct VertexOutput
{
  float4 position : SV_Position;
  [[vk::location(0)]] float4 color : COLOR0;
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
  float2 u = pushData.axis;
  float2 v = float2(-u.y, u.x);
  float2 quad = kQuad[vertexIndex] * pushData.rect.zw;
  float2 local = pushData.rect.xy + quad.x * u + quad.y * v;
  float2 ndc = float2((local.x / pushData.canvasSize.x) * 2.0 - 1.0, (local.y / pushData.canvasSize.y) * 2.0 - 1.0);

  VertexOutput output;
  output.position = float4(ndc, 0.0, 1.0);
  output.color = pushData.color;
  return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target
{
  return input.color;
}
