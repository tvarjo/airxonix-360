#version 450
layout(location = 0) in vec2 texcoord;
layout(location = 1) in vec4 diffuse;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D image;

void main()
{
    color = texture(image, texcoord) * diffuse;
}
