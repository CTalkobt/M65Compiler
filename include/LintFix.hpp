#pragma once
// A lint finding's fix (#1218): the edits that would satisfy its rule, for
// an editor's quick fix (al45 / cl45 --format=json "fix", SARIF "fixes", the
// language server's code actions). Lines and columns are 1-based, as the
// finding's; the end is exclusive. No edits: no fix.

#include <string>
#include <vector>

namespace lint {

struct Edit {
    int line = 0, col = 0, endLine = 0, endCol = 0;   // [line:col, endLine:endCol)
    std::string text;                                   // what replaces the range ("" deletes it)
};

struct Fix {
    std::string description;   // what it does, as an editor's menu shows it ("Remove the load")
    std::vector<Edit> edits;   // within the finding's file, not overlapping
    bool empty() const { return edits.empty(); }
};

// a hint at the fix of a finding from where the text is not known (cc45's
// IRBuilder): CLint makes the edits from the source text (#1218)
struct FixHint {
    enum Kind { None, Cast, Signed } kind = None;
    std::string type;          // Cast: the type to cast the value to
    std::string name;          // Signed: the parameter's name (checked at the position)
    std::string file;          // where: the assignment or declaration (Cast), the parameter's name (Signed)
    int line = 0, col = 0;
};

}  // namespace lint
