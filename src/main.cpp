// Roblox external ESP + aim assist/triggerbot, built on the user's offsets.hpp (version-70bb79661b974de9).
// Usage:  rbx-esp.exe --probe                  print what every offset resolves to, then exit
//         rbx-esp.exe [options]                run the overlay (END key quits)
//           --fov DEG              vertical camera FOV, default 70 (Roblox default; UNASSUMED if changed)
//           --aim-fov PX           aim-assist selection radius in screen pixels, default 120, UNCALIBRATED
//           --smoothing F          0..1, 1 = snap instantly, default 0.35, UNCALIBRATED
//           --trigger-tol PX       triggerbot fire tolerance in pixels, default 6, UNCALIBRATED
// Keys:  INSERT toggles the menu. While the menu is open the overlay stops being click-through, so
//        you can click its widgets; close it (INSERT again) to click through to the game again.
//        Hold the mouse side button (XBUTTON2) for aim assist. CAPS LOCK toggles the triggerbot —
//        this works even with the menu closed, same as the menu's own checkbox.
// Aim assist only ever moves the mouse toward a target already inside the aim-fov of screen center;
// it never aims from zero. The triggerbot only fires while Roblox has foreground focus (rechecked
// every frame) and releases nothing held because it never holds a key, only sends a down+up click.
// Settings persist to rbx-esp.cfg next to the exe via the menu's Save button; Load() runs at startup.
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "aim.hpp"
#include "config.hpp"
#include "imgui.h"
#include "input.hpp"
#include "overlay.hpp"
#include "process.hpp"
#include "rbx.hpp"

namespace {
constexpr wchar_t kExe[] = L"RobloxPlayerBeta.exe";
constexpr char kConfigPath[] = "rbx-esp.cfg";
// Roblox's Camera.FieldOfView default is 70 degrees (vertical). The dump has NO camera FOV offset, so
// this is an ASSUMPTION; the menu's FOV slider lets you correct it live. Boxes drift at screen edges
// if it is wrong.
constexpr float kDefaultFovDeg = 70.0f;
// ASSUMED R15-like proportions in studs, UNCALIBRATED. Tune after looking at a real character.
constexpr float kAboveRoot = 2.8f, kBelowRoot = 3.2f, kWidthRatio = 0.55f;
// Where on the box the aim point sits, 0 = top of head, 1 = bottom of root. 0.35 ~= upper chest.
// UNCALIBRATED, and the dump has no hitbox-size offset to check this against.
constexpr float kAimHeightFrac = 0.35f;
constexpr int kAimKey = VK_XBUTTON2;
constexpr int kTriggerToggleKey = VK_CAPITAL;
constexpr int kMenuToggleKey = VK_INSERT;

struct MenuState {
    bool open = false;
    bool espEnabled = true;
    bool aimEnabled = true;
    bool triggerEnabled = false;
    float fov = kDefaultFovDeg;
    float aimFovPx = 120.0f;
    float smoothing = 0.35f;
    float triggerTolPx = 6.0f;
    char nameFilter[64] = "";  // empty = no filter, applies to both ESP and target selection
    std::string lastSaveMsg;
};

void LoadMenu(MenuState& m) {
    auto kv = config::Load(kConfigPath);
    m.espEnabled = config::GetBool(kv, "esp_enabled", m.espEnabled);
    m.aimEnabled = config::GetBool(kv, "aim_enabled", m.aimEnabled);
    m.triggerEnabled = config::GetBool(kv, "trigger_enabled", m.triggerEnabled);
    m.fov = config::GetFloat(kv, "fov", m.fov);
    m.aimFovPx = config::GetFloat(kv, "aim_fov_px", m.aimFovPx);
    m.smoothing = config::GetFloat(kv, "smoothing", m.smoothing);
    m.triggerTolPx = config::GetFloat(kv, "trigger_tol_px", m.triggerTolPx);
    std::string nf = config::GetString(kv, "name_filter", "");
    std::snprintf(m.nameFilter, sizeof(m.nameFilter), "%s", nf.c_str());
}

bool SaveMenu(const MenuState& m) {
    return config::Save(kConfigPath, {
        {"esp_enabled", m.espEnabled ? "1" : "0"},
        {"aim_enabled", m.aimEnabled ? "1" : "0"},
        {"trigger_enabled", m.triggerEnabled ? "1" : "0"},
        {"fov", std::to_string(m.fov)},
        {"aim_fov_px", std::to_string(m.aimFovPx)},
        {"smoothing", std::to_string(m.smoothing)},
        {"trigger_tol_px", std::to_string(m.triggerTolPx)},
        {"name_filter", m.nameFilter},
    });
}

// A MegaHack-ish dark blue skin. Cosmetic only — every control above still works with ImGui's
// default style, this just changes colors.
void ApplyMenuStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 6.0f;
    s.FrameRounding = 4.0f;
    s.GrabRounding = 4.0f;
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.09f, 0.10f, 0.14f, 0.97f);
    c[ImGuiCol_TitleBg] = ImVec4(0.14f, 0.22f, 0.42f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.17f, 0.28f, 0.52f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.17f, 0.28f, 0.52f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.36f, 0.64f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.12f, 0.20f, 0.40f, 1.00f);
    c[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.16f, 0.22f, 1.00f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.20f, 0.28f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.30f, 0.50f, 0.85f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.40f, 0.60f, 0.95f, 1.00f);
    c[ImGuiCol_CheckMark] = ImVec4(0.40f, 0.65f, 1.00f, 1.00f);
}

bool ValidateModule(const Process& p, const ModuleRange& mod) {
    uint16_t mz = 0;
    if (!p.ReadRaw(mod.base, &mz, 2) || mz != 0x5A4D) { std::puts("FAIL: no MZ header at module base"); return false; }
    auto lfanew = Read<uint32_t>(p, mod.base + 0x3C);
    if (!lfanew || *lfanew > 0x1000) { std::puts("FAIL: bad e_lfanew"); return false; }
    auto sig = Read<uint32_t>(p, mod.base + *lfanew);
    auto sizeOfImage = Read<uint32_t>(p, mod.base + *lfanew + 0x50);
    if (!sig || *sig != 0x4550) { std::puts("FAIL: no PE signature"); return false; }
    if (!sizeOfImage || *sizeOfImage != mod.size) {
        std::printf("FAIL: SizeOfImage %#x != module size %#zx\n", sizeOfImage ? *sizeOfImage : 0, mod.size);
        return false;
    }
    return true;
}

int Probe(const Process& p, const ModuleRange& mod) {
    rbx::Reader r(p, mod.base, mod.size);
    std::printf("module base %#zx size %#zx; FakeDataModel RVA %#llx (inside image: %s)\n", mod.base, mod.size,
                static_cast<unsigned long long>(Offsets::FakeDataModel::Pointer),
                Offsets::FakeDataModel::Pointer < mod.size ? "yes" : "NO");
    auto dm = r.DataModel();
    if (!dm) { std::puts("A1 FAILED: DataModel did not resolve (stale offsets or wrong build?)"); return 2; }
    auto dmCls = r.ClassName(*dm);
    std::printf("DataModel %#zx  ClassName=%s  (expect 'DataModel')\n", *dm, dmCls ? dmCls->c_str() : "<unreadable>");
    int shown = 0;
    for (uintptr_t c : r.Children(*dm)) {
        auto n = r.Name(c), k = r.ClassName(c);
        std::printf("  child %#zx  name=%s  class=%s\n", c, n ? n->c_str() : "?", k ? k->c_str() : "?");
        if (++shown >= 40) break;
    }
    rbx::Frame f;
    auto st = r.Snapshot(f);
    std::printf("snapshot: %s\n", rbx::ToString(st));
    if (st != rbx::Status::Ok) return 3;
    auto row = BasisFromRotation(f.camRot, true);
    auto col = BasisFromRotation(f.camRot, false);
    std::printf("local=%s cam=(%.2f %.2f %.2f) orthonormal row-major=%d column-major=%d\n", f.localName.c_str(),
                f.camPos.x, f.camPos.y, f.camPos.z, Orthonormal(row), Orthonormal(col));
    std::printf("look vector if row-major: (%.2f %.2f %.2f)  Move the camera and re-run to see which makes sense.\n",
                -row.back.x, -row.back.y, -row.back.z);
    for (auto& e : f.players)
        std::printf("  player %s pos=(%.1f %.1f %.1f) hp=%.0f/%.0f\n", e.name.c_str(), e.pos.x, e.pos.y, e.pos.z,
                    e.health, e.maxHealth);
    std::printf("%zu other players resolved\n", f.players.size());
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    bool probe = false;
    MenuState menu;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--probe")) probe = true;
        else if (!std::strcmp(argv[i], "--fov") && i + 1 < argc) menu.fov = static_cast<float>(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--aim-fov") && i + 1 < argc) menu.aimFovPx = static_cast<float>(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--smoothing") && i + 1 < argc) menu.smoothing = static_cast<float>(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--trigger-tol") && i + 1 < argc) menu.triggerTolPx = static_cast<float>(std::atof(argv[++i]));
    }
    LoadMenu(menu);  // file values override the compiled-in defaults, but not an explicit CLI flag above
    if (!(menu.fov > 1 && menu.fov < 120)) { std::puts("fov must be between 1 and 120"); return 1; }
    if (!(menu.aimFovPx > 0 && menu.aimFovPx < 2000)) { std::puts("aim-fov must be between 0 and 2000"); return 1; }
    if (!(menu.smoothing > 0 && menu.smoothing <= 1)) { std::puts("smoothing must be between 0 (exclusive) and 1"); return 1; }
    if (!(menu.triggerTolPx > 0 && menu.triggerTolPx < 200)) { std::puts("trigger-tol must be between 0 and 200"); return 1; }

    Process proc;
    if (!proc.Attach(kExe)) {
        std::printf("Attach failed, GetLastError=%lu%s\n", proc.lastError(),
                    proc.lastError() == 5 ? " (access denied: the handle was refused)" : "");
        return 1;
    }
    auto mod = proc.Module(kExe);
    if (!mod || !ValidateModule(proc, *mod)) return 1;
    if (probe) return Probe(proc, *mod);

    rbx::Reader reader(proc, mod->base, mod->size);
    Overlay overlay;
    if (!overlay.Init(proc.pid())) { std::puts("Overlay init failed (is the Roblox window visible?)"); return 1; }
    ApplyMenuStyle();

    rbx::Frame frame;
    rbx::Status status = rbx::Status::NoDataModel;
    auto lastRead = std::chrono::steady_clock::time_point{};
    auto lastClear = std::chrono::steady_clock::now();
    bool lastCapsDown = false, lastInsertDown = false;
    auto saveMsgUntil = std::chrono::steady_clock::time_point{};

    while (proc.Alive()) {
        auto now = std::chrono::steady_clock::now();
        if (now - lastClear > std::chrono::seconds(2)) { reader.ClearCaches(); lastClear = now; }
        if (now - lastRead > std::chrono::milliseconds(16)) {  // ~60 Hz snapshot
            rbx::Frame next;
            status = reader.Snapshot(next);
            if (status == rbx::Status::Ok) frame = std::move(next);
            else frame.players.clear();  // never draw stale entities
            lastRead = now;
        }

        // Edge-detected toggles. CAPS LOCK/INSERT work regardless of overlay focus (raw key state),
        // and are read even while the menu is closed.
        bool capsDown = input::KeyDown(kTriggerToggleKey);
        if (capsDown && !lastCapsDown) menu.triggerEnabled = !menu.triggerEnabled;
        lastCapsDown = capsDown;
        bool insertDown = input::KeyDown(kMenuToggleKey);
        if (insertDown && !lastInsertDown) menu.open = !menu.open;
        lastInsertDown = insertDown;
        overlay.SetInteractive(menu.open);  // click-through except while the menu is open

        std::vector<AimCandidate> candidates;  // rebuilt each frame from the same snapshot the overlay draws
        float screenW = 0, screenH = 0;
        bool haveBasis = false;

        bool ok = overlay.Frame([&](ImDrawList* dl, float w, float h) {
            screenW = w;
            screenH = h;
            if (status != rbx::Status::Ok) dl->AddText({10, 10}, IM_COL32(255, 80, 80, 255), rbx::ToString(status));
            CameraBasis basis{};
            if (status == rbx::Status::Ok) {
                basis = BasisFromRotation(frame.camRot, true);
                if (!Orthonormal(basis)) basis = BasisFromRotation(frame.camRot, false);
                haveBasis = true;
                std::string filter = menu.nameFilter;
                for (const auto& e : frame.players) {
                    if (!filter.empty() && e.name.find(filter) == std::string::npos) continue;
                    Vec3 top{e.pos.x, e.pos.y + kAboveRoot, e.pos.z}, bot{e.pos.x, e.pos.y - kBelowRoot, e.pos.z};
                    auto st = WorldToScreen(frame.camPos, basis, menu.fov, w, h, top);
                    auto sb = WorldToScreen(frame.camPos, basis, menu.fov, w, h, bot);
                    if (!st || !sb) continue;
                    float bh = sb->y - st->y, bw = bh * kWidthRatio, cx = (st->x + sb->x) * 0.5f;
                    if (bh < 4 || bh > h * 2) continue;
                    if (menu.espEnabled) {
                        dl->AddRect({cx - bw / 2, st->y}, {cx + bw / 2, sb->y}, IM_COL32(255, 255, 255, 255));
                        float frac = e.health / e.maxHealth;
                        frac = frac < 0 ? 0 : (frac > 1 ? 1 : frac);
                        dl->AddRectFilled(
                            {cx - bw / 2 - 5, sb->y}, {cx - bw / 2 - 2, sb->y - bh * frac},
                            IM_COL32(static_cast<int>(255 * (1 - frac)), static_cast<int>(255 * frac), 0, 255));
                        char label[160];
                        std::snprintf(label, sizeof(label), "%s [%.0fm]", e.name.c_str(),
                                      Length(e.pos - frame.camPos) * 0.28f);
                        dl->AddText({cx - bw / 2, st->y - 14}, IM_COL32(255, 255, 255, 255), label);
                    }
                    candidates.push_back({e.name, cx, st->y + bh * kAimHeightFrac, st->depth});
                }
            }
            if (menu.triggerEnabled) dl->AddCircle({w / 2, h / 2}, menu.triggerTolPx, IM_COL32(255, 0, 0, 180));

            if (!menu.open) return;
            ImGui::SetNextWindowSize(ImVec2(300, 0), ImGuiCond_FirstUseEver);
            ImGui::Begin("rbx-esp", &menu.open);
            ImGui::TextColored(ImVec4(0.6f, 0.75f, 1.0f, 1.0f), "%s  |  %zu players", rbx::ToString(status),
                                frame.players.size());
            if (ImGui::Button("Save")) {
                menu.lastSaveMsg = SaveMenu(menu) ? "saved" : "save FAILED (check file permissions)";
                saveMsgUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            }
            if (std::chrono::steady_clock::now() < saveMsgUntil) {
                ImGui::SameLine();
                ImGui::TextUnformatted(menu.lastSaveMsg.c_str());
            }
            ImGui::Separator();
            ImGui::Checkbox("ESP", &menu.espEnabled);
            ImGui::Checkbox("Aim assist (hold side mouse button)", &menu.aimEnabled);
            ImGui::Checkbox("Triggerbot (or CAPS LOCK)", &menu.triggerEnabled);
            ImGui::InputText("Name filter", menu.nameFilter, sizeof(menu.nameFilter));
            ImGui::SliderFloat("Camera FOV", &menu.fov, 40.0f, 110.0f, "%.0f deg");
            ImGui::SliderFloat("Aim FOV", &menu.aimFovPx, 10.0f, 400.0f, "%.0f px");
            ImGui::SliderFloat("Smoothing", &menu.smoothing, 0.01f, 1.0f, "%.2f");
            ImGui::SliderFloat("Trigger tolerance", &menu.triggerTolPx, 1.0f, 50.0f, "%.0f px");
            ImGui::End();
        });
        if (!ok) break;
        if (status != rbx::Status::Ok || !haveBasis || screenW < 1 || screenH < 1) continue;

        // Everything past this point can move the mouse or click, so re-verify focus right here,
        // the frame it's about to act, not once at loop start. While the menu is open the window
        // isn't click-through, so skip acting on the game to avoid fighting the user's own clicks.
        if (menu.open || !input::ForegroundIsPid(proc.pid())) continue;
        float cx = screenW / 2.0f, cy = screenH / 2.0f;  // ASSUMPTION: default centered crosshair/FOV reticle

        if (menu.aimEnabled && input::KeyDown(kAimKey)) {
            if (auto target = SelectTarget(candidates, cx, cy, menu.aimFovPx)) {
                float dx, dy;
                SmoothedDelta(cx, cy, target->screenX, target->screenY, menu.smoothing, dx, dy);
                input::MoveMouseRelative(static_cast<int>(dx), static_cast<int>(dy));
            }
        }
        if (menu.triggerEnabled) {
            if (auto target = SelectTarget(candidates, cx, cy, menu.triggerTolPx * 3))
                if (OnTarget(cx, cy, target->screenX, target->screenY, menu.triggerTolPx)) input::ClickLeft();
        }
    }
    return 0;
}
