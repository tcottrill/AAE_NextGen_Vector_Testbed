#version 450

layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec3 in_color;

layout(location = 0) out vec3 v_color;

layout(push_constant) uniform Push
{
    mat4 u_proj;
    float u_pointSize;
    float pad0;
    float pad1;
    float pad2;
} pc;

void main()
{
    v_color = in_color;
    gl_Position = pc.u_proj * vec4(in_pos, 0.0, 1.0);
    gl_PointSize = pc.u_pointSize;
}
