#pragma once
// Roblox instance-tree reader. Every build-specific number comes from offsets.hpp (Offsets::...),
// dumped for version-70bb79661b974de9. Nothing is hardcoded here except the layout
// ASSUMPTIONS listed below, each of which the --probe mode checks on the live process.
//
// ASSUMPTIONS (derived from field names, not stated by the dump):
//  A1. Offsets::FakeDataModel::Pointer is an RVA in RobloxPlayerBeta.exe; the pointer stored there
//      points to a "fake" DataModel, and RealDataModel is the offset to the real one inside it.
//  A2. Instance::ChildrenStart holds a pointer to a container whose first qword is the begin
//      pointer and whose qword at ChildrenEnd is the end pointer. Each element is 16 bytes
//      (object pointer + shared-ownership control pointer), stride 16.
//  A3. Instance::Name is relative to the object at Instance::NameContainer; ClassName is relative to
//      the object at Instance::ClassDescriptor. String storage is auto-detected (see memory.hpp).
//  A4. Humanoid::Health_XML is a float holding current health; MaxHealth is a float.
//  A5. Primitive::Position is three floats (x, y, z); Camera::Position likewise;
//      Camera::Rotation is nine floats (see rbxmath.hpp for the order).
//  A6. Players service members (LocalPlayer) live in the Offsets::Player namespace, because the
//      dump has no separate Players namespace.
//  A7. The dump has no Player::Character. A character is found as the Workspace child whose
//      Name equals the player's Name and which contains a Humanoid.
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

#include "memory.hpp"
#include "offsets.hpp"
#include "rbxmath.hpp"

namespace rbx {

inline constexpr size_t kMaxChildren = 20000;
inline constexpr size_t kChildStride = 16;

struct PlayerEntry {
    std::string name;
    Vec3 pos;
    float health{};
    float maxHealth{};
};

struct Frame {
    Vec3 camPos;
    float camRot[9]{};
    std::string localName;
    std::vector<PlayerEntry> players;  // local player excluded
    uintptr_t localHumanoid = 0;  // 0 if the local character/Humanoid wasn't found this frame
};

enum class Status {
    Ok,
    NoDataModel,
    NoPlayersService,
    NoWorkspace,
    NoLocalPlayer,
    NoCamera,
    BadCamera,
};

inline const char* ToString(Status s) {
    switch (s) {
        case Status::Ok: return "ok";
        case Status::NoDataModel: return "could not resolve DataModel (A1)";
        case Status::NoPlayersService: return "no child with ClassName 'Players' under DataModel (A2/A3)";
        case Status::NoWorkspace: return "no child with ClassName 'Workspace' under DataModel";
        case Status::NoLocalPlayer: return "Players.LocalPlayer unreadable or unnamed (A6)";
        case Status::NoCamera: return "Workspace.CurrentCamera unreadable";
        case Status::BadCamera: return "camera position or rotation not finite/orthonormal (A5)";
    }
    return "?";
}

class Reader {
public:
    Reader(const IMemory& mem, uintptr_t moduleBase, size_t moduleSize)
        : m_(mem), base_(moduleBase), size_(moduleSize) {}

    void ClearCaches() const {
        names_.clear();
        classes_.clear();
    }

    std::optional<uintptr_t> DataModel() const {
        const uint64_t rva = Offsets::FakeDataModel::Pointer;
        if (rva + sizeof(uintptr_t) > size_) return std::nullopt;  // RVA outside the module image
        auto fake = ReadPtr(m_, base_ + rva);
        if (!fake) return std::nullopt;
        return ReadPtr(m_, *fake + Offsets::FakeDataModel::RealDataModel);
    }

    std::vector<uintptr_t> Children(uintptr_t inst) const {
        std::vector<uintptr_t> out;
        auto cont = ReadPtr(m_, inst + Offsets::Instance::ChildrenStart);
        if (!cont) return out;
        auto b = ReadPtr(m_, *cont);
        auto e = ReadPtr(m_, *cont + Offsets::Instance::ChildrenEnd);
        if (!b || !e || *e < *b) return out;
        size_t span = *e - *b;
        if (span % kChildStride != 0 || span / kChildStride > kMaxChildren) return out;
        std::vector<uintptr_t> raw(span / sizeof(uintptr_t));
        if (!raw.empty() && !m_.ReadRaw(*b, raw.data(), span)) return out;
        for (size_t i = 0; i < raw.size(); i += 2)
            if (PlausibleObject(raw[i])) out.push_back(raw[i]);
        return out;
    }

    std::optional<std::string> Name(uintptr_t inst) const {
        if (auto it = names_.find(inst); it != names_.end()) return it->second;
        auto cont = ReadPtr(m_, inst + Offsets::Instance::NameContainer);
        if (!cont) return std::nullopt;
        auto s = ReadStringFlexible(m_, *cont + Offsets::Instance::Name);
        if (s.mode == StringMode::None) return std::nullopt;
        names_[inst] = s.value;
        return s.value;
    }

    std::optional<std::string> ClassName(uintptr_t inst) const {
        if (auto it = classes_.find(inst); it != classes_.end()) return it->second;
        auto desc = ReadPtr(m_, inst + Offsets::Instance::ClassDescriptor);
        if (!desc) return std::nullopt;
        auto s = ReadStringFlexible(m_, *desc + Offsets::Instance::ClassName);
        if (s.mode == StringMode::None) return std::nullopt;
        classes_[inst] = s.value;
        return s.value;
    }

    std::optional<uintptr_t> FindChildByClass(uintptr_t parent, const std::string& cls) const {
        for (uintptr_t c : Children(parent))
            if (auto n = ClassName(c); n && *n == cls) return c;
        return std::nullopt;
    }

    std::optional<uintptr_t> FindChildByName(uintptr_t parent, const std::string& name) const {
        for (uintptr_t c : Children(parent))
            if (auto n = Name(c); n && *n == name) return c;
        return std::nullopt;
    }

    std::optional<Vec3> PartPosition(uintptr_t part) const {
        auto prim = ReadPtr(m_, part + Offsets::BasePart::Primitive);
        if (!prim) return std::nullopt;
        auto p = Read<Vec3>(m_, *prim + Offsets::Primitive::Position);
        if (!p || !SaneWorld(*p)) return std::nullopt;
        return p;
    }

    // Alias: main.cpp calls this name. Same thing as Snapshot(), kept so the portable test
    // (which calls Snapshot directly) and main.cpp's ReadFrame call both work off one implementation.
    Status ReadFrame(Frame& out) const { return Snapshot(out); }

    Status Snapshot(Frame& out) const {
        out = Frame{};
        auto dm = DataModel();
        if (!dm) return Status::NoDataModel;
        auto players = FindChildByClass(*dm, "Players");
        if (!players) return Status::NoPlayersService;
        auto workspace = FindChildByClass(*dm, "Workspace");
        if (!workspace) return Status::NoWorkspace;

        auto local = ReadPtr(m_, *players + Offsets::Player::LocalPlayer);
        if (!local) return Status::NoLocalPlayer;
        auto localName = Name(*local);
        if (!localName) return Status::NoLocalPlayer;
        out.localName = *localName;

        auto cam = ReadPtr(m_, *workspace + Offsets::Workspace::CurrentCamera);
        if (!cam) return Status::NoCamera;
        auto cp = Read<Vec3>(m_, *cam + Offsets::Camera::Position);
        if (!cp || !SaneWorld(*cp) || !m_.ReadRaw(*cam + Offsets::Camera::Rotation, out.camRot, sizeof(out.camRot)))
            return Status::BadCamera;
        out.camPos = *cp;
        for (float f : out.camRot)
            if (!std::isfinite(f)) return Status::BadCamera;
        if (!Orthonormal(BasisFromRotation(out.camRot, true)) && !Orthonormal(BasisFromRotation(out.camRot, false)))
            return Status::BadCamera;

        // One pass over Workspace children, indexed by name; characters are Models named after the player.
        std::unordered_map<std::string, uintptr_t> byName;
        for (uintptr_t c : Children(*workspace))
            if (auto n = Name(c)) byName.emplace(*n, c);

        // Local character/Humanoid, if present this frame (not present before spawn/during respawn).
        // Exposed as a raw address, not a value, since the only reason to resolve it is to let the
        // caller WRITE to it (WalkSpeed/JumpHeight) — Reader itself never writes.
        if (auto it = byName.find(out.localName); it != byName.end())
            if (auto hum = FindChildByClass(it->second, "Humanoid")) out.localHumanoid = *hum;

        for (uintptr_t pl : Children(*players)) {
            if (pl == *local) continue;
            auto pn = Name(pl);
            if (!pn) continue;
            auto it = byName.find(*pn);
            if (it == byName.end()) continue;
            uintptr_t character = it->second;
            auto hrp = FindChildByName(character, "HumanoidRootPart");
            auto hum = FindChildByClass(character, "Humanoid");
            if (!hrp || !hum) continue;
            auto pos = PartPosition(*hrp);
            auto hp = Read<float>(m_, *hum + Offsets::Humanoid::Health_XML);
            auto mhp = Read<float>(m_, *hum + Offsets::Humanoid::MaxHealth);
            if (!pos || !hp || !mhp) continue;
            if (!std::isfinite(*hp) || !std::isfinite(*mhp) || *mhp <= 0 || *mhp > 1.0e6f || *hp < 0 || *hp > 1.0e6f)
                continue;
            out.players.push_back({*pn, *pos, *hp, *mhp});
        }
        return Status::Ok;
    }

private:
    const IMemory& m_;
    uintptr_t base_;
    size_t size_;
    mutable std::unordered_map<uintptr_t, std::string> names_;
    mutable std::unordered_map<uintptr_t, std::string> classes_;
};

}  // namespace rbx
