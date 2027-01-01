// Push constants of the motion vectors (src/renderer/passes/MotionVectors.cpp: Whole, Object)
#ifdef MOTION_OBJECT
layout(push_constant) uniform Motion {
    mat4 now;    // model -> clip space of this picture, moved by the offset of an upscaler
    mat4 before; // ... of the picture before, moved by the same offset: the difference is without it
} motion;
#else
layout(push_constant) uniform Motion {
    mat4 back;  // clip space of this picture, as it was drawn -> clip space of the one before
    vec4 look;  // offset of this picture (clip space); 1: where nothing was drawn nothing moves
    vec4 size;  // of the picture in pixels (motionshow.frag)
} motion;
#endif
