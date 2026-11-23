// Planar water reflection (src/renderer/lighting/PlanarReflection.h): the camera stands mirrored below the water
// surface there. Everything below the surface (pond bottom, shore under water) would lie in front of the trees in the
// mirror image and must go – the clip distance does that: negative = clipped. Only in vertex shaders, include after
// common.glsl.
// scene.sunDir.w = -2 marks the mirror pass, light.mirror.x is the height of the water surface (m).
void mirrorClip(vec3 world) {
#ifdef SHADOW_CASTER
    gl_ClipDistance[0] = 1.0; // depth image of the sun: FrameLight is not bound there
#else
    gl_ClipDistance[0] = scene.sunDir.w < -1.5 ? world.y - light.mirror.x : 1.0;
#endif
}
