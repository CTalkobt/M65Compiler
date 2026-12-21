#include "BasicPreprocessor.hpp"
#include <sstream>
#include <iostream>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <ctime>
#include <cstring>
#include <stdexcept>

namespace fs = std::filesystem;

BasicPreprocessor::BasicPreprocessor(const std::string& base)
    : basePath(base) {
    addIncludePath(".");
    addIncludePath(base);
}

void BasicPreprocessor::addIncludePath(const std::string& path) {
    includePaths.push_back(path);
}

void BasicPreprocessor::predefine(const std::string& name, const std::string& value) {
    MacroDefinition m;
    m.name = name;
    m.value = value;
    m.isParameterized = false;
    predefined[name] = m;
}

std::string BasicPreprocessor::preprocess(const std::string& source, const std::string& filename) {
    includedFiles.clear();
    macros = predefined;
    conditionalStack.clear();
    processedIncludes.clear();
    lineOrigins.clear();
    currentFile = filename;
    currentLine = 0;

    std::string dir = basePath;
    if (filename != "<stdin>") {
        dir = fs::path(filename).parent_path().string();
        if (dir.empty()) dir = basePath;
    }

    return preprocessInternal(source, dir, 0, filename);
}

std::string BasicPreprocessor::preprocessInternal(const std::string& source, const std::string& baseDir, int depth,
                                                  const std::string& file) {
    if (depth > 100) {
        throw std::runtime_error("Preprocessor: Maximum include depth exceeded (circular includes?)");
    }

    std::istringstream iss(source);
    std::string line;
    std::ostringstream result;
    int lineNum = 0;

    while (std::getline(iss, line)) {
        lineNum++;
        currentLine = lineNum;  // Track for __LINE__ macro

        // Remove leading/trailing whitespace
        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos) {
            // Empty line
            if (isConditionalActive()) {
                result << "\n";
                lineOrigins.push_back({file, lineNum});
            }
            continue;
        }

        std::string trimmedLine = line.substr(start);

        // Check for preprocessor directives
        if (trimmedLine[0] == '#') {
            std::istringstream directive(trimmedLine.substr(1));
            std::string cmd;
            directive >> cmd;

            if (cmd == "include") {
                if (!isConditionalActive()) continue;

                std::string filename;
                char quote;
                directive >> quote >> filename;

                // Remove closing quote
                if (!filename.empty() && filename.back() == quote) {
                    filename.pop_back();
                }

                std::string includeFile = findIncludeFile(filename, baseDir);
                if (includeFile.empty()) {
                    throw std::runtime_error("Preprocessor: Cannot find include file: " + filename);
                }

                if (processedIncludes.count(includeFile) == 0) {
                    processedIncludes.insert(includeFile);
                    includedFiles.push_back(includeFile);

                    std::string fileContents = readFile(includeFile);
                    std::string dir = fs::path(includeFile).parent_path().string();
                    if (dir.empty()) dir = baseDir;

                    std::string processed = preprocessInternal(fileContents, dir, depth + 1, includeFile);
                    result << processed;
                    if (!processed.empty() && processed.back() != '\n') {
                        result << "\n";
                    }
                    currentLine = lineNum;
                }
            } else if (cmd == "define") {
                if (!isConditionalActive()) continue;

                std::string name;
                directive >> name;

                std::string value;
                std::getline(directive, value);

                // Trim leading space
                if (!value.empty() && value[0] == ' ') {
                    value = value.substr(1);
                }

                MacroDefinition macro;
                macro.name = name;
                macro.value = value;
                macro.isParameterized = false;

                macros[name] = macro;
            } else if (cmd == "ifdef") {
                std::string symbol;
                directive >> symbol;

                ConditionalState state;
                state.active = macros.count(symbol) > 0;
                state.hasElse = false;
                state.hasSeenTrue = state.active;

                if (!conditionalStack.empty() && !isConditionalActive()) {
                    state.active = false;
                }

                conditionalStack.push_back(state);
            } else if (cmd == "ifndef") {
                std::string symbol;
                directive >> symbol;

                ConditionalState state;
                state.active = macros.count(symbol) == 0;
                state.hasElse = false;
                state.hasSeenTrue = state.active;

                if (!conditionalStack.empty() && !isConditionalActive()) {
                    state.active = false;
                }

                conditionalStack.push_back(state);
            } else if (cmd == "else") {
                if (conditionalStack.empty()) {
                    throw std::runtime_error("Preprocessor: #else without #ifdef/#ifndef");
                }

                ConditionalState& state = conditionalStack.back();
                if (state.hasElse) {
                    throw std::runtime_error("Preprocessor: Multiple #else/#elif for same #ifdef");
                }

                state.hasElse = true;
                bool parentActive = conditionalStack.size() == 1 ||
                    std::all_of(conditionalStack.begin(), conditionalStack.end() - 1,
                        [](const ConditionalState& s) { return s.active; });

                state.active = parentActive && !state.hasSeenTrue;
            } else if (cmd == "elif") {
                if (conditionalStack.empty()) {
                    throw std::runtime_error("Preprocessor: #elif without #ifdef/#ifndef");
                }

                ConditionalState& state = conditionalStack.back();
                if (state.hasElse) {
                    throw std::runtime_error("Preprocessor: #elif after #else");
                }

                // Evaluate the condition for #elif
                std::string symbol;
                directive >> symbol;

                bool parentActive = conditionalStack.size() == 1 ||
                    std::all_of(conditionalStack.begin(), conditionalStack.end() - 1,
                        [](const ConditionalState& s) { return s.active; });

                bool conditionTrue = macros.count(symbol) > 0;

                // Activate this elif block if parent is active, previous condition was false,
                // and this condition is true
                state.active = parentActive && !state.hasSeenTrue && conditionTrue;

                if (conditionTrue) {
                    state.hasSeenTrue = true;
                }
            } else if (cmd == "endif") {
                if (conditionalStack.empty()) {
                    throw std::runtime_error("Preprocessor: #endif without #ifdef/#ifndef");
                }

                conditionalStack.pop_back();
            } else if (cmd == "pragma") {
                // #pragma lines go on to the compiler (#pragma encoding ...)
                if (isConditionalActive()) {
                    result << trimmedLine << "\n";
                    lineOrigins.push_back({file, lineNum});
                }
            } else if (cmd == "undef") {
                if (!isConditionalActive()) continue;

                std::string symbol;
                directive >> symbol;
                macros.erase(symbol);
            }

            // Don't output directive lines
            continue;
        }

        if (isConditionalActive()) {
            // Expand macros and output line
            std::string expanded = expandMacros(trimmedLine);
            result << expanded << "\n";
            // (a macro value holding a newline makes more output lines)
            size_t n = 1 + std::count(expanded.begin(), expanded.end(), '\n');
            for (size_t k = 0; k < n; k++) lineOrigins.push_back({file, lineNum});
        }
    }

    if (!conditionalStack.empty()) {
        throw std::runtime_error("Preprocessor: Unclosed #ifdef/#ifndef");
    }

    return result.str();
}

std::string BasicPreprocessor::expandMacros(const std::string& line) {
    std::string result = line;

    // First expand predefined macros (these have priority)
    result = expandPredefinedMacros(result);

    // Then expand user-defined macros
    for (const auto& [name, macro] : macros) {
        // Simple text substitution (not handling parameterized macros yet)
        size_t pos = 0;
        while ((pos = result.find(name, pos)) != std::string::npos) {
            // Whole identifiers only: a letter, digit or '_' on either side
            // makes it another name (GET_IMPORT in GET_IMPORT_PREP, #582)
            auto ident = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
            bool validBefore = (pos == 0 || !ident(result[pos - 1]));
            bool validAfter = (pos + name.length() >= result.length() ||
                             !ident(result[pos + name.length()]));

            if (validBefore && validAfter) {
                result.replace(pos, name.length(), macro.value);
                pos += macro.value.length();
            } else {
                pos++;
            }
        }
    }

    return result;
}

std::string BasicPreprocessor::findIncludeFile(const std::string& filename, const std::string& currentDir) {
    // First try relative to current directory
    std::string fullPath = (fs::path(currentDir) / filename).string();
    if (fs::exists(fullPath)) {
        return fullPath;
    }

    // Then try include paths
    for (const auto& includePath : includePaths) {
        fullPath = (fs::path(includePath) / filename).string();
        if (fs::exists(fullPath)) {
            return fullPath;
        }
    }

    return "";
}

std::string BasicPreprocessor::readFile(const std::string& filename) {
    std::ifstream file(filename);
    if (!file) {
        throw std::runtime_error("Preprocessor: Cannot open file: " + filename);
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

bool BasicPreprocessor::isConditionalActive() const {
    if (conditionalStack.empty()) {
        return true;
    }

    for (const auto& state : conditionalStack) {
        if (!state.active) {
            return false;
        }
    }

    return true;
}

std::string BasicPreprocessor::expandPredefinedMacros(const std::string& line) {
    std::string result = line;

    // __FILE__ - current filename
    size_t pos = 0;
    while ((pos = result.find("__FILE__", pos)) != std::string::npos) {
        bool validBefore = (pos == 0 || (!std::isalnum(result[pos - 1]) && result[pos - 1] != '_'));
        bool validAfter = (pos + 8 >= result.length() || (!std::isalnum(result[pos + 8]) && result[pos + 8] != '_'));

        if (validBefore && validAfter) {
            std::string fileValue = "\"" + currentFile + "\"";
            result.replace(pos, 8, fileValue);
            pos += fileValue.length();
        } else {
            pos++;
        }
    }

    // __LINE__ - current line number
    pos = 0;
    while ((pos = result.find("__LINE__", pos)) != std::string::npos) {
        bool validBefore = (pos == 0 || (!std::isalnum(result[pos - 1]) && result[pos - 1] != '_'));
        bool validAfter = (pos + 8 >= result.length() || (!std::isalnum(result[pos + 8]) && result[pos + 8] != '_'));

        if (validBefore && validAfter) {
            std::string lineValue = std::to_string(currentLine);
            result.replace(pos, 8, lineValue);
            pos += lineValue.length();
        } else {
            pos++;
        }
    }

    // __DATE__ - current date (YYYY-MM-DD format)
    pos = 0;
    std::string dateValue = getCurrentDate();
    while ((pos = result.find("__DATE__", pos)) != std::string::npos) {
        bool validBefore = (pos == 0 || (!std::isalnum(result[pos - 1]) && result[pos - 1] != '_'));
        bool validAfter = (pos + 8 >= result.length() || (!std::isalnum(result[pos + 8]) && result[pos + 8] != '_'));

        if (validBefore && validAfter) {
            std::string value = "\"" + dateValue + "\"";
            result.replace(pos, 8, value);
            pos += value.length();
        } else {
            pos++;
        }
    }

    // __TIME__ - current time (HH:MM:SS format)
    pos = 0;
    std::string timeValue = getCurrentTime();
    while ((pos = result.find("__TIME__", pos)) != std::string::npos) {
        bool validBefore = (pos == 0 || (!std::isalnum(result[pos - 1]) && result[pos - 1] != '_'));
        bool validAfter = (pos + 8 >= result.length() || (!std::isalnum(result[pos + 8]) && result[pos + 8] != '_'));

        if (validBefore && validAfter) {
            std::string value = "\"" + timeValue + "\"";
            result.replace(pos, 8, value);
            pos += value.length();
        } else {
            pos++;
        }
    }

    return result;
}

std::string BasicPreprocessor::getCurrentDate() const {
    // Get current date in YYYY-MM-DD format
    // Using system time - in production this would be more robust
    time_t now = std::time(nullptr);
    struct tm* timeinfo = std::localtime(&now);

    char buffer[11];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", timeinfo);
    return std::string(buffer);
}

std::string BasicPreprocessor::getCurrentTime() const {
    // Get current time in HH:MM:SS format
    time_t now = std::time(nullptr);
    struct tm* timeinfo = std::localtime(&now);

    char buffer[9];
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", timeinfo);
    return std::string(buffer);
}
