#version 450
layout(location = 0) in vec2 texCoord;
layout(location = 1) in vec4 color;
layout(set = 0, binding = 0) uniform sampler2D diffuse;
layout(location = 0) out vec4 target;
void main() {
    vec4 sampleColor = texture(diffuse, texCoord) * color;
    if (sampleColor.a < 0.40)
        discard;
    target = vec4(sampleColor.rgb, 1.0);
}
