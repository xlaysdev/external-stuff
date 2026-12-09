#pragma once
// Pure aim-assist/triggerbot logic — target selection and mouse-delta math, no Windows calls,
// so it's checkable without the game. Screen Y increases downward (matches rbxmath.hpp's WorldToScreen).
#include <optional>
#include <string>
#include <vector>

struct AimCandidate {
    std::string name;
    float screenX{}, screenY{};  // aim point in screen pixels (e.g. chest height)
    float depth{};               // camera-space depth, for tie-breaking only
};

struct AimTarget {
    std::string name;
    float screenX{}, screenY{};
};

// fovRadiusPx is the circle around screen center that counts as "in FOV" for selection —
// units: pixels, not degrees, since it's compared directly against screen-space candidates.
// Picks the candidate closest to screen center within that radius; nullopt if none qualify.
inline std::optional<AimTarget> SelectTarget(const std::vector<AimCandidate>& cands, float centerX, float centerY,
                                             float fovRadiusPx) {
    std::optional<AimTarget> best;
    float bestDist = fovRadiusPx;  // strictly within radius; equal-or-outside is excluded
    for (const auto& c : cands) {
        float dx = c.screenX - centerX, dy = c.screenY - centerY;
        float d = std::sqrt(dx * dx + dy * dy);
        if (d < bestDist) { bestDist = d; best = AimTarget{c.name, c.screenX, c.screenY}; }
    }
    return best;
}

// Returns the mouse delta (device units, pre-sensitivity-scaled by the caller) to move from the
// current aim point toward the target this frame. smoothing in (0, 1]: 1 = snap instantly,
// smaller = slower; UNCALIBRATED — depends on the caller's mouse sensitivity and polling rate.
inline void SmoothedDelta(float curX, float curY, float targetX, float targetY, float smoothing, float& outDx,
                          float& outDy) {
    smoothing = smoothing < 0.01f ? 0.01f : (smoothing > 1.0f ? 1.0f : smoothing);
    outDx = (targetX - curX) * smoothing;
    outDy = (targetY - curY) * smoothing;
}

// Triggerbot: true when the aim point is already within a small pixel tolerance of the target,
// i.e. the crosshair is effectively on them and a click should fire.
inline bool OnTarget(float curX, float curY, float targetX, float targetY, float tolerancePx) {
    float dx = curX - targetX, dy = curY - targetY;
    return (dx * dx + dy * dy) <= tolerancePx * tolerancePx;
}
