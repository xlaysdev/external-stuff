#pragma once
// Pure aim-assist/triggerbot logic — target selection and mouse-delta math, no Windows calls,
// so it's checkable without the game. Screen Y increases downward (matches rbxmath.hpp's WorldToScreen).
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

struct AimCandidate {
    std::string name;
    float screenX{}, screenY{};        // aim point in screen pixels (e.g. chest height)
    float depth{};                     // camera-space depth in studs, used for the max-distance filter
    float health{}, maxHealth{};       // carried through from the snapshot; not used by selection itself,
                                        // available to a caller that wants to prefer/exclude by health
};

struct AimTarget {
    std::string name;
    float screenX{}, screenY{};
};

// fovRadiusPx is the circle around screen center that counts as "in FOV" for selection — units:
// pixels, not degrees, since it's compared directly against screen-space candidates. maxDepth
// excludes anything farther than that many studs (default effectively unlimited).
//
// stickyName, when non-empty: if a candidate with that exact name is present and within maxDepth,
// it's returned regardless of its screen position — this is what keeps aim assist tracking a
// target that has drifted outside the normal acquisition circle, until they die or go out of
// range/visibility (at which point the caller's candidate list no longer contains them and this
// falls through to ordinary nearest-to-center selection). It is the caller's job to clear its own
// sticky-name state when this returns nullopt or a different name — this function only selects.
inline std::optional<AimTarget> SelectTarget(const std::vector<AimCandidate>& cands, float centerX, float centerY,
                                             float fovRadiusPx, const std::string& stickyName = {},
                                             float maxDepth = std::numeric_limits<float>::max()) {
    if (!stickyName.empty())
        for (const auto& c : cands)
            if (c.name == stickyName && c.depth <= maxDepth) return AimTarget{c.name, c.screenX, c.screenY};

    std::optional<AimTarget> best;
    float bestDist = fovRadiusPx;  // strictly within radius; equal-or-outside is excluded
    for (const auto& c : cands) {
        if (c.depth > maxDepth) continue;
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
