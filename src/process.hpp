#pragma once
#include <windows.h>
#include <tlhelp32.h>

#include <chrono>
#include <optional>
#include <string_view>
#include <thread>

#include "memory.hpp"

struct ModuleRange {
    uintptr_t base{};
    size_t size{};
};

class Process final : public IMemory {
public:
    Process() = default;
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    ~Process() override {
        if (h_) CloseHandle(h_);
    }

    // Attach by exe name. On failure lastError() holds GetLastError(); 5 = access denied.
    bool Attach(std::wstring_view exeName) {
        Detach();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) {
            err_ = GetLastError();
            return false;
        }
        PROCESSENTRY32W pe{sizeof(pe)};
        DWORD found = 0;
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (exeName == pe.szExeFile) {
                found = pe.th32ProcessID;
                break;
            }
        }
        CloseHandle(snap);
        if (!found) {
            err_ = ERROR_NOT_FOUND;
            return false;
        }
        h_ = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, found);
        if (!h_) {
            err_ = GetLastError();
            return false;
        }
        pid_ = found;
        return true;
    }

    // Blocks until the process appears or timeoutMs elapses (0 = forever). Returns true if attached.
    bool WaitAndAttach(std::wstring_view exeName, int timeoutMs = 0, int pollMs = 500) {
        auto start = std::chrono::steady_clock::now();
        for (;;) {
            if (Attach(exeName)) return true;
            if (timeoutMs > 0) {
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count();
                if (elapsed >= timeoutMs) return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        }
    }

    void Detach() {
        if (h_) {
            CloseHandle(h_);
            h_ = nullptr;
        }
        pid_ = 0;
        err_ = 0;
    }

    std::optional<ModuleRange> Module(std::wstring_view name) const {
        if (!h_) return std::nullopt;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
        if (snap == INVALID_HANDLE_VALUE) return std::nullopt;
        MODULEENTRY32W me{sizeof(me)};
        std::optional<ModuleRange> r;
        for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
            if (name == me.szModule) {
                r = ModuleRange{reinterpret_cast<uintptr_t>(me.modBaseAddr), me.modBaseSize};
                break;
            }
        }
        CloseHandle(snap);
        return r;
    }

    bool Alive() const override {
        DWORD code = 0;
        return h_ && GetExitCodeProcess(h_, &code) && code == STILL_ACTIVE;
    }

    bool ReadRaw(uintptr_t addr, void* out, size_t n) const override {
        SIZE_T got = 0;
        return h_ && ReadProcessMemory(h_, reinterpret_cast<LPCVOID>(addr), out, n, &got) && got == n;
    }

    DWORD pid() const { return pid_; }
    DWORD lastError() const { return err_; }

private:
    HANDLE h_{};
    DWORD pid_{};
    DWORD err_{};
};
