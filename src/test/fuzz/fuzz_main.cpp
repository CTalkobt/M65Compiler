// The driver for the fuzz targets without libFuzzer (#1099): any compiler,
// with or without the sanitizers. Linked with one target
// (LLVMFuzzerTestOneInput, src/test/fuzz/targets/).
//
//   fuzz_X FILE|DIR...            each file once (make test's replay of the
//                                 regression files): exit 1 on a crash
//   fuzz_X -seconds=S [-runs=N] [-seed=N] [-out=DIR] [-timeout=T] FILE|DIR...
//                                 mutated copies of the files (the corpus)
//                                 for S seconds or N runs; an input that
//                                 crashes, throws or takes over T seconds
//                                 is written to DIR (crash-* / timeout-*)
//
// A blind mutator (no coverage feedback): libFuzzer's is better when clang
// is there (make fuzz uses it then); this one finds what a damaged file
// reaches and replays what either found.
#include <algorithm>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <exception>
#include <fcntl.h>
#include <random>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);
extern "C" void __sanitizer_set_death_callback(void (*)(void)) __attribute__((weak));

// ASan: a huge allocation gives null (std::bad_alloc), not a report: the
// readers take counts from the file and must refuse them, not crash
extern "C" __attribute__((visibility("default"), used)) const char* __asan_default_options() {
    return "detect_leaks=0:allocator_may_return_null=1:max_allocation_size_mb=1024";
}

namespace {

std::vector<uint8_t> g_input;      // the input being run
std::string g_out = ".";
std::string g_name = "?";          // where it came from (replay)
unsigned long g_run = 0;
bool g_replay = false;             // inputs from files: nothing to save

void save(const char* kind) {
    if (g_replay) {
        char msg[4200];
        int n = snprintf(msg, sizeof msg, "fuzz: %s on %s\n", kind, g_name.c_str());
        if (n > 0) { ssize_t w = write(2, msg, (size_t)n); (void)w; }
        return;
    }
    char path[4096];
    snprintf(path, sizeof path, "%s/%s-%lu-%d", g_out.c_str(), kind, g_run, (int)getpid());
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        size_t off = 0;
        while (off < g_input.size()) {
            ssize_t n = write(fd, g_input.data() + off, g_input.size() - off);
            if (n <= 0) break;
            off += (size_t)n;
        }
        close(fd);
    }
    char msg[4400];
    int n = snprintf(msg, sizeof msg, "fuzz: %s on %s: input written to %s\n", kind, g_name.c_str(), path);
    if (n > 0) { ssize_t w = write(2, msg, (size_t)n); (void)w; }
}

void onDeath() { save("crash"); }
void onSignal(int sig) {
    save(sig == SIGALRM ? "timeout" : "crash");
    signal(sig, SIG_DFL);
    if (sig == SIGALRM) _exit(70);
    raise(sig);
}

bool run(unsigned timeout) {
    alarm(timeout);
    try {
        LLVMFuzzerTestOneInput(g_input.data(), g_input.size());
    } catch (const std::exception& e) {
        alarm(0);
        fprintf(stderr, "fuzz: uncaught exception: %s\n", e.what());
        save("crash");
        return false;
    } catch (...) {
        alarm(0);
        fprintf(stderr, "fuzz: uncaught exception\n");
        save("crash");
        return false;
    }
    alarm(0);
    return true;
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

void collect(const std::string& path, std::vector<std::string>& files) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) { files.push_back(path); return; }
    DIR* d = opendir(path.c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (dirent* e = readdir(d))
        if (e->d_name[0] != '.') names.push_back(e->d_name);
    closedir(d);
    std::sort(names.begin(), names.end());
    for (const auto& n : names) collect(path + "/" + n, files);
}

void mutate(std::vector<uint8_t>& v, const std::vector<std::vector<uint8_t>>& corpus, std::mt19937& rng) {
    auto r = [&](size_t n) { return n ? (size_t)(rng() % n) : 0; };
    static const uint8_t interesting8[] = {0, 1, 2, 0x7F, 0x80, 0xFE, 0xFF, 0x10, 0x20, 0x40};
    static const uint32_t interesting32[] = {0, 1, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF,
                                             0x10000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF};
    int count = 1 + (int)r(4);
    for (int k = 0; k < count; k++) {
        switch (r(10)) {
        case 0: if (!v.empty()) v[r(v.size())] ^= (uint8_t)(1u << r(8)); break;
        case 1: if (!v.empty()) v[r(v.size())] = (uint8_t)rng(); break;
        case 2: if (!v.empty()) v[r(v.size())] = interesting8[r(sizeof interesting8)]; break;
        case 3: { size_t at = r(v.size() + 1), n = 1 + r(8);
                  std::vector<uint8_t> ins(n); for (auto& b : ins) b = (uint8_t)rng();
                  v.insert(v.begin() + at, ins.begin(), ins.end()); break; }
        case 4: if (!v.empty()) { size_t at = r(v.size()), n = std::min(v.size() - at, 1 + r(16));
                  v.erase(v.begin() + at, v.begin() + at + n); } break;
        case 5: if (!v.empty()) { size_t at = r(v.size()), n = std::min(v.size() - at, 1 + r(32));
                  std::vector<uint8_t> dup(v.begin() + at, v.begin() + at + n);
                  v.insert(v.begin() + r(v.size() + 1), dup.begin(), dup.end()); } break;
        case 6: { const auto& o = corpus[r(corpus.size())];
                  if (!o.empty() && !v.empty()) { size_t from = r(o.size()), n = std::min(o.size() - from, 1 + r(64));
                      size_t at = r(v.size()); n = std::min(n, v.size() - at);
                      std::copy(o.begin() + from, o.begin() + from + n, v.begin() + at); } break; }
        case 7: if (v.size() >= 2) { size_t at = r(v.size() - 1); uint32_t x = interesting32[r(13)];
                  v[at] = (uint8_t)x; v[at + 1] = (uint8_t)(x >> 8); } break;
        case 8: if (v.size() >= 4) { size_t at = r(v.size() - 3); uint32_t x = interesting32[r(13)];
                  for (int b = 0; b < 4; b++) v[at + b] = (uint8_t)(x >> (8 * b)); } break;
        case 9: if (!v.empty()) v.resize(r(v.size())); break;
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    long seconds = -1, runs = -1;
    unsigned timeout = 10, seed = (unsigned)time(nullptr);
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto val = [&](const char* p) { return a.rfind(p, 0) == 0 ? a.c_str() + strlen(p) : nullptr; };
        if (const char* s = val("-seconds=")) seconds = atol(s);
        else if (const char* s = val("-runs=")) runs = atol(s);
        else if (const char* s = val("-seed=")) seed = (unsigned)strtoul(s, nullptr, 0);
        else if (const char* s = val("-timeout=")) timeout = (unsigned)atoi(s);
        else if (const char* s = val("-out=")) g_out = s;
        else if (a == "-h" || a == "--help") {
            printf("usage: %s [-seconds=S] [-runs=N] [-seed=N] [-out=DIR] [-timeout=T] FILE|DIR...\n", argv[0]);
            return 0;
        } else if (a[0] == '-') { fprintf(stderr, "fuzz: unknown option %s\n", a.c_str()); return 2; }
        else collect(a, files);
    }
    if (__sanitizer_set_death_callback) __sanitizer_set_death_callback(onDeath);
    for (int s : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL, SIGALRM}) signal(s, onSignal);

    std::vector<std::vector<uint8_t>> corpus;
    for (const auto& f : files) {
        corpus.emplace_back();
        if (!readFile(f, corpus.back())) { fprintf(stderr, "fuzz: cannot read %s\n", f.c_str()); return 2; }
    }
    if (seconds < 0 && runs < 0) {   // replay
        g_replay = true;
        for (size_t i = 0; i < files.size(); i++) {
            g_name = files[i];
            g_input = corpus[i];
            g_run++;
            if (!run(timeout)) return 1;
        }
        printf("fuzz: %zu inputs, no crash\n", files.size());
        return 0;
    }
    if (corpus.empty()) corpus.emplace_back();
    mkdir(g_out.c_str(), 0755);
    std::mt19937 rng(seed);
    time_t start = time(nullptr), last = start;
    printf("fuzz: %zu inputs in the corpus, seed %u\n", corpus.size(), seed);
    fflush(stdout);
    g_name = "a mutated input";
    unsigned long crashes = 0;
    while ((runs < 0 || (long)g_run < runs) && (seconds < 0 || time(nullptr) - start < seconds)) {
        g_input = corpus[rng() % corpus.size()];
        mutate(g_input, corpus, rng);
        g_run++;
        if (!run(timeout)) crashes++;
        time_t now = time(nullptr);
        if (now - last >= 10) {
            printf("fuzz: %lu runs, %ld s\n", g_run, (long)(now - start));
            fflush(stdout);
            last = now;
        }
    }
    printf("fuzz: %lu runs, %lu crashes\n", g_run, crashes);
    return crashes ? 1 : 0;
}
