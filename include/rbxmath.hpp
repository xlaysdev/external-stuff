#pragma once
// Pure math, checkable without the game.
// Coordinate system: Roblox world space is right-handed, Y up, studs.
// A camera CFrame looks down its local -Z axis. Its rotation is 9 floats; with
// rowMajor == true the memory order is R00 R01 R02 R10 R11 R12 R20 R21 R22
// (ASSUMPTION, confirm with --probe: the matrix must come out orthonormal either way,
// so the probe also reports whether the look vector is plausible).
#include <cmath>
#include <optional>

struct Vec3 {
    float x{}, y{}, z{};
};
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
inline bool FiniteVec(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline bool SaneWorld(Vec3 v) {
    return FiniteVec(v) && std::fabs(v.x) < 1.0e6f && std::fabs(v.y) < 1.0e6f && std::fabs(v.z) < 1.0e6f;
}

struct CameraBasis {
    Vec3 right, up, back;
};

inline CameraBasis BasisFromRotation(const float r[9], bool rowMajor) {
    if (rowMajor)
        return {{r[0], r[3], r[6]}, {r[1], r[4], r[7]}, {r[2], r[5], r[8]}};
    return {{r[0], r[1], r[2]}, {r[3], r[4], r[5]}, {r[6], r[7], r[8]}};
}

inline bool Orthonormal(const CameraBasis& b, float eps = 0.02f) {
    return std::fabs(Length(b.right) - 1) < eps && std::fabs(Length(b.up) - 1) < eps &&
           std::fabs(Length(b.back) - 1) < eps && std::fabs(Dot(b.right, b.up)) < eps &&
           std::fabs(Dot(b.right, b.back)) < eps && std::fabs(Dot(b.up, b.back)) < eps;
}

struct Screen {
    float x, y;
    float depth;
};

// fovYDegrees is the VERTICAL field of view in degrees. Returns nullopt for points
// behind the near plane or non-finite input.
inline std::optional<Screen> WorldToScreen(Vec3 camPos, const CameraBasis& b, float fovYDegrees, float width,
                                           float height, Vec3 world, float nearPlane = 0.1f) {
    if (!(width > 1 && height > 1) || !FiniteVec(world) || !FiniteVec(camPos)) return std::nullopt;
    Vec3 d = world - camPos;
    float depth = -Dot(d, b.back);
    if (!(depth > nearPlane)) return std::nullopt;
    float tanHalf = std::tan(fovYDegrees * 3.14159265358979f / 360.0f);
    if (!(tanHalf > 0)) return std::nullopt;
    float aspect = width / height;
    float ndcX = Dot(d, b.right) / (depth * tanHalf * aspect);
    float ndcY = Dot(d, b.up) / (depth * tanHalf);
    Screen s{(ndcX + 1.0f) * 0.5f * width, (1.0f - ndcY) * 0.5f * height, depth};
    if (!std::isfinite(s.x) || !std::isfinite(s.y)) return std::nullopt;
    return s;
}
