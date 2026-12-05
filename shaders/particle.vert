#version 450

// Set 0 is the engine's camera UBO; set 1 is the current particle-state SSBO.
layout(binding = 0) uniform UniformBufferObject { mat4 model; mat4 view; mat4 proj; } ubo;
struct Particle { vec4 pos; vec4 vel; };
layout(std430, set = 1, binding = 0) readonly buffer Particles { Particle p[]; };
layout(push_constant) uniform PC { float radius; } pc;
layout(location = 0) out vec2 uv;
layout(location = 1) out float speed;
void main() {
    // Six generated vertices form two triangles, avoiding a separate quad
    // vertex buffer and allowing one instance to represent one particle.
    const vec2 quad[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(1,1), vec2(-1,-1), vec2(1,1), vec2(-1,1));
    Particle pt = p[gl_InstanceIndex];                 // read straight from the SSBO, no CPU copy
    vec2 c = quad[gl_VertexIndex];
    // Camera basis vectors orient each quad toward the viewer (billboarding).
    vec3 right = vec3(ubo.view[0][0], ubo.view[1][0], ubo.view[2][0]);
    vec3 up    = vec3(ubo.view[0][1], ubo.view[1][1], ubo.view[2][1]);
    vec3 world = pt.pos.xyz + (right * c.x + up * c.y) * pc.radius;
    gl_Position = ubo.proj * ubo.view * vec4(world, 1.0);
    // The fragment shader uses the quad coordinate for its circular mask and
    // particle velocity magnitude for its speed-dependent color.
    uv = c;
    speed = length(pt.vel.xyz);
}
