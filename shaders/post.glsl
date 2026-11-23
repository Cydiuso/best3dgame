// Shared parts of the post-processing (post.vert shaders): push constants = PostConstants in
// src/renderer/passes/PostShared.h (four vec4, meaning per shader described there)
layout(push_constant) uniform PostConstants {
    vec4 a;
    vec4 b;
    vec4 c;
    vec4 d;
} post;

float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
