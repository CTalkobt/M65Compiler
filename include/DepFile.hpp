// DepFile.hpp — make dependency files (-MD) for cc45, cp45 and ca45
//
// GCC's form: "target: source dep ...", then an empty rule for each
// dependency (as -MP), so that a header that is deleted or renamed does not
// stop make ("No rule to make target"). Spaces in names are escaped.
#pragma once
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace depfile {

inline std::string escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == ' ' || c == '#') out += '\\';
        if (c == '$') out += '$';
        out += c;
    }
    return out;
}

// path with its extension replaced by ".d" (or ".d" added)
inline std::string defaultPath(const std::string& path) {
    size_t slash = path.find_last_of('/');
    size_t dot = path.rfind('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) return path.substr(0, dot) + ".d";
    return path + ".d";
}

// writes "target: deps..." and an empty rule for each dependency after the
// first (the source); false (err set) when the file cannot be written
inline bool write(const std::string& file, const std::string& target, const std::vector<std::string>& deps,
                  std::string& err) {
    std::ofstream out(file);
    if (!out) {
        err = "cannot write the dependency file " + file;
        return false;
    }
    std::vector<std::string> list;
    std::set<std::string> seen;
    for (const auto& d : deps)
        if (!d.empty() && seen.insert(d).second) list.push_back(d);
    out << escape(target) << ":";
    for (const auto& d : list) out << " \\\n  " << escape(d);
    out << "\n";
    for (size_t i = 1; i < list.size(); i++) out << "\n" << escape(list[i]) << ":\n";
    return (bool)out;
}

}  // namespace depfile
