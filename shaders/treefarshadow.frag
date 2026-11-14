#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Schatten eines fernen Baums als einfache Form (treefarshadow.vert): der Strahl durch diesen Punkt des Vierecks in
// Sonnenrichtung trifft den Baum oder nicht. Die Formen passen zum Umriss der fernen Bäume (treefar.frag):
// Nadelbaum = Kegel ab 12 % Höhe, Laubbaum = Ellipsoid um 62 % Höhe; dazu der Stamm. Exakt gerechnet statt als
// flaches Bild: so stimmt der Schatten bei jedem Sonnenstand (mittags rund unter dem Baum, abends lang).
// Schreibt nur Tiefe (die des Vierecks in der Mitte des Baums: Laub auf der Sonnenseite bleibt hell).
layout(location = 0) in vec3 vLocal;
layout(location = 1) flat in vec3 vShape;

// Trifft die Gerade o + t·d (beide Richtungen) den Kegel mit Spitze bei y = height und Grundfläche bei y = baseY
// (Radius baseRadius)? Jede Gerade durch den Kegel schneidet seinen Mantel – die Grundfläche muss nicht geprüft werden.
bool hitCone(vec3 o, vec3 d, float height, float baseY, float baseRadius) {
    vec3 v = o - vec3(0.0, height, 0.0); // relativ zur Spitze
    float depth = height - baseY;
    float k = (baseRadius * baseRadius) / (depth * depth); // tan² des halben Öffnungswinkels
    float a = d.x * d.x + d.z * d.z - k * d.y * d.y;
    float b = 2.0 * (v.x * d.x + v.z * d.z - k * v.y * d.y);
    float c = v.x * v.x + v.z * v.z - k * v.y * v.y;
    float disc = b * b - 4.0 * a * c;
    if (disc < 0.0 || abs(a) < 1e-6) return false;
    float root = sqrt(disc);
    // Schnittpunkt nur zwischen Grundfläche und Spitze (sonst der gespiegelte Kegel darüber)
    float y1 = v.y + d.y * (-b - root) / (2.0 * a);
    float y2 = v.y + d.y * (-b + root) / (2.0 * a);
    return (y1 >= -depth && y1 <= 0.0) || (y2 >= -depth && y2 <= 0.0);
}

// Trifft die Gerade das Ellipsoid (Mitte center, Halbachsen radii)?
bool hitEllipsoid(vec3 o, vec3 d, vec3 center, vec3 radii) {
    vec3 q = (o - center) / radii, e = d / radii;
    vec3 closest = q - e * (dot(q, e) / dot(e, e));
    return dot(closest, closest) < 1.0;
}

// Trifft die Gerade den senkrechten Stamm (Radius radius, vom Boden bis top)? Genügend genau: Höhe an der Stelle,
// wo die Gerade der Stammachse am nächsten kommt.
bool hitTrunk(vec3 o, vec3 d, float radius, float top) {
    float flat2 = dot(d.xz, d.xz);
    float t = flat2 > 1e-6 ? -dot(o.xz, d.xz) / flat2 : 0.0;
    vec3 p = o + d * t;
    return dot(p.xz, p.xz) < radius * radius && p.y >= 0.0 && p.y <= top;
}

// Die Formen sind kleiner als der Umriss der Krone: deren Rand ist lückig, dort fällt viel Licht durch (abgeglichen
// mit den Raytracing-Schatten der echten Bäume: gleich viel verschattete Fläche)
const float kConeScale = 0.6;     // Grundradius des Kegels / halbe Breite des Baums
const float kCrownScaleXZ = 0.55; // waagrechter Radius des Ellipsoids / halbe Breite
const float kCrownScaleY = 0.25;  // senkrechter Radius / Höhe

void main() {
    vec3 d = scene.sunDir.xyz;
    float height = vShape.x, halfWidth = vShape.y;
    bool conifer = vShape.z > 1.5;
    float trunkRadius = max(0.07 * halfWidth, 0.2);
    bool hit;
    if (conifer)
        hit = hitCone(vLocal, d, height, 0.12 * height, kConeScale * 0.88 * halfWidth) ||
              hitTrunk(vLocal, d, trunkRadius, 0.15 * height);
    else
        hit = hitEllipsoid(vLocal, d, vec3(0.0, 0.62 * height, 0.0),
                           vec3(kCrownScaleXZ * halfWidth, kCrownScaleY * height, kCrownScaleXZ * halfWidth)) ||
              hitTrunk(vLocal, d, trunkRadius, 0.3 * height);
    if (!hit) discard;
}
