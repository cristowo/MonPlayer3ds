#include "theme.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdlib>

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

Theme::Theme() : name_("default") {}

bool Theme::load(const std::string& name) {
    std::string path = "sdmc:/3ds/MonPlayer3ds/themes/" + name + "/theme.cfg";
    std::ifstream f(path);
    if (!f.is_open()) return false;

    name_ = name;
    values_.clear();

    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));
        if (!key.empty()) values_[key] = val;
    }
    return true;
}

std::string Theme::getString(const std::string& key, const std::string& def) const {
    auto it = values_.find(key);
    return it == values_.end() ? def : it->second;
}

int Theme::getInt(const std::string& key, int def) const {
    auto it = values_.find(key);
    if (it == values_.end()) return def;
    // Sin excepciones (devkitPro compila con -fno-exceptions): usamos
    // strtol y comprobamos que se haya parseado al menos un caracter.
    const char* s = it->second.c_str();
    char* end = nullptr;
    long v = strtol(s, &end, 10);
    if (end == s) return def;   // no habia numero
    return (int)v;
}

float Theme::getFloat(const std::string& key, float def) const {
    auto it = values_.find(key);
    if (it == values_.end()) return def;
    const char* s = it->second.c_str();
    char* end = nullptr;
    float v = strtof(s, &end);
    if (end == s) return def;
    return v;
}

Color Theme::parseColor(const std::string& s, Color def) {
    // Acepta "#RRGGBB" o "#RRGGBBAA"
    std::string t = trim(s);
    if (t.empty() || t[0] != '#') return def;
    auto hex = [](const std::string& h) -> long {
        return strtol(h.c_str(), nullptr, 16);
    };
    if (t.size() == 7) {
        return Color(hex(t.substr(1,2)), hex(t.substr(3,2)), hex(t.substr(5,2)), 255);
    } else if (t.size() == 9) {
        return Color(hex(t.substr(1,2)), hex(t.substr(3,2)),
                     hex(t.substr(5,2)), hex(t.substr(7,2)));
    }
    return def;
}

Color Theme::getColor(const std::string& key, Color def) const {
    auto it = values_.find(key);
    if (it == values_.end()) return def;
    return parseColor(it->second, def);
}
