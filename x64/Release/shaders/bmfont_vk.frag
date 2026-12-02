#version 450

layout(set = 0, binding = 1) uniform sampler2D uTex;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main()
{
    // Convert legacy bottom-left UVs to Vulkan sampling orientation.
    vec2 uv = vec2(vUV.x, 1.0 - vUV.y);

    vec4 texel = texture(uTex, uv);
    outColor = texel * vColor;
}
