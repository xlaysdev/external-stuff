// Portable test of the core against a synthetic process image. It proves the code follows the
// ASSUMED layouts in rbx.hpp; it does NOT prove those layouts match the real game. Use --probe for that.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <unordered_map>

#include "rbx.hpp"

struct FakeMem : IMemory {
    mutable std::unordered_map<uintptr_t, uint8_t> b;
    bool ReadRaw(uintptr_t a, void* o, size_t n) const override {
        for (size_t i = 0; i < n; ++i) {
            auto it = b.find(a + i);
            if (it == b.end()) return false;
            static_cast<uint8_t*>(o)[i] = it->second;
        }
        return true;
    }
    bool Alive() const override { return true; }
    template <class T> void W(uintptr_t a, T v) { std::memcpy(tmp(a, sizeof(T)), &v, sizeof(T)); }
    uint8_t* tmp(uintptr_t a, size_t n) {
        buf.assign(n, 0);
        pend = a; pn = n;
        return buf.data();
    }
    void Flush() { for (size_t i = 0; i < pn; ++i) b[pend + i] = buf[i]; }
    template <class T> void Put(uintptr_t a, T v) { W(a, v); Flush(); }
    void Str(uintptr_t obj, const std::string& s, uintptr_t heap) {  // MSVC layout, heap form
        Put<uint64_t>(obj, heap);
        Put<uint64_t>(obj + 0x10, s.size());
        Put<uint64_t>(obj + 0x18, 31);
        for (size_t i = 0; i < s.size(); ++i) b[heap + i] = static_cast<uint8_t>(s[i]);
    }
    std::vector<uint8_t> buf; uintptr_t pend{}; size_t pn{};
};

static uintptr_t next = 0x200000;
static uintptr_t Alloc(size_t n) { uintptr_t r = next; next += (n + 0x1ff) & ~0x1ffull; return r; }

static uintptr_t MakeInst(FakeMem& m, const std::string& name, const std::string& cls, std::vector<uintptr_t> kids) {
    uintptr_t inst = Alloc(0x400), nc = Alloc(0x40), cd = Alloc(0x40), cont = Alloc(16 * (kids.size() + 1));
    m.Str(nc + Offsets::Instance::Name, name, Alloc(64));
    m.Put<uint64_t>(inst + Offsets::Instance::NameContainer, nc);
    m.Str(cd + Offsets::Instance::ClassName, cls, Alloc(64));
    m.Put<uint64_t>(inst + Offsets::Instance::ClassDescriptor, cd);
    m.Put<uint64_t>(inst + Offsets::Instance::ChildrenStart, cont);
    uintptr_t arr = Alloc(16 * kids.size() + 16);
    m.Put<uint64_t>(cont, arr);
    m.Put<uint64_t>(cont + Offsets::Instance::ChildrenEnd, arr + 16 * kids.size());
    for (size_t i = 0; i < kids.size(); ++i) { m.Put<uint64_t>(arr + 16 * i, kids[i]); m.Put<uint64_t>(arr + 16 * i + 8, 0x10000); }
    return inst;
}

static uintptr_t MakePart(FakeMem& m, const std::string& n, Vec3 p) {
    uintptr_t part = MakeInst(m, n, "Part", {}), prim = Alloc(0x400);
    m.Put<uint64_t>(part + Offsets::BasePart::Primitive, prim);
    m.Put<Vec3>(prim + Offsets::Primitive::Position, p);
    return part;
}

int main() {
    FakeMem m;
    const uintptr_t base = 0x140000000ull;
    const size_t size = 0x10000000;
    // Character "Bob" with Humanoid 80/100 at (10, 5, -20).
    uintptr_t hrp = MakePart(m, "HumanoidRootPart", {10, 5, -20});
    uintptr_t hum = MakeInst(m, "Humanoid", "Humanoid", {});
    m.Put<float>(hum + Offsets::Humanoid::Health_XML, 80.f);
    m.Put<float>(hum + Offsets::Humanoid::MaxHealth, 100.f);
    uintptr_t bob = MakeInst(m, "Bob", "Model", {hrp, hum});
    uintptr_t me = MakeInst(m, "Me", "Model", {});
    uintptr_t plBob = MakeInst(m, "Bob", "Player", {}), plMe = MakeInst(m, "Me", "Player", {});
    uintptr_t players = MakeInst(m, "Players", "Players", {plMe, plBob});
    m.Put<uint64_t>(players + Offsets::Player::LocalPlayer, plMe);
    uintptr_t cam = MakeInst(m, "Camera", "Camera", {});
    m.Put<Vec3>(cam + Offsets::Camera::Position, {0, 5, 0});
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // identity: looks down -Z
    for (int i = 0; i < 9; ++i) m.Put<float>(cam + Offsets::Camera::Rotation + 4 * i, rot[i]);
    uintptr_t ws = MakeInst(m, "Workspace", "Workspace", {me, bob, cam});
    m.Put<uint64_t>(ws + Offsets::Workspace::CurrentCamera, cam);
    uintptr_t dm = MakeInst(m, "Game", "DataModel", {players, ws});
    uintptr_t fake = Alloc(0x400);
    m.Put<uint64_t>(fake + Offsets::FakeDataModel::RealDataModel, dm);
    m.Put<uint64_t>(base + Offsets::FakeDataModel::Pointer, fake);

    rbx::Reader r(m, base, size);
    rbx::Frame f;
    auto st = r.Snapshot(f);
    std::printf("status: %s\n", rbx::ToString(st));
    assert(st == rbx::Status::Ok);
    assert(f.localName == "Me");
    assert(f.players.size() == 1 && f.players[0].name == "Bob");
    assert(f.players[0].health == 80.f && f.players[0].maxHealth == 100.f);
    assert(f.players[0].pos.x == 10 && f.players[0].pos.z == -20);

    auto b = BasisFromRotation(f.camRot, true);
    auto s = WorldToScreen(f.camPos, b, 70.f, 1920, 1080, {0, 5, -10});
    assert(s && std::fabs(s->x - 960) < 0.01f && std::fabs(s->y - 540) < 0.01f);  // straight ahead = center
    assert(!WorldToScreen(f.camPos, b, 70.f, 1920, 1080, {0, 5, 10}));          // behind camera rejected
    auto right = WorldToScreen(f.camPos, b, 70.f, 1920, 1080, {5, 5, -10});
    assert(right && right->x > 960);                                              // +X is screen right
    auto up = WorldToScreen(f.camPos, b, 70.f, 1920, 1080, {0, 10, -10});
    assert(up && up->y < 540);                                                    // +Y is screen up
    assert(!WorldToScreen(f.camPos, b, 70.f, 1920, 1080, {NAN, 0, 0}));

    // Stale/garbage handling: a module-size smaller than the RVA must fail cleanly.
    rbx::Reader small(m, base, 0x1000);
    assert(!small.DataModel());
    // Wrong pointer at FakeDataModel -> clean failure, no crash.
    m.Put<uint64_t>(base + Offsets::FakeDataModel::Pointer, 0xdeadbeef);
    r.ClearCaches();
    assert(r.Snapshot(f) == rbx::Status::NoDataModel);
    std::puts("all core tests passed");
}
