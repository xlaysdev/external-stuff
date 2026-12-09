// Portable test of aim.hpp's pure selection/smoothing math — no Windows, no game.
#include <cassert>
#include <cmath>
#include <cstdio>

#include "aim.hpp"

int main() {
    // SelectTarget: nearest-to-center wins, out-of-radius candidates excluded.
    std::vector<AimCandidate> cands = {
        {"far", 900, 500, 10},    // ~340px from a 960x540-style center: should lose to radius
        {"near", 970, 545, 10},   // close, should win
        {"mid", 1000, 560, 10},   // farther than "near" but still in radius
    };
    auto t = SelectTarget(cands, 960.f, 540.f, 120.f);
    assert(t && t->name == "near");

    // Nothing within radius -> nullopt.
    std::vector<AimCandidate> farOnly = {{"far", 0, 0, 10}};
    assert(!SelectTarget(farOnly, 960.f, 540.f, 50.f));

    // Empty input -> nullopt, no crash.
    assert(!SelectTarget({}, 960.f, 540.f, 120.f));

    // SmoothedDelta: smoothing=1 snaps exactly to the full delta.
    float dx, dy;
    SmoothedDelta(100.f, 100.f, 150.f, 80.f, 1.0f, dx, dy);
    assert(std::fabs(dx - 50.f) < 0.001f && std::fabs(dy - (-20.f)) < 0.001f);

    // smoothing=0.5 halves it.
    SmoothedDelta(100.f, 100.f, 150.f, 80.f, 0.5f, dx, dy);
    assert(std::fabs(dx - 25.f) < 0.001f && std::fabs(dy - (-10.f)) < 0.001f);

    // smoothing is clamped into (0, 1], never amplifies or inverts.
    SmoothedDelta(0.f, 0.f, 10.f, 0.f, 5.0f, dx, dy);
    assert(std::fabs(dx - 10.f) < 0.001f);
    SmoothedDelta(0.f, 0.f, 10.f, 0.f, -1.0f, dx, dy);
    assert(dx > 0.f);  // clamped to the 0.01 floor, still moves toward target, never away

    // OnTarget: inside tolerance true, outside false, boundary exact.
    assert(OnTarget(100.f, 100.f, 102.f, 101.f, 6.f));
    assert(!OnTarget(100.f, 100.f, 200.f, 100.f, 6.f));
    assert(OnTarget(0.f, 0.f, 6.f, 0.f, 6.f));  // == tolerance counts as on-target

    std::puts("all aim tests passed");
}
