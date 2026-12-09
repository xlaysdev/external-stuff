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

private:
    struct Impl;
    Impl* p_ = nullptr;
};
