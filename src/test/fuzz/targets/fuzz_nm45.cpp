// Fuzz target (#1099): nm45 as a whole on an object, archive or overlay
// description: the first byte chooses the kind and the options, the rest is
// the file
#define main nm45_main
#include "../../../main/nm45_main.cpp"
#undef main
#include "fuzz_common.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    static const struct { const char* ext; std::vector<std::string> args; } kinds[] = {
        {".o45", {"-a", "-x", "-S"}}, {".o45", {"--ir"}}, {".lib", {"-a"}}, {".ovd", {"-a"}},
    };
    const auto& k = kinds[data[0] % (sizeof kinds / sizeof kinds[0])];
    std::string path = fuzz45::writeInput(data + 1, size - 1, k.ext);
    fuzz45::runTool(nm45_main, "nm45", k.args, path);
    unlink(path.c_str());
    return 0;
}
