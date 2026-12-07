#pragma once
// ln45's link-time code generation (#1051, doc/architecture/link-time-codegen.md):
// an object with an IR record (cc45 -flto, OPT_IR) of this toolchain build has
// its code generated again from the IR and assembled as ca45 -c assembles it.
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace lto {

struct Stats {
    int regenerated = 0;                // objects whose code was generated again
    std::vector<std::string> otherBuild;   // objects whose record another build wrote (linked as compiled)
};

enum class Outcome { NO_RECORD, REGENERATED, OTHER_BUILD, FAILED };

// data: an object's bytes. REGENERATED: data is now the object of the code
// generated again; NO_RECORD / OTHER_BUILD: data unchanged; FAILED: why, in diag
Outcome regenerate(const std::string& name, std::vector<uint8_t>& data, std::ostream& diag);

}  // namespace lto
