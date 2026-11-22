#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#define VERTEX_STAGE // keine Fragment-Funktionen aus tree.glsl
#include "common.glsl"
#include "shadow.glsl"
#include "mirrorclip.glsl"

// Baummodelle (Vertex aus src/renderer/MeshData.h), je Baum eine Instanz (TreeInstance in src/renderer/TreeData.h)
layout(location = 0) in vec3 inPosition; // im Modell, Fuß im Ursprung
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;    // Bedeutung siehe TreeData.h
layout(location = 3) in vec4 inPlacement; // xyz = Fußpunkt, w = Drehung
layout(location = 4) in vec4 inParams;    // Größe, Farbvariation, gezeichneter Pixelanteil von..bis
layout(location = 5) in vec4 inTurn;      // gefällt: Drehung um die Mitte der Schnittfläche (Quaternion), sonst (0,0,0,1)
layout(location = 6) in vec4 inShift;     // xyz = Versatz dieser Mitte (m), w = Höhe der Schnittfläche (m bei Größe 1)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;
layout(location = 3) flat out vec3 vInstance; // Farbvariation, gezeichneter Pixelanteil von..bis
// Nur Laub, mit Raytracing: Sonne an dieser Ecke (1 = frei). Je Ecke statt je Pixel, weil sich die Laubkarten
// vielfach überdecken und jeder Strahl durch die Krone muss – pro Pixel wäre das viel zu teuer.
layout(location = 4) out float vSun;

// Tiefen-Vorabdurchgang und Farbdurchgang (TreeRenderer) müssen dieselbe Tiefe liefern
invariant gl_Position;

const float kLeafCode = 16.0; // 2 * kLeafKindBase

// Drehung mit dem Einheits-Quaternion q (wie rotate in src/math/Math.h)
vec3 rotateBy(vec4 q, vec3 v) {
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

void main() {
    float c = cos(inPlacement.w), s = sin(inPlacement.w);
    vec3 p = inPosition * inParams.x;
    p = vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z);
    vec3 n = vec3(c * inNormal.x - s * inNormal.z, inNormal.y, s * inNormal.x + c * inNormal.z);
    vec3 rest = p; // ohne Wind: dort fragt das Laub nach Schatten (sonst flackert er mit jeder Bewegung)
    bool leaf = inColor.b >= kLeafCode;

#ifndef SHADOW_CASTER
    // Wind (common.glsl): der ganze Baum neigt sich in Windrichtung und schwankt, oben stärker; Laub flattert
    // zusätzlich. Stärke vor Ort samt Böe am Stamm – zieht eine Böe durch den Wald, beugen sich die Bäume nacheinander.
    // Frequenzen fest, nur die Ausschläge wachsen mit dem Wind (sonst sprängen die Phasen). Ein fallender Baum
    // schwankt nicht.
    float t = scene.cameraPosTime.w;
    float phase = dot(inPlacement.xz, vec2(0.13, 0.17));
    vec2 dir = windDir(inPlacement.xz);
    float local = windLocal(inPlacement.xz);
    float h = max(p.y, 0.0) * 0.1;
    float sway = sin(t * 0.8 + phase) * 0.7 + sin(t * 1.9 + phase * 1.7) * 0.3;
    // Bei Stärke 0,3 (Brise) etwa wie früher. Im Sturm (Stärke 1) biegt sich ein 20-m-Baum an der Spitze um ~2 m,
    // in einer Böe um 4-5 m (gut 10°) und schwankt dazu weit; die Neigung wächst mit der dritten Potenz, damit eine
    // Brise ruhig bleibt
    float bendAmount = local * local * (0.1 + 0.3 * local) + sway * (0.04 + 0.25 * local);
    // (gefällt: kein Wind – length(inTurn.xyz) = sin(halbe Neigung))
    p.xz += dir * (bendAmount * h * h * (1.0 - smoothstep(0.0, 0.12, length(inTurn.xyz))) * windActive());
    if (leaf) {
        float flutter = sin(t * 4.5 + dot(p, vec3(1.7, 2.3, 1.3)) + phase) + 0.5 * sin(t * 7.3 + dot(p, vec3(-2.9, 1.1, 3.7)));
        p += n * flutter * (0.01 + 0.07 * local) * min(h * 3.0, 1.0) * windActive();
    }
#endif
    // (Ins Tiefenbild der Sonne – -DSHADOW_CASTER – ohne Wind: wie die Raytracing-Szene bleibt der Schattenwerfer
    // still. Bewegte er sich, wanderten die Schattenkanten ständig um einzelne Pixel und flimmerten.)

    // Gefällt: um die Mitte der Schnittfläche drehen und verschieben (fallend gekippt, liegend wie die Physik ihn hat)
    if (inTurn.w < 1.0 || any(notEqual(inShift.xyz, vec3(0.0)))) {
        vec3 pivot = vec3(0.0, inShift.w * inParams.x, 0.0);
        p = pivot + inShift.xyz + rotateBy(inTurn, p - pivot);
        rest = pivot + inShift.xyz + rotateBy(inTurn, rest - pivot);
        n = rotateBy(inTurn, n);
    }

    vWorld = inPlacement.xyz + p;
    vNormal = n;
    vColor = inColor;
    vInstance = inParams.yzw;
    // Mindestabstand 0,5 m: die Nachbarkarten desselben Büschels sollen das Blatt nicht verschatten.
    // Weich gemittelt, sonst flackert das Laub, wenn die Sonne wandert (shadow.glsl)
    vSun = leaf && kSunShadows ? sunVisibilitySoft(inPlacement.xyz + rest, n, 0.5) : 1.0;
    mirrorClip(vWorld);
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
