struct ImagePush
{
  float4 rect;
  float4 color;
  float2 canvasSize;
};

[[vk::push_constant]] ConstantBuffer<ImagePush> pushData;

[[vk::binding(0, 0)]] Sampler2D image;

struct VertexOutput
{
  float4 position : SV_Position;
  [[vk::location(0)]] float2 uv : TEXCOORD0;
  [[vk::location(1)]] float4 color : COLOR0;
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
  float2 local = pushData.rect.xy + quad * pushData.rect.zw;
  float2 ndc = float2((local.x / pushData.canvasSize.x) * 2.0 - 1.0, (local.y / pushData.canvasSize.y) * 2.0 - 1.0);

  VertexOutput output;
  output.position = float4(ndc, 0.0, 1.0);
  output.uv = quad;
  output.color = pushData.color;
  return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target
{
  // Straight-alpha texel multiplied by the tint; white icons take on the tint color.
  return image.Sample(input.uv) * input.color;
}
