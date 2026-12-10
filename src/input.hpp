#pragma once
// Thin SendInput / key-state wrapper. Relative mouse only.
#include <windows.h>
#include <string>

namespace input {

inline bool ForegroundIsPid(DWORD pid) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    return fgPid == pid;
}

inline void MoveMouseRelative(int dx, int dy) {
    if (dx == 0 && dy == 0) return;
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = dx;
    in.mi.dy = dy;
    in.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &in, sizeof(INPUT));
}

inline void ClickLeft() {
    INPUT in[2]{};
    in[0].type = INPUT_MOUSE;
    in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[1].type = INPUT_MOUSE;
    in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(2, in, sizeof(INPUT));
}

inline bool KeyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// Human-readable name for common VKs (menu + console).
inline const char* VkName(int vk) {
    switch (vk) {
        case VK_LBUTTON: return "MOUSE1";
        case VK_RBUTTON: return "MOUSE2";
        case VK_MBUTTON: return "MOUSE3";
        case VK_XBUTTON1: return "MOUSE4";
        case VK_XBUTTON2: return "MOUSE5";
        case VK_BACK: return "BACKSPACE";
        case VK_TAB: return "TAB";
        case VK_RETURN: return "ENTER";
        case VK_SHIFT: return "SHIFT";
        case VK_CONTROL: return "CTRL";
        case VK_MENU: return "ALT";
        case VK_CAPITAL: return "CAPS";
        case VK_ESCAPE: return "ESC";
        case VK_SPACE: return "SPACE";
        case VK_PRIOR: return "PGUP";
        case VK_NEXT: return "PGDN";
        case VK_END: return "END";
        case VK_HOME: return "HOME";
        case VK_LEFT: return "LEFT";
        case VK_UP: return "UP";
        case VK_RIGHT: return "RIGHT";
        case VK_DOWN: return "DOWN";
        case VK_INSERT: return "INSERT";
        case VK_DELETE: return "DELETE";
        case VK_F1: return "F1";
        case VK_F2: return "F2";
        case VK_F3: return "F3";
        case VK_F4: return "F4";
        case VK_F5: return "F5";
        case VK_F6: return "F6";
        case VK_F7: return "F7";
        case VK_F8: return "F8";
        case VK_F9: return "F9";
        case VK_F10: return "F10";
        case VK_F11: return "F11";
        case VK_F12: return "F12";
        case VK_LSHIFT: return "LSHIFT";
        case VK_RSHIFT: return "RSHIFT";
        case VK_LCONTROL: return "LCTRL";
        case VK_RCONTROL: return "RCTRL";
        case VK_LMENU: return "LALT";
        case VK_RMENU: return "RALT";
        case VK_OEM_3: return "TILDE";
        default:
            if (vk >= '0' && vk <= '9') {
                static thread_local char b[2];
                b[0] = static_cast<char>(vk);
                b[1] = 0;
                return b;
            }
            if (vk >= 'A' && vk <= 'Z') {
                static thread_local char b[2];
                b[0] = static_cast<char>(vk);
                b[1] = 0;
                return b;
            }
            return "VK?";
    }
}

// Parse common names or decimal VK. Returns 0 on failure.
inline int ParseVk(const std::string& s) {
    if (s.empty()) return 0;
    std::string u = s;
    for (char& c : u) c = static_cast<char>(::toupper(static_cast<unsigned char>(c)));
    if (u == "MOUSE1" || u == "M1") return VK_LBUTTON;
    if (u == "MOUSE2" || u == "M2") return VK_RBUTTON;
    if (u == "MOUSE3" || u == "M3") return VK_MBUTTON;
    if (u == "MOUSE4" || u == "M4" || u == "XBUTTON1") return VK_XBUTTON1;
    if (u == "MOUSE5" || u == "M5" || u == "XBUTTON2") return VK_XBUTTON2;
    if (u == "CAPS" || u == "CAPSLOCK") return VK_CAPITAL;
    if (u == "INSERT" || u == "INS") return VK_INSERT;
    if (u == "END") return VK_END;
    if (u == "HOME") return VK_HOME;
    if (u == "DELETE" || u == "DEL") return VK_DELETE;
    if (u == "TAB") return VK_TAB;
    if (u == "SPACE") return VK_SPACE;
    if (u == "SHIFT") return VK_SHIFT;
    if (u == "CTRL" || u == "CONTROL") return VK_CONTROL;
    if (u == "ALT") return VK_MENU;
    if (u == "LALT") return VK_LMENU;
    if (u == "RALT") return VK_RMENU;
    if (u == "LSHIFT") return VK_LSHIFT;
    if (u == "RSHIFT") return VK_RSHIFT;
    if (u == "LCTRL") return VK_LCONTROL;
    if (u == "RCTRL") return VK_RCONTROL;
    if (u == "TILDE" || u == "`") return VK_OEM_3;
    if (u.size() >= 2 && (u[0] == 'F' || u[0] == 'f')) {
        int n = atoi(u.c_str() + 1);
        if (n >= 1 && n <= 12) return VK_F1 + (n - 1);
    }
    if (u.size() == 1) {
        char c = u[0];
        if (c >= '0' && c <= '9') return c;
        if (c >= 'A' && c <= 'Z') return c;
    }
    // decimal
    try {
        int v = std::stoi(u);
        if (v > 0 && v < 256) return v;
    } catch (...) {
    }
    return 0;
}

}  // namespace input
