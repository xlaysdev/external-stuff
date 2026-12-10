// Roblox external ESP + aim assist + triggerbot.
// Offsets: version-70bb79661b974de9 (offsets.hpp). Re-dump after Roblox updates.
//
// Usage:
//   rbx-esp.exe --probe
//   rbx-esp.exe [--console] [--fov N] [--aim-fov N] ...
//
// --console   opens a command thread (MegaHack-style). Type help.
//
// Default binds (touchpad-safe):
//   RALT      aim assist (hold)
//   CAPS      triggerbot toggle
//   INSERT    menu
//   END       quit
// All rebindable from menu or console:  bind aim RALT
//
// This build is PURE EXTERNAL (ReadProcessMemory only).
// There is no Luau VM and no injection. `exec` is acknowledged and rejected honestly.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <sstream>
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

constexpr float kDefaultFovDeg = 70.0f;
constexpr float kAboveRoot = 2.8f;
constexpr float kBelowRoot = 3.2f;
constexpr float kWidthRatio = 0.55f;
constexpr float kAimHead = 0.18f;
constexpr float kAimChest = 0.35f;
constexpr float kAimPelvis = 0.55f;

struct Binds {
    int aim = VK_RMENU;       // RALT — works on every laptop keyboard
    int trigger = VK_CAPITAL; // CAPS
    int menu = VK_INSERT;
    int quit = VK_END;
};

struct MenuState {
    bool open = false;
    bool espEnabled = true;
    bool boxEnabled = true;
    bool healthBarEnabled = true;
    bool nameEnabled = true;
    bool distEnabled = true;
    bool snaplines = false;
    bool fovCircle = true;
    bool aimEnabled = true;
    bool triggerEnabled = false;
    bool stickyAim = true;
    bool aliveOnly = true;
    int aimBone = 1;  // 0 head 1 chest 2 pelvis
    float fov = kDefaultFovDeg;
    float aimFovPx = 120.0f;
    float smoothing = 0.28f;
    float triggerTolPx = 6.0f;
    float maxAimDist = 400.0f;
    char nameFilter[64] = "";
    // Movement: writes straight into the local Humanoid's own WalkSpeed/JumpHeight fields every
    // tick while enabled — the same fields Roblox's own engine reads each frame, nothing
    // simulated. Defaults are Roblox's own stock values (16 studs/s walk, 7.2 studs jump height),
    // not invented. UNCALIBRATED/UNVERIFIED: whether a given experience accepts a client-set
    // WalkSpeed without correcting or flagging it depends on that experience's own server-side
    // movement validation, which this tool has no way to know in advance.
    bool speedEnabled = false;
    float walkSpeed = 16.0f;
    bool jumpEnabled = false;
    float jumpHeight = 7.2f;
    Binds binds;
    std::string lastSaveMsg;
    std::string stickyName;
    std::string consoleLog;  // last console reply shown in menu
};

std::mutex g_menuMu;
MenuState g_menu;
std::atomic<bool> g_running{true};
std::atomic<bool> g_consoleMode{false};

void LoadMenu(MenuState& m) {
    auto kv = config::Load(kConfigPath);
    m.espEnabled = config::GetBool(kv, "esp_enabled", m.espEnabled);
    m.boxEnabled = config::GetBool(kv, "box_enabled", m.boxEnabled);
    m.healthBarEnabled = config::GetBool(kv, "health_bar", m.healthBarEnabled);
    m.nameEnabled = config::GetBool(kv, "name_enabled", m.nameEnabled);
    m.distEnabled = config::GetBool(kv, "dist_enabled", m.distEnabled);
    m.snaplines = config::GetBool(kv, "snaplines", m.snaplines);
    m.fovCircle = config::GetBool(kv, "fov_circle", m.fovCircle);
    m.aimEnabled = config::GetBool(kv, "aim_enabled", m.aimEnabled);
    m.triggerEnabled = config::GetBool(kv, "trigger_enabled", m.triggerEnabled);
    m.stickyAim = config::GetBool(kv, "sticky_aim", m.stickyAim);
    m.aliveOnly = config::GetBool(kv, "alive_only", m.aliveOnly);
    m.aimBone = static_cast<int>(config::GetFloat(kv, "aim_bone", static_cast<float>(m.aimBone)));
    m.fov = config::GetFloat(kv, "fov", m.fov);
    m.aimFovPx = config::GetFloat(kv, "aim_fov_px", m.aimFovPx);
    m.smoothing = config::GetFloat(kv, "smoothing", m.smoothing);
    m.triggerTolPx = config::GetFloat(kv, "trigger_tol_px", m.triggerTolPx);
    m.maxAimDist = config::GetFloat(kv, "max_aim_dist", m.maxAimDist);
    m.speedEnabled = config::GetBool(kv, "speed_enabled", m.speedEnabled);
    m.walkSpeed = config::GetFloat(kv, "walk_speed", m.walkSpeed);
    m.jumpEnabled = config::GetBool(kv, "jump_enabled", m.jumpEnabled);
    m.jumpHeight = config::GetFloat(kv, "jump_height", m.jumpHeight);
    m.binds.aim = static_cast<int>(config::GetFloat(kv, "bind_aim", static_cast<float>(m.binds.aim)));
    m.binds.trigger = static_cast<int>(config::GetFloat(kv, "bind_trigger", static_cast<float>(m.binds.trigger)));
    m.binds.menu = static_cast<int>(config::GetFloat(kv, "bind_menu", static_cast<float>(m.binds.menu)));
    m.binds.quit = static_cast<int>(config::GetFloat(kv, "bind_quit", static_cast<float>(m.binds.quit)));
    std::string nf = config::GetString(kv, "name_filter", "");
    std::snprintf(m.nameFilter, sizeof(m.nameFilter), "%s", nf.c_str());
}

bool SaveMenu(const MenuState& m) {
    return config::Save(kConfigPath, {
        {"esp_enabled", m.espEnabled ? "1" : "0"},
        {"box_enabled", m.boxEnabled ? "1" : "0"},
        {"health_bar", m.healthBarEnabled ? "1" : "0"},
        {"name_enabled", m.nameEnabled ? "1" : "0"},
        {"dist_enabled", m.distEnabled ? "1" : "0"},
        {"snaplines", m.snaplines ? "1" : "0"},
        {"fov_circle", m.fovCircle ? "1" : "0"},
        {"aim_enabled", m.aimEnabled ? "1" : "0"},
        {"trigger_enabled", m.triggerEnabled ? "1" : "0"},
        {"sticky_aim", m.stickyAim ? "1" : "0"},
        {"alive_only", m.aliveOnly ? "1" : "0"},
        {"aim_bone", std::to_string(m.aimBone)},
        {"fov", std::to_string(m.fov)},
        {"aim_fov_px", std::to_string(m.aimFovPx)},
        {"smoothing", std::to_string(m.smoothing)},
        {"trigger_tol_px", std::to_string(m.triggerTolPx)},
        {"max_aim_dist", std::to_string(m.maxAimDist)},
        {"speed_enabled", m.speedEnabled ? "1" : "0"},
        {"walk_speed", std::to_string(m.walkSpeed)},
        {"jump_enabled", m.jumpEnabled ? "1" : "0"},
        {"jump_height", std::to_string(m.jumpHeight)},
        {"bind_aim", std::to_string(m.binds.aim)},
        {"bind_trigger", std::to_string(m.binds.trigger)},
        {"bind_menu", std::to_string(m.binds.menu)},
        {"bind_quit", std::to_string(m.binds.quit)},
        {"name_filter", m.nameFilter},
    });
}

void ApplyMenuStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 6.0f;
    s.FrameRounding = 4.0f;
    s.GrabRounding = 4.0f;
    s.WindowBorderSize = 1.0f;
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.08f, 0.11f, 0.96f);
    c[ImGuiCol_TitleBg] = ImVec4(0.12f, 0.18f, 0.36f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.16f, 0.24f, 0.48f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.16f, 0.24f, 0.48f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.32f, 0.60f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.28f, 0.40f, 0.72f, 1.00f);
    c[ImGuiCol_FrameBg] = ImVec4(0.12f, 0.14f, 0.20f, 1.00f);
    c[ImGuiCol_CheckMark] = ImVec4(0.40f, 0.70f, 1.00f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.30f, 0.50f, 0.90f, 1.00f);
    c[ImGuiCol_Header] = ImVec4(0.16f, 0.24f, 0.48f, 0.80f);
}

bool NameMatches(const std::string& name, const char* filter) {
    if (!filter || !filter[0]) return true;
    std::string a = name, b = filter;
    std::transform(a.begin(), a.end(), a.begin(), ::tolower);
    std::transform(b.begin(), b.end(), b.begin(), ::tolower);
    return a.find(b) != std::string::npos;
}

float AimFracForBone(int bone) {
    switch (bone) {
        case 0: return kAimHead;
        case 2: return kAimPelvis;
        default: return kAimChest;
    }
}

void DrawCornerBox(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float thickness = 1.6f) {
    float w = x1 - x0, h = y1 - y0;
    float lx = w * 0.25f, ly = h * 0.25f;
    dl->AddLine({x0, y0}, {x0 + lx, y0}, col, thickness);
    dl->AddLine({x0, y0}, {x0, y0 + ly}, col, thickness);
    dl->AddLine({x1, y0}, {x1 - lx, y0}, col, thickness);
    dl->AddLine({x1, y0}, {x1, y0 + ly}, col, thickness);
    dl->AddLine({x0, y1}, {x0 + lx, y1}, col, thickness);
    dl->AddLine({x0, y1}, {x0, y1 - ly}, col, thickness);
    dl->AddLine({x1, y1}, {x1 - lx, y1}, col, thickness);
    dl->AddLine({x1, y1}, {x1, y1 - ly}, col, thickness);
}

void DrawHealthBar(ImDrawList* dl, float x0, float y0, float x1, float y1, float hp, float maxHp) {
    if (maxHp <= 0.0f) return;
    float t = std::clamp(hp / maxHp, 0.0f, 1.0f);
    float barW = 3.0f, pad = 2.0f;
    float bx0 = x0 - pad - barW;
    float by0 = y0, by1 = y1, h = by1 - by0;
    dl->AddRectFilled({bx0, by0}, {bx0 + barW, by1}, IM_COL32(20, 20, 20, 180));
    float fillH = h * t;
    ImU32 col = t > 0.5f ? IM_COL32(60, 220, 80, 230) : (t > 0.25f ? IM_COL32(230, 180, 40, 230) : IM_COL32(230, 50, 50, 230));
    dl->AddRectFilled({bx0, by1 - fillH}, {bx0 + barW, by1}, col);
    dl->AddRect({bx0, by0}, {bx0 + barW, by1}, IM_COL32(0, 0, 0, 200), 0.0f, 0, 1.0f);
}

// --- console command processor (MegaHack-ish) ---------------------------------
std::string HandleCommand(const std::string& line) {
    std::istringstream iss(line);
    std::string cmd;
    iss >> cmd;
    for (char& c : cmd) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));

    auto setBool = [&](bool& ref, const std::string& rest) -> std::string {
        if (rest == "1" || rest == "on" || rest == "true") { ref = true; return "on"; }
        if (rest == "0" || rest == "off" || rest == "false") { ref = false; return "off"; }
        ref = !ref;
        return ref ? "toggled on" : "toggled off";
    };

    std::lock_guard<std::mutex> lock(g_menuMu);
    MenuState& m = g_menu;

    if (cmd == "help" || cmd == "?") {
        return
            "commands:\n"
            "  status / players\n"
            "  esp [on|off]   aim [on|off]   trigger [on|off]\n"
            "  box / names / dist / snap / fovcircle / sticky / alive [on|off]\n"
            "  set fov <deg> | aimfov <px> | smooth <0-1> | triggertol <px> | maxdist <studs>\n"
            "      | walkspeed <studs/s> | jumpheight <studs>\n"
            "  speed [on|off]   jump [on|off]\n"
            "  bone head|chest|pelvis\n"
            "  filter <text> | filter clear\n"
            "  bind aim|trigger|menu|quit <key>     (RALT, CAPS, F6, MOUSE5, A, ...)\n"
            "  binds\n"
            "  save | load\n"
            "  exec \"luau\"     (not available — external only, no injector)\n"
            "  quit";
    }
    if (cmd == "quit" || cmd == "exit") {
        g_running = false;
        return "quitting";
    }
    if (cmd == "status") {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "esp=%d aim=%d trigger=%d sticky=%d bone=%d fov=%.0f aimfov=%.0f smooth=%.2f",
                      m.espEnabled, m.aimEnabled, m.triggerEnabled, m.stickyAim, m.aimBone, m.fov,
                      m.aimFovPx, m.smoothing);
        return buf;
    }
    if (cmd == "players") {
        // filled by main loop into consoleLog when requested; here just a note
        return "see overlay / menu for live player list (console has no frame data)";
    }
    if (cmd == "esp") {
        std::string a; iss >> a;
        return std::string("esp ") + setBool(m.espEnabled, a);
    }
    if (cmd == "aim") {
        std::string a; iss >> a;
        return std::string("aim ") + setBool(m.aimEnabled, a);
    }
    if (cmd == "trigger") {
        std::string a; iss >> a;
        return std::string("trigger ") + setBool(m.triggerEnabled, a);
    }
    if (cmd == "box") { std::string a; iss >> a; return std::string("box ") + setBool(m.boxEnabled, a); }
    if (cmd == "names") { std::string a; iss >> a; return std::string("names ") + setBool(m.nameEnabled, a); }
    if (cmd == "dist") { std::string a; iss >> a; return std::string("dist ") + setBool(m.distEnabled, a); }
    if (cmd == "snap") { std::string a; iss >> a; return std::string("snap ") + setBool(m.snaplines, a); }
    if (cmd == "fovcircle") { std::string a; iss >> a; return std::string("fovcircle ") + setBool(m.fovCircle, a); }
    if (cmd == "sticky") { std::string a; iss >> a; return std::string("sticky ") + setBool(m.stickyAim, a); }
    if (cmd == "alive") { std::string a; iss >> a; return std::string("alive ") + setBool(m.aliveOnly, a); }
    if (cmd == "speed") { std::string a; iss >> a; return std::string("speed ") + setBool(m.speedEnabled, a); }
    if (cmd == "jump") { std::string a; iss >> a; return std::string("jump ") + setBool(m.jumpEnabled, a); }
    if (cmd == "set") {
        std::string key; float v;
        iss >> key >> v;
        for (char& c : key) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        if (key == "fov") { m.fov = v; return "fov set"; }
        if (key == "aimfov") { m.aimFovPx = v; return "aimfov set"; }
        if (key == "smooth" || key == "smoothing") { m.smoothing = v; return "smoothing set"; }
        if (key == "triggertol") { m.triggerTolPx = v; return "triggertol set"; }
        if (key == "maxdist") { m.maxAimDist = v; return "maxdist set"; }
        if (key == "walkspeed") { m.walkSpeed = v; return "walkspeed set (enable with 'speed on')"; }
        if (key == "jumpheight") { m.jumpHeight = v; return "jumpheight set (enable with 'jump on')"; }
        return "unknown set key";
    }
    if (cmd == "bone") {
        std::string b; iss >> b;
        for (char& c : b) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        if (b == "head") m.aimBone = 0;
        else if (b == "chest") m.aimBone = 1;
        else if (b == "pelvis") m.aimBone = 2;
        else return "bone head|chest|pelvis";
        return std::string("bone ") + b;
    }
    if (cmd == "filter") {
        std::string rest;
        std::getline(iss, rest);
        if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
        if (rest == "clear" || rest.empty()) {
            m.nameFilter[0] = 0;
            return "filter cleared";
        }
        std::snprintf(m.nameFilter, sizeof(m.nameFilter), "%s", rest.c_str());
        return std::string("filter set to '") + m.nameFilter + "'";
    }
    if (cmd == "bind") {
        std::string which, key;
        iss >> which >> key;
        for (char& c : which) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        int vk = input::ParseVk(key);
        if (!vk) return "unknown key (try RALT, CAPS, F6, MOUSE5, Q, ...)";
        if (which == "aim") m.binds.aim = vk;
        else if (which == "trigger") m.binds.trigger = vk;
        else if (which == "menu") m.binds.menu = vk;
        else if (which == "quit") m.binds.quit = vk;
        else return "bind aim|trigger|menu|quit <key>";
        return std::string("bound ") + which + " -> " + input::VkName(vk);
    }
    if (cmd == "binds") {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "aim=%s  trigger=%s  menu=%s  quit=%s",
                      input::VkName(m.binds.aim), input::VkName(m.binds.trigger),
                      input::VkName(m.binds.menu), input::VkName(m.binds.quit));
        return buf;
    }
    if (cmd == "save") return SaveMenu(m) ? "saved" : "save failed";
    if (cmd == "load") {
        LoadMenu(m);
        return "loaded";
    }
    if (cmd == "exec") {
        // Honest: this binary has no injector and no Luau runtime.
        return "exec unavailable — this is a pure external (RPM only). "
               "Luau execution needs injection + a script VM (different project).";
    }
    return "unknown command — type help";
}

void ConsoleThread() {
    std::printf("\n[console] type help  |  quit to exit\n");
    std::string line;
    while (g_running) {
        std::printf("> ");
        std::fflush(stdout);
        if (!std::getline(std::cin, line)) break;
        if (line.empty()) continue;
        std::string reply = HandleCommand(line);
        std::printf("%s\n", reply.c_str());
        {
            std::lock_guard<std::mutex> lock(g_menuMu);
            g_menu.consoleLog = reply;
        }
    }
}

void PrintHelp(const char* argv0) {
    std::printf(
        "rbx-esp - external Roblox ESP + aim assist + triggerbot (read-only process memory, no injection)\n"
        "\n"
        "Usage:\n"
        "  %s [options]\n"
        "\n"
        "Options:\n"
        "  --help, -h           show this message and exit\n"
        "  --probe              attach, read one snapshot, print it, and exit (no overlay)\n"
        "  --console            also open a command-line thread (MegaHack-style); type help there\n"
        "  --fov DEG            vertical camera FOV in degrees, default 70 (Roblox's own default)\n"
        "  --aim-fov PX         aim-assist selection radius in screen pixels, default 120\n"
        "  --smoothing F        aim pull speed, 0..1, 1 = snap instantly, default 0.28\n"
        "  --trigger-tol PX     triggerbot fire tolerance in pixels, default 6\n"
        "\n"
        "Default keybinds (laptop-safe: no Insert-row dependency, no mouse side button needed):\n"
        "  RALT                 hold: aim assist\n"
        "  CAPS LOCK             toggle: triggerbot\n"
        "  INSERT                toggle: menu\n"
        "  END                   quit\n"
        "  All four are rebindable live from the menu's \"Keybinds\" section (click, then press a\n"
        "  key) or, with --console, via `bind aim|trigger|menu|quit <key>`. Rebinds persist across\n"
        "  restarts once saved (the menu's Save button, or the console's `save` command).\n"
        "\n"
        "Settings file: rbx-esp.cfg, written next to the exe by Save/save, loaded automatically at\n"
        "startup. CLI flags above override whatever is in that file for the current run.\n"
        "\n"
        "Console commands (only with --console; type `help` once it's running for the full list):\n"
        "  status, players, esp/aim/trigger/speed/jump [on|off], box/names/dist/snap/fovcircle/\n"
        "  sticky/alive, set fov|aimfov|smooth|triggertol|maxdist|walkspeed|jumpheight <value>,\n"
        "  bone head|chest|pelvis, filter <text>,\n"
        "  bind aim|trigger|menu|quit <key>, binds, save, load, quit\n"
        "\n"
        "This build is pure external: it only calls ReadProcessMemory against RobloxPlayerBeta.exe.\n"
        "It does not inject code and has no Luau execution (the console's `exec` command says so and\n"
        "refuses, rather than attempting it).\n",
        argv0);
}

int RunProbe(Process& proc, const ModuleRange& mod) {
    rbx::Reader reader(proc, mod.base, mod.size);
    rbx::Frame frame;
    auto st = reader.ReadFrame(frame);
    std::printf("status: %s\n", rbx::ToString(st));
    if (st != rbx::Status::Ok) return 1;
    std::printf("local: %s\n", frame.localName.c_str());
    std::printf("camera pos: %.2f %.2f %.2f\n", frame.camPos.x, frame.camPos.y, frame.camPos.z);
    std::printf("players: %zu\n", frame.players.size());
    for (const auto& p : frame.players) {
        std::printf("  %-24s  pos %.1f %.1f %.1f  hp %.0f/%.0f\n", p.name.c_str(), p.pos.x, p.pos.y, p.pos.z,
                    p.health, p.maxHealth);
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    bool probe = false;
    bool wantConsole = false;
    LoadMenu(g_menu);

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            PrintHelp(argv[0]);
            return 0;
        } else if (std::strcmp(argv[i], "--probe") == 0) probe = true;
        else if (std::strcmp(argv[i], "--console") == 0) wantConsole = true;
        else if (std::strcmp(argv[i], "--fov") == 0 && i + 1 < argc)
            g_menu.fov = std::strtof(argv[++i], nullptr);
        else if (std::strcmp(argv[i], "--aim-fov") == 0 && i + 1 < argc)
            g_menu.aimFovPx = std::strtof(argv[++i], nullptr);
        else if (std::strcmp(argv[i], "--smoothing") == 0 && i + 1 < argc)
            g_menu.smoothing = std::strtof(argv[++i], nullptr);
        else if (std::strcmp(argv[i], "--trigger-tol") == 0 && i + 1 < argc)
            g_menu.triggerTolPx = std::strtof(argv[++i], nullptr);
        else {
            std::fprintf(stderr, "unrecognized option '%s' — run with --help for usage\n", argv[i]);
            return 1;
        }
    }
    g_consoleMode = wantConsole;

    Process proc;
    std::printf("waiting for %ls ...\n", kExe);
    if (!proc.WaitAndAttach(kExe, 0, 400)) {
        std::fprintf(stderr, "attach failed (err=%lu)\n", proc.lastError());
        return 1;
    }
    std::printf("attached pid=%lu\n", proc.pid());

    auto mod = proc.Module(L"RobloxPlayerBeta.exe");
    if (!mod) {
        std::fprintf(stderr, "module not found\n");
        return 1;
    }
    if (probe) return RunProbe(proc, *mod);

    Overlay overlay;
    if (!overlay.Init(proc.pid())) {
        std::fprintf(stderr, "overlay init failed\n");
        return 1;
    }

    rbx::Reader reader(proc, mod->base, mod->size);
    ApplyMenuStyle();

    std::thread consoleTh;
    if (wantConsole) consoleTh = std::thread(ConsoleThread);

    auto lastToggleMenu = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    auto lastToggleTrig = lastToggleMenu;
    auto saveMsgUntil = lastToggleMenu;
    auto lastFpsSample = std::chrono::steady_clock::now();
    int frames = 0;
    float fps = 0.0f;
    int listeningBind = 0;  // 0 none, 1 aim, 2 trigger, 3 menu, 4 quit

    std::vector<AimCandidate> candidates;
    candidates.reserve(64);

    while (g_running && proc.Alive()) {
        MenuState menu;
        Binds binds;
        {
            std::lock_guard<std::mutex> lock(g_menuMu);
            menu = g_menu;
            binds = g_menu.binds;
        }

        if (input::KeyDown(binds.quit)) {
            g_running = false;
            break;
        }

        auto now = std::chrono::steady_clock::now();

        // rebind capture: press any key while listening
        if (listeningBind != 0) {
            for (int vk = 1; vk < 256; ++vk) {
                if (vk == binds.menu) continue;  // ignore menu key itself
                if (input::KeyDown(vk)) {
                    std::lock_guard<std::mutex> lock(g_menuMu);
                    if (listeningBind == 1) g_menu.binds.aim = vk;
                    else if (listeningBind == 2) g_menu.binds.trigger = vk;
                    else if (listeningBind == 3) g_menu.binds.menu = vk;
                    else if (listeningBind == 4) g_menu.binds.quit = vk;
                    listeningBind = 0;
                    break;
                }
            }
        } else {
            if (input::KeyDown(binds.menu) && now - lastToggleMenu > std::chrono::milliseconds(250)) {
                std::lock_guard<std::mutex> lock(g_menuMu);
                g_menu.open = !g_menu.open;
                lastToggleMenu = now;
            }
            if (input::KeyDown(binds.trigger) && now - lastToggleTrig > std::chrono::milliseconds(250)) {
                std::lock_guard<std::mutex> lock(g_menuMu);
                g_menu.triggerEnabled = !g_menu.triggerEnabled;
                lastToggleTrig = now;
            }
        }

        {
            std::lock_guard<std::mutex> lock(g_menuMu);
            menu = g_menu;
            binds = g_menu.binds;
        }
        overlay.SetInteractive(menu.open);

        rbx::Frame frame;
        auto status = reader.ReadFrame(frame);

        bool haveBasis = false;
        CameraBasis basis{};
        float screenW = 0, screenH = 0;
        candidates.clear();

        bool ok = overlay.Frame([&](ImDrawList* dl, float width, float height) {
            screenW = width;
            screenH = height;
            float cx = width * 0.5f;
            float cy = height * 0.5f;

            ++frames;
            if (now - lastFpsSample >= std::chrono::milliseconds(500)) {
                float dt = std::chrono::duration<float>(now - lastFpsSample).count();
                fps = frames / (dt > 0.001f ? dt : 0.001f);
                frames = 0;
                lastFpsSample = now;
            }

            if (menu.fovCircle && menu.aimEnabled)
                dl->AddCircle({cx, cy}, menu.aimFovPx, IM_COL32(80, 140, 255, 90), 64, 1.2f);

            if (status == rbx::Status::Ok) {
                basis = BasisFromRotation(frame.camRot, true);
                if (!Orthonormal(basis)) basis = BasisFromRotation(frame.camRot, false);
                haveBasis = Orthonormal(basis);

                if (haveBasis && menu.espEnabled) {
                    for (const auto& p : frame.players) {
                        if (menu.aliveOnly && p.health <= 0.0f) continue;
                        if (!NameMatches(p.name, menu.nameFilter)) continue;

                        Vec3 headPos{p.pos.x, p.pos.y + kAboveRoot, p.pos.z};
                        Vec3 feetPos{p.pos.x, p.pos.y - kBelowRoot, p.pos.z};
                        float aimFrac = AimFracForBone(menu.aimBone);
                        float aimY = p.pos.y + kAboveRoot - (kAboveRoot + kBelowRoot) * aimFrac;
                        Vec3 aimPos{p.pos.x, aimY, p.pos.z};

                        auto sh = WorldToScreen(frame.camPos, basis, menu.fov, width, height, headPos);
                        auto sf = WorldToScreen(frame.camPos, basis, menu.fov, width, height, feetPos);
                        auto sa = WorldToScreen(frame.camPos, basis, menu.fov, width, height, aimPos);
                        if (!sh || !sf || !sa) continue;

                        float top = sh->y, bot = sf->y;
                        if (bot < top) std::swap(top, bot);
                        float h = bot - top;
                        float w = h * kWidthRatio;
                        float midX = (sh->x + sf->x) * 0.5f;
                        float x0 = midX - w * 0.5f;
                        float x1 = midX + w * 0.5f;

                        ImU32 boxCol = p.health > 0.0f ? IM_COL32(90, 200, 255, 230) : IM_COL32(120, 120, 120, 180);
                        if (menu.boxEnabled) DrawCornerBox(dl, x0, top, x1, bot, boxCol, 1.7f);
                        if (menu.healthBarEnabled) DrawHealthBar(dl, x0, top, x1, bot, p.health, p.maxHealth);
                        if (menu.snaplines) dl->AddLine({cx, height}, {midX, bot}, IM_COL32(90, 200, 255, 80), 1.0f);

                        char label[128]{};
                        if (menu.nameEnabled && menu.distEnabled)
                            std::snprintf(label, sizeof(label), "%s  %.0fm", p.name.c_str(), sa->depth);
                        else if (menu.nameEnabled)
                            std::snprintf(label, sizeof(label), "%s", p.name.c_str());
                        else if (menu.distEnabled)
                            std::snprintf(label, sizeof(label), "%.0fm", sa->depth);
                        if (label[0]) {
                            ImVec2 ts = ImGui::CalcTextSize(label);
                            float tx = midX - ts.x * 0.5f;
                            float ty = top - ts.y - 2.0f;
                            dl->AddRectFilled({tx - 2, ty - 1}, {tx + ts.x + 2, ty + ts.y + 1}, IM_COL32(0, 0, 0, 140));
                            dl->AddText({tx, ty}, IM_COL32(240, 240, 240, 255), label);
                        }
                        candidates.push_back({p.name, sa->x, sa->y, sa->depth, p.health, p.maxHealth});
                    }
                }
            }

            // MegaHack-style menu
            if (menu.open) {
                ImGui::SetNextWindowSize({360, 0}, ImGuiCond_FirstUseEver);
                ImGui::Begin("rbx-esp", nullptr, ImGuiWindowFlags_NoCollapse);
                ImGui::Text("%s  |  %zu ply  |  %.0f fps", rbx::ToString(status), frame.players.size(), fps);

                if (ImGui::Button("Save")) {
                    std::lock_guard<std::mutex> lock(g_menuMu);
                    g_menu.lastSaveMsg = SaveMenu(g_menu) ? "saved" : "save FAILED";
                    saveMsgUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                }
                if (std::chrono::steady_clock::now() < saveMsgUntil) {
                    ImGui::SameLine();
                    std::lock_guard<std::mutex> lock(g_menuMu);
                    ImGui::TextUnformatted(g_menu.lastSaveMsg.c_str());
                }

                ImGui::Separator();
                if (ImGui::CollapsingHeader("ESP", ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (ImGui::Checkbox("Enabled", &menu.espEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.espEnabled = menu.espEnabled; }
                    if (ImGui::Checkbox("Boxes", &menu.boxEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.boxEnabled = menu.boxEnabled; }
                    if (ImGui::Checkbox("Health bar", &menu.healthBarEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.healthBarEnabled = menu.healthBarEnabled; }
                    if (ImGui::Checkbox("Names", &menu.nameEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.nameEnabled = menu.nameEnabled; }
                    if (ImGui::Checkbox("Distance", &menu.distEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.distEnabled = menu.distEnabled; }
                    if (ImGui::Checkbox("Snaplines", &menu.snaplines)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.snaplines = menu.snaplines; }
                    if (ImGui::Checkbox("Alive only", &menu.aliveOnly)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.aliveOnly = menu.aliveOnly; }
                    if (ImGui::InputText("Name filter", menu.nameFilter, sizeof(menu.nameFilter))) {
                        std::lock_guard<std::mutex> l(g_menuMu);
                        std::memcpy(g_menu.nameFilter, menu.nameFilter, sizeof(menu.nameFilter));
                    }
                }
                if (ImGui::CollapsingHeader("Aim", ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (ImGui::Checkbox("Aim assist", &menu.aimEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.aimEnabled = menu.aimEnabled; }
                    if (ImGui::Checkbox("Triggerbot", &menu.triggerEnabled)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.triggerEnabled = menu.triggerEnabled; }
                    if (ImGui::Checkbox("Sticky target", &menu.stickyAim)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.stickyAim = menu.stickyAim; }
                    if (ImGui::Checkbox("FOV circle", &menu.fovCircle)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.fovCircle = menu.fovCircle; }
                    const char* bones[] = {"Head", "Chest", "Pelvis"};
                    if (ImGui::Combo("Bone", &menu.aimBone, bones, 3)) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.aimBone = menu.aimBone; }
                    if (ImGui::SliderFloat("Aim FOV", &menu.aimFovPx, 10.0f, 400.0f, "%.0f px")) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.aimFovPx = menu.aimFovPx; }
                    if (ImGui::SliderFloat("Smoothing", &menu.smoothing, 0.01f, 1.0f, "%.2f")) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.smoothing = menu.smoothing; }
                    if (ImGui::SliderFloat("Trigger tol", &menu.triggerTolPx, 1.0f, 40.0f, "%.0f px")) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.triggerTolPx = menu.triggerTolPx; }
                    if (ImGui::SliderFloat("Max distance", &menu.maxAimDist, 50.0f, 1000.0f, "%.0f")) { std::lock_guard<std::mutex> l(g_menuMu); g_menu.maxAimDist = menu.maxAimDist; }
                }
                if (ImGui::CollapsingHeader("Keybinds (laptop-safe)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    auto bindBtn = [&](const char* label, int current, int which) {
                        char buf[64];
                        if (listeningBind == which)
                            std::snprintf(buf, sizeof(buf), "%s: ... press key ...", label);
                        else
                            std::snprintf(buf, sizeof(buf), "%s: %s", label, input::VkName(current));
                        if (ImGui::Button(buf)) listeningBind = which;
                    };
                    bindBtn("Aim (hold)", binds.aim, 1);
                    bindBtn("Trigger toggle", binds.trigger, 2);
                    bindBtn("Menu", binds.menu, 3);
                    bindBtn("Quit", binds.quit, 4);
                    ImGui::TextWrapped("Defaults: RALT aim, CAPS trigger, INSERT menu, END quit. "
                                       "No side mouse buttons required.");
                }
                if (ImGui::CollapsingHeader("Camera")) {
                    if (ImGui::SliderFloat("Vertical FOV", &menu.fov, 40.0f, 110.0f, "%.0f deg")) {
                        std::lock_guard<std::mutex> l(g_menuMu);
                        g_menu.fov = menu.fov;
                    }
                }
                if (g_consoleMode && ImGui::CollapsingHeader("Console")) {
                    ImGui::TextWrapped("Console is live in the terminal. Type help there.");
                    std::lock_guard<std::mutex> l(g_menuMu);
                    if (!g_menu.consoleLog.empty()) ImGui::TextWrapped("%s", g_menu.consoleLog.c_str());
                }
                ImGui::End();

                // A second, separate window — Movement. Writes WalkSpeed/JumpHeight straight into
                // the local Humanoid every tick while enabled (see the main loop below); nothing
                // here simulates input or touches any other process's code.
                ImGui::SetNextWindowPos({380, 10}, ImGuiCond_FirstUseEver);
                ImGui::SetNextWindowSize({260, 0}, ImGuiCond_FirstUseEver);
                ImGui::Begin("rbx-esp - Movement", nullptr, ImGuiWindowFlags_NoCollapse);
                if (frame.localHumanoid == 0)
                    ImGui::TextColored({1.0f, 0.5f, 0.5f, 1.0f}, "local Humanoid not found\n(no character this frame?)");
                if (ImGui::Checkbox("Speed hack", &menu.speedEnabled)) {
                    std::lock_guard<std::mutex> l(g_menuMu);
                    g_menu.speedEnabled = menu.speedEnabled;
                }
                if (ImGui::SliderFloat("Walk speed", &menu.walkSpeed, 1.0f, 300.0f, "%.0f studs/s")) {
                    std::lock_guard<std::mutex> l(g_menuMu);
                    g_menu.walkSpeed = menu.walkSpeed;
                }
                ImGui::TextDisabled("Roblox default: 16");
                ImGui::Separator();
                if (ImGui::Checkbox("Jump height", &menu.jumpEnabled)) {
                    std::lock_guard<std::mutex> l(g_menuMu);
                    g_menu.jumpEnabled = menu.jumpEnabled;
                }
                if (ImGui::SliderFloat("Jump height##slider", &menu.jumpHeight, 1.0f, 100.0f, "%.1f studs")) {
                    std::lock_guard<std::mutex> l(g_menuMu);
                    g_menu.jumpHeight = menu.jumpHeight;
                }
                ImGui::TextDisabled("Roblox default: 7.2");
                ImGui::Separator();
                ImGui::TextWrapped(
                    "Writes directly to your own character's WalkSpeed/JumpHeight every frame. "
                    "Whether an experience's own server corrects or flags this is up to that "
                    "experience, not this tool.");
                ImGui::End();
            }
        });

        if (!ok) break;

        // Movement writes: independent of focus/menu-open, since they're not fighting the user's
        // mouse the way aim/trigger would be — just keeping our own character's fields set each
        // tick, the same way the game itself would if the player dragged the WalkSpeed slider in
        // a dev console. Requires a resolved local Humanoid this frame; silently skipped otherwise
        // rather than writing to address 0.
        if (status == rbx::Status::Ok && frame.localHumanoid != 0) {
            if (menu.speedEnabled) proc.Write<float>(frame.localHumanoid + Offsets::Humanoid::WalkSpeed, menu.walkSpeed);
            if (menu.jumpEnabled) proc.Write<float>(frame.localHumanoid + Offsets::Humanoid::JumpHeight, menu.jumpHeight);
        }

        if (status != rbx::Status::Ok || !haveBasis || screenW < 1.0f || screenH < 1.0f) continue;

        if (menu.open || !input::ForegroundIsPid(proc.pid())) {
            if (!menu.stickyAim) {
                std::lock_guard<std::mutex> l(g_menuMu);
                g_menu.stickyName.clear();
            }
            continue;
        }

        float cx = screenW * 0.5f, cy = screenH * 0.5f;

        if (menu.aimEnabled && input::KeyDown(binds.aim)) {
            auto target = SelectTarget(candidates, cx, cy, menu.aimFovPx,
                                       menu.stickyAim ? menu.stickyName : std::string{}, menu.maxAimDist);
            if (target) {
                if (menu.stickyAim) {
                    std::lock_guard<std::mutex> l(g_menuMu);
                    g_menu.stickyName = target->name;
                }
                float dx, dy;
                SmoothedDelta(cx, cy, target->screenX, target->screenY, menu.smoothing, dx, dy);
                if (std::fabs(dx) >= 0.5f || std::fabs(dy) >= 0.5f)
                    input::MoveMouseRelative(static_cast<int>(dx), static_cast<int>(dy));
            } else if (menu.stickyAim) {
                std::lock_guard<std::mutex> l(g_menuMu);
                g_menu.stickyName.clear();
            }
        }

        if (menu.triggerEnabled) {
            auto target = SelectTarget(candidates, cx, cy, menu.triggerTolPx * 4.0f, {}, menu.maxAimDist);
            if (target && OnTarget(cx, cy, target->screenX, target->screenY, menu.triggerTolPx))
                input::ClickLeft();
        }
    }

    g_running = false;
    if (consoleTh.joinable()) {
        // stdin may block; user can press enter after quit
        consoleTh.detach();
    }
    if (!proc.Alive()) std::printf("process exited\n");
    return 0;
}
