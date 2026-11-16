#pragma once

// Konventionen: rechtshändig, Y oben, Matrizen spaltenweise wie in GLSL.

#include <algorithm>
#include <cmath>
#include <numbers>

constexpr float kPi = std::numbers::pi_v<float>;

inline float radians(float degrees) { return degrees * kPi / 180.0f; }

// Wie GLSL smoothstep; e0 > e1 ergibt eine fallende Kurve
inline float smoothstep(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, const Vec3& a) { return a * s; }
inline Vec3 operator*(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; } // komponentenweise

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3  cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3  normalize(const Vec3& a) {
    float len = length(a);
    return len > 0 ? a * (1.0f / len) : a;
}

// Drehung als Einheits-Quaternion (x, y, z = Achse * sin(Winkel/2), w = cos(Winkel/2)); Identität = (0, 0, 0, 1)
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
// Drehung um die (normierte) Achse um angle (Bogenmaß, rechte Hand)
inline Quat quatFromAxisAngle(const Vec3& axis, float angle) {
    const float s = std::sin(angle * 0.5f);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(angle * 0.5f)};
}
inline Quat operator*(const Quat& a, const Quat& b) { // erst b, dann a
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat normalize(const Quat& q) {
    const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return len > 0 ? Quat{q.x / len, q.y / len, q.z / len, q.w / len} : Quat{};
}
inline Vec3 rotate(const Quat& q, const Vec3& v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
// Auf dem kürzeren Weg von a nach b, t = 0..1 (normiertes lineares Mischen: für kleine Schritte genau genug)
inline Quat nlerp(const Quat& a, const Quat& b, float t) {
    const float sign = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -1.0f : 1.0f;
    return normalize(Quat{a.x + (b.x * sign - a.x) * t, a.y + (b.y * sign - a.y) * t, a.z + (b.z * sign - a.z) * t,
                          a.w + (b.w * sign - a.w) * t});
}

struct Mat4 {
    float m[16]{}; // m[spalte * 4 + zeile]
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 c;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[col * 4 + k];
            c.m[col * 4 + row] = s;
        }
    return c;
}

// Punkt mit einer affinen Matrix abbilden (Verschiebung zählt mit, keine Perspektive)
inline Vec3 transformPoint(const Mat4& a, const Vec3& p) {
    return {a.m[0] * p.x + a.m[4] * p.y + a.m[8] * p.z + a.m[12], a.m[1] * p.x + a.m[5] * p.y + a.m[9] * p.z + a.m[13],
            a.m[2] * p.x + a.m[6] * p.y + a.m[10] * p.z + a.m[14]};
}

// Perspektive für den Vulkan-Clipspace (Y nach unten) mit umgekehrter Tiefe ("Reversed-Z"): 1 = Nahebene,
// 0 = Fernebene. Mit Gleitkomma-Tiefenpuffer bleibt die Genauigkeit so bis in viele km gleichmäßig gut (bei 0..1 lägen
// fast alle Werte dicht bei 1, ferne Berge würden flimmern). Tiefentest daher "größer gewinnt" (Pipeline.cpp),
// Tiefenpuffer werden mit 0 gelöscht. Zurück in Meter: viewDepth() in den Shadern.
inline Mat4 perspectiveVk(float fovYRad, float aspect, float zNear, float zFar) {
    float f = 1.0f / std::tan(fovYRad * 0.5f);
    Mat4 p;
    p.m[0]  = f / aspect;
    p.m[5]  = -f;
    p.m[10] = zNear / (zFar - zNear);
    p.m[11] = -1.0f;
    p.m[14] = zNear * zFar / (zFar - zNear);
    return p;
}

// Blickrichtung aus Gier/Nick-Winkel: yaw = 0 schaut nach -Z, positiver yaw dreht nach rechts,
// pitch > 0 schaut nach oben.
inline Vec3 forwardFromYawPitch(float yaw, float pitch) {
    return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}

inline Mat4 fpsView(const Vec3& eye, float yaw, float pitch) {
    Vec3 f = forwardFromYawPitch(yaw, pitch);
    Vec3 r{std::cos(yaw), 0.0f, std::sin(yaw)};
    Vec3 u{r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x}; // rechts x vorwärts
    Mat4 v;
    v.m[0] = r.x;  v.m[4] = r.y;  v.m[8]  = r.z;  v.m[12] = -(r.x * eye.x + r.y * eye.y + r.z * eye.z);
    v.m[1] = u.x;  v.m[5] = u.y;  v.m[9]  = u.z;  v.m[13] = -(u.x * eye.x + u.y * eye.y + u.z * eye.z);
    v.m[2] = -f.x; v.m[6] = -f.y; v.m[10] = -f.z; v.m[14] = f.x * eye.x + f.y * eye.y + f.z * eye.z;
    v.m[15] = 1.0f;
    return v;
}

inline float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline Vec3 srgbToLinear(const Vec3& c) { return {srgbToLinear(c.x), srgbToLinear(c.y), srgbToLinear(c.z)}; }

// Farbe aus 0xRRGGBB (sRGB) -> linear
inline Vec3 linearColorFromHex(unsigned rgb) {
    return srgbToLinear(Vec3{((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f});
}
