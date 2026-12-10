// Shared by the fuzz targets (#1099): each target is one
// LLVMFuzzerTestOneInput, linked with libFuzzer (clang) or with
// fuzz_main.cpp (any compiler: replays files, or mutates a corpus).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <fcntl.h>
#include <unistd.h>

namespace fuzz45 {

// The input as a file, for the targets that run a tool's main (it reads
// files by name): one file per process, under TMPDIR, with the extension
// the tool chooses the kind by
inline std::string writeInput(const uint8_t* data, size_t size, const std::string& ext) {
    const char* t = getenv("TMPDIR");
    std::string path = std::string(t && *t ? t : "/tmp") + "/fuzz45_" + std::to_string(getpid()) + ext;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return path;
    if (size) fwrite(data, 1, size, f);
    fclose(f);
    return path;
}

// std::cout / std::cerr discarded while a tool runs (its output is not what
// is checked: that it returns, and what the sanitizers say)
// (and the standard output's descriptor, for a tool that printf()s; the
// standard error stays, where the sanitizers report)
struct Quiet {
    std::ostringstream sink;
    std::streambuf* out;
    std::streambuf* err;
    int savedFd;
    Quiet() : out(std::cout.rdbuf(sink.rdbuf())), err(std::cerr.rdbuf(sink.rdbuf())) {
        fflush(stdout);
        savedFd = dup(1);
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) { dup2(null, 1); close(null); }
    }
    ~Quiet() {
        fflush(stdout);
        if (savedFd >= 0) { dup2(savedFd, 1); close(savedFd); }
        std::cout.rdbuf(out);
        std::cerr.rdbuf(err);
    }
};

// a tool's main, with these arguments and the input's file last
template <typename Main>
inline int runTool(Main m, const char* tool, std::vector<std::string> args, const std::string& file) {
    std::vector<std::string> all{tool};
    all.insert(all.end(), args.begin(), args.end());
    all.push_back(file);
    std::vector<char*> argv;
    for (auto& a : all) argv.push_back(&a[0]);
    argv.push_back(nullptr);
    Quiet q;
    return m((int)all.size(), argv.data());
}

}  // namespace fuzz45
