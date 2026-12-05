#version 450

// Interpolated vertex outputs become per-fragment inputs. The sampled texture
// is bound at descriptor set 0, binding 1 by the application.
layout(location =0) in vec3 fragColor;
layout (location = 1) in vec2 fragTexCoord; //recieving UVs from vertex shader

// new texture sampling (binding is at 1)
layout (binding =1 ) uniform sampler2D texSampler;
layout(location =0) out vec4 outColor;// final color that gets pushed to the screen

void main(){
     // UV coordinates select the texel used as this fragment's final color.
     outColor = texture(texSampler, fragTexCoord);

}