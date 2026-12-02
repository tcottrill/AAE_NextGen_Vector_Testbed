#version 450

layout(set = 0, binding = 0) uniform sampler2D uTex;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

void main()
{
    float alpha = texture(uTex, vUV).r;
    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}
