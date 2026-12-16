#include "Config.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>

namespace hz {
static std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool Config::load(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line, section;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        size_t comment = value.find_first_of("#;");
        if (comment != std::string::npos) value = trim(value.substr(0, comment));
        m_values[section.empty() ? key : section + "." + key] = value;
    }
    return true;
}

bool Config::save(const std::string& path) const {
    std::map<std::string, std::map<std::string, std::string>> sections;
    for (auto& [k, v] : m_values) {
        size_t dot = k.find('.');
        if (dot == std::string::npos) sections[""][k] = v;
        else sections[k.substr(0, dot)][k.substr(dot + 1)] = v;
    }
    std::ofstream f(path);
    if (!f) return false;
    for (auto& [sec, kv] : sections) {
        if (!sec.empty()) f << "[" << sec << "]\n";
        for (auto& [k, v] : kv) f << k << " = " << v << "\n";
        f << "\n";
    }
    return true;
}

bool Config::updateFile(const std::string& path, const std::vector<std::pair<std::string, std::string>>& values) {
    std::vector<std::string> lines;
    {
        std::ifstream in(path);
        std::string l;
        while (std::getline(in, l)) {
            if (!l.empty() && l.back() == '\r') l.pop_back();
            lines.push_back(l);
        }
    }
    std::map<std::string, std::string> pending(values.begin(), values.end());
    std::map<std::string, size_t> sectionEnd;  // ultima linea no vacia de cada seccion
    std::string section;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string t = trim(lines[i]);
        if (t.empty()) continue;
        if (t.front() == '[' && t.back() == ']') {
            section = trim(t.substr(1, t.size() - 2));
            sectionEnd[section] = i;
            continue;
        }
        sectionEnd[section] = i;
        if (t[0] == '#' || t[0] == ';') continue;
        const size_t eq = lines[i].find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(lines[i].substr(0, eq));
        const std::string full = section.empty() ? key : section + "." + key;
        auto it = pending.find(full);
        if (it == pending.end()) continue;
        // conserva el comentario al final de la linea
        std::string rest = lines[i].substr(eq + 1);
        const size_t c = rest.find_first_of("#;");
        std::string comment;
        if (c != std::string::npos) {
            const size_t ws = rest.find_last_not_of(" \t", c == 0 ? 0 : c - 1);
            const size_t pad = ws == std::string::npos ? 1 : std::max<size_t>(1, c - ws - 1);
            comment = std::string(pad, ' ') + rest.substr(c);
        }
        lines[i] = lines[i].substr(0, eq + 1) + " " + it->second + comment;
        pending.erase(it);
    }
    // claves nuevas: al final de su seccion (de abajo arriba para no mover los indices)
    std::map<std::string, std::vector<std::string>> bySection;
    for (auto& [k, v] : pending) {
        const size_t dot = k.find('.');
        bySection[dot == std::string::npos ? "" : k.substr(0, dot)].push_back(
            (dot == std::string::npos ? k : k.substr(dot + 1)) + " = " + v);
    }
    std::vector<std::pair<size_t, std::vector<std::string>>> inserts;
    for (auto& [sec, ls] : bySection) {
        auto it = sectionEnd.find(sec);
        if (it != sectionEnd.end()) {
            inserts.push_back({it->second + 1, ls});
        } else {
            if (!lines.empty() && !trim(lines.back()).empty()) lines.push_back("");
            if (!sec.empty()) lines.push_back("[" + sec + "]");
            lines.insert(lines.end(), ls.begin(), ls.end());
        }
    }
    std::sort(inserts.begin(), inserts.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (auto& [at, ls] : inserts) lines.insert(lines.begin() + std::ptrdiff_t(at), ls.begin(), ls.end());
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    for (const std::string& l : lines) out << l << "\n";
    return bool(out);
}

std::string Config::getString(const std::string& key, const std::string& def) const {
    auto it = m_values.find(key);
    return it == m_values.end() ? def : it->second;
}
int Config::getInt(const std::string& key, int def) const {
    auto it = m_values.find(key);
    if (it == m_values.end()) return def;
    try { return std::stoi(it->second); } catch (...) { return def; }
}
float Config::getFloat(const std::string& key, float def) const {
    auto it = m_values.find(key);
    if (it == m_values.end()) return def;
    try { return std::stof(it->second); } catch (...) { return def; }
}
bool Config::getBool(const std::string& key, bool def) const {
    auto it = m_values.find(key);
    if (it == m_values.end()) return def;
    std::string v = it->second;
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return v == "1" || v == "true" || v == "yes" || v == "on" || v == "si";
}
} // namespace hz
