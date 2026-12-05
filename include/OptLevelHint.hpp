#pragma once
// The level another compiler's -O spelling means here (#1004): cc45 / cl45 and
// basic45 name it in their warning for an -O option they do not know.

#include <algorithm>
#include <cctype>
#include <string>

// rest: what follows "-O" ("space", "z", "fast", ...). withOs: the tool takes
// -Os (cc45, cl45; not basic45). "" when there is nothing to suggest.
inline std::string optLevelSuggestion(std::string rest, bool withOs = true) {
    std::transform(rest.begin(), rest.end(), rest.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (withOs && (rest == "space" || rest == "small" || rest == "smallest" || rest == "z" || rest == "min" ||
                   rest == "sz" || rest == "s2" || rest == "size2" || rest == "compact"))
        return "-Os";
    if (rest == "fast" || rest == "fastest" || rest == "max" || rest == "time" || rest == "perf")
        return "-Ospeed";
    if (rest == "g" || rest == "debug") return "-O1";
    return "";
}
