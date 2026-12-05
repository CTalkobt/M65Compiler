#pragma once

#include <string>
#include <vector>
#include <map>
#include <set>
#include <iosfwd>
#include <stdexcept>

// An error at a line of a source (the file the line is in: an #include's):
// what() is "file:line: error: message"
struct PreprocessError : std::runtime_error {
    std::string file;
    int line;
    std::string message;
    PreprocessError(const std::string& f, int l, const std::string& m)
        : std::runtime_error(f + ":" + std::to_string(l) + ": error: " + m), file(f), line(l), message(m) {}
};

class Preprocessor {
public:
    Preprocessor(bool isCompiler = false);
    
    // Process the source code.
    // symbols: initial set of defined symbols (e.g. from -D flags)
    // includePaths: directories to search for #include files
    // currentFile: path to the file being processed (used for relative includes)
    std::string process(const std::string& source, 
                        const std::map<std::string, std::string>& initialSymbols,
                        const std::vector<std::string>& includePaths,
                        const std::string& currentFile);

private:
    bool isCompiler;
    
    struct Macro {
        bool isFunctionLike = false;
        bool isVariadic = false;
        std::vector<std::string> params;
        std::string body;
        // where it was defined: a file and line, "<command line>" (-D) or
        // "" (predefined)
        std::string defFile;
        int defLine = 0;
    };
    // #define name: a different redefinition is diagnosed (C11 6.10.3p2)
    void defineMacro(const std::string& name, Macro m, const std::string& file, int line);
    static bool sameDefinition(const Macro& a, const Macro& b);
    std::map<std::string, Macro> macros;
    // #pragma push_macro("X") / pop_macro("X"): saved definitions (absent = not defined)
    std::map<std::string, std::vector<std::pair<bool, Macro>>> pushedMacros_;
    
    std::vector<std::string> includePaths;
    std::set<std::string> includedFiles; // To prevent infinite recursion
public:
    // every file read: #include's and #embed's, in order (-MD's dependency file)
    std::vector<std::string> dependencies;
private:
    std::set<std::string> dependencySet_;
    void noteDependency(const std::string& path) {
        if (dependencySet_.insert(path).second) dependencies.push_back(path);
    }
    std::set<std::string> onceFiles;     // To support #includeonce
    std::string preprocDate;
    std::string preprocTime;
    
    struct State {
        bool active = true;
        bool hasSeenTrueBranch = false;
        bool inElse = false;
    };
    std::vector<State> stateStack;

public:
    // #pragma cc45 lint(ignore | restore, id): where each was met (cl45)
    struct LintPragma { std::string file; int line; std::string id; bool restore; };
    std::vector<LintPragma> lintPragmas;
private:
    std::vector<std::string> pendingPragmas_; // collected by expandMacros from _Pragma()
    int includeDepth_ = 0;          // current #include nesting level
    std::string currentFile_;       // current file being processed (for __has_include path resolution)

    std::string processInternal(const std::string& source, const std::string& currentFile, int depth);
    void handlePragma(std::istream& ss, std::ostream& output, const std::string& currentFile);
    std::string sectionDirective(const std::string& args);   // #pragma section(...) -> .cc45_section
    std::string netFramesAsm(const std::string& kind, const std::string& args);  // #pragma cc45 net_frames...
    std::string netSocketsAsm(const std::string& args);  // #pragma cc45 net_sockets(n, buf)
    int pragmaLine_ = 0;                                     // the #pragma's line (its messages)
    bool isConditionTrue();
    long evaluateExpression(const std::string& expr);
    std::string expandMacros(const std::string& line);
    // Macro expansion on tokens (C11 6.10.3): each token's hide set holds
    // the macros it came from, which do not expand it again; arguments are
    // expanded on their own before substitution (not next to # or ##)
    struct PPTok {
        std::string ws;        // the white space before it
        std::string text;
        char kind = 'p';       // 'i' identifier, 'n' pp-number, 's' string/char, 'p' punctuator, 'm' placemarker
        std::set<std::string> hide;
        bool expanded = false; // came from a replacement (spacing kept apart on output)
    };
    static std::vector<PPTok> lexPP(const std::string& text);
    std::vector<PPTok> expandPP(std::vector<PPTok> in, int depth = 0);
    std::vector<PPTok> substPP(const std::vector<PPTok>& body, const Macro& m,
                               const std::vector<std::vector<PPTok>>& args, const std::vector<PPTok>& va,
                               bool haveVa, const std::set<std::string>& hs, int depth);
    static std::string renderPP(const std::vector<PPTok>& toks);
    // __LINE__ / __FILE__ for the line being expanded (0 / "": left to the caller)
    int expandLine_ = 0;
    std::string expandFile_;
    // a call of a function-like macro whose ')' is not on this line
    bool hasOpenMacroCall(const std::string& line) const;
    std::string stripComments(const std::string& line, bool& inBlockComment);
    std::string getDirectory(const std::string& filePath);
    std::string findIncludeFile(const std::string& fileName, const std::string& currentDir);
    // #embed (C23 6.10.4) and #include binary [char|word|long]: a file's bytes
    // as a list of integer constants
    struct EmbedSpec {
        std::string file;                  // the name as written (without "" / <>)
        long limit = -1;                   // limit(N): at most N bytes (-1: all)
        long offset = 0;                   // cc45::offset(N): skip N bytes first
        bool hasPrefix = false, hasSuffix = false, hasIfEmpty = false;
        std::string prefix, suffix, ifEmpty;
    };
    // the operands of #embed / __has_embed: "file" or <file>, then parameters;
    // false with err set for a malformed one (unknown is false, err empty)
    bool parseEmbed(const std::string& text, EmbedSpec& spec, std::string& err);
    // the bytes the spec selects; false when the file is not found
    bool readEmbed(const EmbedSpec& spec, std::vector<unsigned char>& bytes, std::string& path);
    // bytes as "0x01, 0x02, ..." lines, width 1, 2 or 4 bytes a value (little-endian)
    static std::string embedList(const std::vector<unsigned char>& bytes, int width);
    std::string trim(const std::string& s);
};
