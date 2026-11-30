#version 450

layout(set = 0, binding = 0) uniform sampler2D image;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;

layout(location = 0) out vec4 outColor;

void main()
{
  // Straight-alpha texel multiplied by the tint; white icons take on the tint color.
  outColor = texture(image, inUv) * inColor;
}
