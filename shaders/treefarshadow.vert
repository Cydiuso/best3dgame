#version 450
#extension GL_GOOGLE_include_directive : require
#define VERTEX_STAGE
#include "common.glsl"

// Bäume als einfache Formen ins Tiefenbild der Weitsicht-Kaskade (src/renderer/lighting/ShadowMaps.h): je Baum ein
// Viereck quer zur Sonne durch die Mitte des Baums, so groß wie dessen Umriss aus Sicht der Sonne. Ob ein Punkt
// darauf wirklich Schatten wirft, entscheidet treefarshadow.frag mit der Form des Baums (Kegel bzw. Ellipsoid).
// Eingänge wie treefar.vert (dieselben Daten, TreeRenderer::FarTree).
layout(location = 0) in vec4 inPosHeight; // xyz = Fußpunkt (m), w = Höhe (m)
layout(location = 1) in vec4 inParams;    // x = halbe Breite (m), y = Art (0 Eiche, 1 Birke, 2 Fichte, 3 Kiefer)
layout(location = 2) in uint inHidden;    // 1 = gerade nicht zeichnen (gefällt, fällt, wächst nach)

layout(location = 0) out vec3 vLocal;      // Punkt auf dem Viereck relativ zum Fußpunkt (m)
layout(location = 1) flat out vec3 vShape; // x = Höhe (m), y = halbe Breite (m), z = Art

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void main() {
    if (inHidden != 0u) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // außerhalb: wird verworfen
        return;
    }
    float height = inPosHeight.w, halfWidth = inParams.x;
    vec3 l = scene.sunDir.xyz;
    // Achsen des Vierecks quer zur Sonne (steht sie fast im Zenit, eine andere Hilfsachse)
    vec3 helper = abs(l.y) > 0.99 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    vec3 right = normalize(cross(helper, l));
    vec3 up = cross(l, right);
    // Umriss des Baums (Zylinder: Höhe x Breite) aus Sicht der Sonne, etwas Rand
    float extentRight = halfWidth * 1.05;
    float extentUp = (0.5 * height * abs(up.y) + halfWidth * sqrt(max(1.0 - up.y * up.y, 0.0))) * 1.05;

    vec2 c = kCorners[gl_VertexIndex];
    vec3 local = vec3(0.0, 0.5 * height, 0.0) + right * (c.x * extentRight) + up * (c.y * extentUp);
    vLocal = local;
    vShape = vec3(height, halfWidth, inParams.y);
    gl_Position = scene.viewProj * vec4(inPosHeight.xyz + local, 1.0);
}
