#pragma once
#include <windows.h>

#include <functional>

struct ImDrawList;

// Transparent, click-through, topmost D3D11 + ImGui window that follows a target window's client area.
class Overlay {
public:
    using DrawFn = std::function<void(ImDrawList*, float width, float height)>;

    Overlay() = default;
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;
    ~Overlay();

    bool Init(DWORD targetPid);
    // Pumps messages, renders one frame. Returns false when the overlay should close.
    bool Frame(const DrawFn& draw);
    // false (default): the window is WS_EX_TRANSPARENT, so clicks and mouse input pass straight
    // through to the game underneath — correct for ESP-only drawing. true: the window stops being
    // click-through so ImGui widgets (buttons, sliders, text input) can actually receive mouse and
    // keyboard input, for when a menu is open. Call this before Frame() each tick with the menu's
    // current open/closed state; it's a no-op once already in that state.
    void SetInteractive(bool interactive);

private:
    struct Impl;
    Impl* p_ = nullptr;
};
