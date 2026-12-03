struct TextPush
{
  float4 rect;
  float4 uvRect;
  float4 color;
  float2 canvasSize;
  float pxRange;
};

[[vk::push_constant]] ConstantBuffer<TextPush> pushData;

[[vk::binding(0, 0)]] Sampler2D msdfAtlas;

struct VertexOutput
{
  float4 position : SV_Position;
  [[vk::location(0)]] float2 uv : TEXCOORD0;
  [[vk::location(1)]] float4 color : COLOR0;
  [[vk::location(2)]] float pxRange : TEXCOORD1;
};

static const float2 kQuad[6] = {
  float2(0.0, 0.0),
  float2(1.0, 0.0),
  float2(1.0, 1.0),
  float2(0.0, 0.0),
  float2(1.0, 1.0),
  float2(0.0, 1.0),
};

float median3(float3 value)
{
  return max(min(value.r, value.g), min(max(value.r, value.g), value.b));
}

[shader("vertex")]
VertexOutput vertexMain(uint vertexIndex : SV_VertexID)
{
  float2 quad = kQuad[vertexIndex];
  float2 local = pushData.rect.xy + quad * pushData.rect.zw;
  float2 ndc = float2((local.x / pushData.canvasSize.x) * 2.0 - 1.0, (local.y / pushData.canvasSize.y) * 2.0 - 1.0);

  VertexOutput output;
  output.position = float4(ndc, 0.0, 1.0);
  output.uv = lerp(pushData.uvRect.xy, pushData.uvRect.zw, quad);
  output.color = pushData.color;
  output.pxRange = pushData.pxRange;
  return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target
{
  float3 msdf = msdfAtlas.Sample(input.uv).rgb;
  float signedDistance = median3(msdf) - 0.5;
  uint atlasWidth;
  uint atlasHeight;
  msdfAtlas.GetDimensions(atlasWidth, atlasHeight);
  float2 unitRange = float2(input.pxRange) / float2(atlasWidth, atlasHeight);
  float2 screenTexSize = float2(1.0) / fwidth(input.uv);
  float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
  float opacity = clamp(signedDistance * screenPxRange + 0.5, 0.0, 1.0);
  return float4(input.color.rgb, input.color.a * opacity);
}
