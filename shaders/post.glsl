// Gemeinsames der Nachbearbeitung (post.vert-Shader): Push-Constants = PostConstants in src/renderer/passes/PostShared.h
// (vier vec4, Bedeutung je Shader dort beschrieben)
layout(push_constant) uniform PostConstants {
    vec4 a;
    vec4 b;
    vec4 c;
    vec4 d;
} post;

float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
