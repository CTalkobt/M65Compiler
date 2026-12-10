// Fuzz target (#1099): objdump45 as a whole on an object, archive, PRG,
// overlay description or binary: the first byte chooses the kind and the
// options, the rest is the file
#define main objdump45_main
#include "../../../main/objdump45_main.cpp"
#undef main
#include "fuzz_common.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    static const struct { const char* ext; std::vector<std::string> args; } kinds[] = {
        {".o45", {"-a"}},          {".o45", {"--ir"}},       {".o45", {"--json"}},
        {".lib", {"-a"}},          {".prg", {"-a"}},         {".prg", {"--source"}},
        {".prg", {"-bas", "-x"}},  {".ovd", {"-a"}},         {".bin", {"-d", "-b", "$2000"}},
        {".o45", {"-d", "--cycles"}},
    };
    const auto& k = kinds[data[0] % (sizeof kinds / sizeof kinds[0])];
    std::string path = fuzz45::writeInput(data + 1, size - 1, k.ext);
    fuzz45::runTool(objdump45_main, "objdump45", k.args, path);
    unlink(path.c_str());
    return 0;
}
