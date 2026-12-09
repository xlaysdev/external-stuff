#pragma once
// Portable memory access layer. No Windows headers, so the core can be tested on any OS.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <type_traits>

struct IMemory {
    virtual ~IMemory() = default;
    // Partial reads must return false.
    virtual bool ReadRaw(uintptr_t addr, void* out, size_t n) const = 0;
    virtual bool Alive() const = 0;
};

// User-mode x64 canonical range, excluding the null page.
inline bool PlausibleAddress(uintptr_t p) { return p >= 0x10000 && p < 0x00007FFFFFFF0000ull; }
// Heap objects are 8-byte aligned.
inline bool PlausibleObject(uintptr_t p) { return PlausibleAddress(p) && (p & 7) == 0; }

template <class T>
std::optional<T> Read(const IMemory& m, uintptr_t addr) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!PlausibleAddress(addr)) return std::nullopt;
    T v{};
    if (!m.ReadRaw(addr, &v, sizeof(T))) return std::nullopt;
    return v;
}

// Reads a pointer and rejects null or implausible values.
inline std::optional<uintptr_t> ReadPtr(const IMemory& m, uintptr_t addr) {
    auto v = Read<uintptr_t>(m, addr);
    if (!v || !PlausibleObject(*v)) return std::nullopt;
    return v;
}

enum class StringMode { None, InlineObject, PointerToObject, PointerToCString };

struct StringRead {
    std::string value;
    StringMode mode = StringMode::None;
};

namespace detail {
inline bool PrintableName(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7f) return false;
    return true;
}

// MSVC std::string layout (x64): { union { char buf[16]; char* ptr; }; size_t size; size_t cap; }.
// ASSUMPTION: Roblox uses this layout. The probe mode confirms it on the real build.
inline std::optional<std::string> MsvcString(const IMemory& m, uintptr_t obj) {
    auto size = Read<uint64_t>(m, obj + 0x10);
    auto cap = Read<uint64_t>(m, obj + 0x18);
    if (!size || !cap || *size == 0 || *size > 256 || *cap < *size || *cap > (1u << 24)) return std::nullopt;
    uintptr_t data = obj;
    if (*cap >= 16) {
        auto p = Read<uintptr_t>(m, obj);
        if (!p || !PlausibleAddress(*p)) return std::nullopt;
        data = *p;
    }
    std::string s(static_cast<size_t>(*size), '\0');
    if (!m.ReadRaw(data, s.data(), s.size())) return std::nullopt;
    if (!PrintableName(s)) return std::nullopt;
    return s;
}

inline std::optional<std::string> CString(const IMemory& m, uintptr_t addr) {
    char buf[65]{};
    if (!PlausibleAddress(addr) || !m.ReadRaw(addr, buf, 64)) return std::nullopt;
    size_t n = ::strnlen(buf, 64);
    if (n == 0 || n == 64) return std::nullopt;
    std::string s(buf, n);
    if (!PrintableName(s)) return std::nullopt;
    return s;
}
}  // namespace detail

// The dump says where a string field is, not how it is stored. Try the three common
// shapes in order and only accept a result that validates as a plausible name.
inline StringRead ReadStringFlexible(const IMemory& m, uintptr_t addr) {
    if (auto s = detail::MsvcString(m, addr)) return {*s, StringMode::InlineObject};
    if (auto p = Read<uintptr_t>(m, addr); p && PlausibleAddress(*p)) {
        if (auto s = detail::MsvcString(m, *p)) return {*s, StringMode::PointerToObject};
        if (auto s = detail::CString(m, *p)) return {*s, StringMode::PointerToCString};
    }
    return {};
}
