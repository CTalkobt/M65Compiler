// The IR record of each .o45 given (o45DecodeIr of its OPT_IR payloads),
// written to DIR/<name>.ir: fuzz_ir's seed corpus (#1099)
#include "O45Reader.hpp"
#include "O45Types.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: fuzz_seed_ir DIR FILE.o45...\n"); return 2; }
    int n = 0;
    for (int i = 2; i < argc; i++) {
        std::ifstream in(argv[i], std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        O45File obj;
        std::string err;
        if (!O45Reader::read(data, obj, err)) continue;
        std::vector<std::vector<uint8_t>> ir;
        for (const auto& o : obj.options)
            if (o.type == OPT_IR) ir.push_back(o.data);
        std::vector<uint8_t> rec = o45DecodeIr(ir);
        if (rec.empty()) continue;
        std::string base = argv[i];
        base = base.substr(base.find_last_of('/') + 1);
        std::ofstream out(std::string(argv[1]) + "/" + base + ".ir", std::ios::binary);
        out.write((const char*)rec.data(), (std::streamsize)rec.size());
        n++;
    }
    printf("fuzz_seed_ir: %d records\n", n);
    return 0;
}
