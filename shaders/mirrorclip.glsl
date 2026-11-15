// Planare Wasserspiegelung (src/renderer/lighting/PlanarReflection.h): die Kamera steht dort gespiegelt unter der
// Wasserfläche. Alles unter der Fläche (Teichgrund, Ufer unter Wasser) läge im Spiegelbild vor den Bäumen und muss
// weg – das macht die Clip Distance: negativ = abgeschnitten. Nur in Vertex-Shadern, nach common.glsl einbinden.
// scene.sunDir.w = -2 kennzeichnet den Spiegel-Durchgang, light.mirror.x ist die Höhe der Wasserfläche (m).
void mirrorClip(vec3 world) {
#ifdef SHADOW_CASTER
    gl_ClipDistance[0] = 1.0; // Tiefenbild der Sonne: FrameLight ist dort nicht gebunden
#else
    gl_ClipDistance[0] = scene.sunDir.w < -1.5 ? world.y - light.mirror.x : 1.0;
#endif
}
