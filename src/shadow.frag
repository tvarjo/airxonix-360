#version 450
layout(location = 0) in vec2 texcoord;
layout(location = 1) in vec4 diffuse;
layout(location = 0) out vec4 color;

void main()
{
    vec2 offset = texcoord * 2.0 - 1.0;
    float falloff = max(0.0, 1.0 - dot(offset, offset));
    color = vec4(diffuse.rgb, diffuse.a * falloff * falloff);
}
