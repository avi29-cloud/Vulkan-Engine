#version 450

// The vertex shader passes normalized quad coordinates and particle speed.
layout(location = 0) in vec2 uv;
layout(location = 1) in float speed;
layout(location = 0) out vec4 outColor;
void main() {
    // Discard the square's corners and reconstruct a sphere-like normal from
    // the unit-circle coordinates for inexpensive lighting.
    float r2 = dot(uv, uv);
    if (r2 > 1.0) discard;                             // round sprite
    vec3 n = vec3(uv, sqrt(1.0 - r2));
    float diff = max(dot(n, normalize(vec3(0.4, 0.6, 0.7))), 0.0) * 0.8 + 0.2;
    // Fast particles shift from blue to gold; clamp keeps the color range
    // stable when speed exceeds the chosen visualization scale.
    vec3 base = mix(vec3(0.15, 0.45, 0.95), vec3(1.0, 0.85, 0.4), clamp(speed / 6.0, 0.0, 1.0));
    outColor = vec4(base * diff, 1.0);
}
