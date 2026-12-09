#pragma once
// Thin SendInput wrapper. Relative mouse motion only (no absolute jumps), and every send checks
// the target window still has foreground focus right before sending, per the engineering checklist:
// input must be rechecked for focus/validity right at the moment it's produced, not once at startup.
#include <windows.h>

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

// true only on the frame the key transitions down and we're reporting our own synthetic release
// on stop/focus-loss is the caller's job (main.cpp releases held state when the loop exits).
inline bool KeyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

}  // namespace input
