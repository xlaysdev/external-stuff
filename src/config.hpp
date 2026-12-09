#pragma once
// Minimal "key=value" settings file next to the exe. Pure file I/O, no game/Windows API involved
// beyond fstream, so parsing is isolated from everything that touches the process.
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>

namespace config {

inline std::unordered_map<std::string, std::string> Load(const std::string& path) {
    std::unordered_map<std::string, std::string> kv;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return kv;
}

inline float GetFloat(const std::unordered_map<std::string, std::string>& kv, const std::string& key, float def) {
    auto it = kv.find(key);
    if (it == kv.end()) return def;
    try { return std::stof(it->second); } catch (...) { return def; }
}

inline bool GetBool(const std::unordered_map<std::string, std::string>& kv, const std::string& key, bool def) {
    auto it = kv.find(key);
    return it == kv.end() ? def : (it->second == "1");
}

inline std::string GetString(const std::unordered_map<std::string, std::string>& kv, const std::string& key,
                             const std::string& def) {
    auto it = kv.find(key);
    return it == kv.end() ? def : it->second;
}

// Returns false (and leaves the previous file untouched) if the path can't be opened for writing.
inline bool Save(const std::string& path, const std::unordered_map<std::string, std::string>& kv) {
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    for (auto& [k, v] : kv) f << k << '=' << v << '\n';
    return static_cast<bool>(f);
}

}  // namespace config
