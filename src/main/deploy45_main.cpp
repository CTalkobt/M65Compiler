// deploy45 — send a program or a disk image to a MEGA65 or an Ultimate 64 (#145)
//
//   deploy45 m65ether  [options] <prog.prg>     etherload (mega65-tools): the MEGA65's Ethernet
//   deploy45 m65serial [options] <prog.prg>     m65 (mega65-tools): the serial monitor, through
//                                               the JTAG adapter's serial port
//   deploy45 m65mount  [options] <image.d81>    mega65_ftp: the image onto the SD card, mounted;
//                                               --virtual: m65 -d serves it from this computer
//   deploy45 u64       [options] <file>         the Ultimate 64's HTTP API (built in): a PRG
//                                               run or loaded, a CRT, a SID, a disk image mounted
//
// The MEGA65 side runs the mega65-tools programs (as C64IDE does): their
// protocols stay theirs. The Ultimate 64 side is an HTTP/1.1 client on POSIX
// sockets. --dry-run prints what would be run or sent.

#include "Logger.hpp"
#include "U64Http.hpp"
#include "Version.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

const char* TOOL = "deploy45";

int fail(const std::string& msg, int code = 1) {
    std::cerr << TOOL << ": " << msg << std::endl;
    return code;
}

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string extOf(const std::string& path) {
    size_t slash = path.find_last_of('/');
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return lower(path.substr(dot + 1));
}

std::string baseName(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

const char* envOr(const char* name, const char* dflt) {
    const char* v = std::getenv(name);
    return v && *v ? v : dflt;
}

std::string shellQuote(const std::string& s) {
    if (!s.empty() && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./:=@%+,") == std::string::npos)
        return s;
    std::string r = "'";
    for (char c : s) {
        if (c == '\'') r += "'\\''";
        else r += c;
    }
    return r + "'";
}

// ---- the mega65-tools programs ---------------------------------------------

// A program: the option's path, else $ENV, else on the PATH, else
// ~/mega65-tools/bin/<name>, ~/mega65-tools/<name>
std::string findTool(const std::string& option, const char* env, const std::string& name) {
    if (!option.empty()) return option;
    if (const char* e = std::getenv(env); e && *e) return e;
    auto exec = [](const std::string& p) { return access(p.c_str(), X_OK) == 0; };
    if (const char* path = std::getenv("PATH")) {
        std::string ps = path;
        size_t from = 0;
        while (from <= ps.size()) {
            size_t to = ps.find(':', from);
            if (to == std::string::npos) to = ps.size();
            std::string dir = ps.substr(from, to - from);
            if (!dir.empty() && exec(dir + "/" + name)) return dir + "/" + name;
            from = to + 1;
        }
    }
    if (const char* home = std::getenv("HOME")) {
        for (const char* sub : {"/mega65-tools/bin/", "/mega65-tools/"}) {
            std::string p = std::string(home) + sub + name;
            if (exec(p)) return p;
        }
    }
    return name;   // (execvp's error names it)
}

std::string commandLine(const std::vector<std::string>& argv) {
    std::string s;
    for (size_t i = 0; i < argv.size(); i++) s += (i ? " " : "") + shellQuote(argv[i]);
    return s;
}

// The tool's process group while run() waits with a time limit: SIGINT and
// SIGTERM to deploy45 are passed on to it (the terminal's Ctrl-C reaches only
// deploy45's own group).
volatile pid_t g_toolGroup = 0;

void forwardSignal(int sig) {
    if (g_toolGroup > 0) kill(-g_toolGroup, sig);
}

// Runs argv (its output to ours); timeoutSec 0: no limit. The exit status, or
// 124 when it timed out, 127 when it could not be started. With a time limit
// the tool runs in a process group of its own, so a timeout stops it and
// everything it started (a wrapper script's children too, #895); Ctrl-C is
// passed on. Without one (m65mount --virtual, which runs until Ctrl-C) it
// stays in deploy45's group, as the terminal expects.
int run(const std::vector<std::string>& argv, int timeoutSec, bool dryRun) {
    if (dryRun) {
        std::cout << commandLine(argv) << std::endl;
        return 0;
    }
    LOG_INFO(TOOL, "running: " << commandLine(argv));
    pid_t pid = fork();
    if (pid < 0) return fail(std::string("fork: ") + std::strerror(errno), 127);
    if (pid == 0) {
        if (timeoutSec > 0) setpgid(0, 0);
        std::vector<char*> av;
        for (auto& a : argv) av.push_back(const_cast<char*>(a.c_str()));
        av.push_back(nullptr);
        execvp(av[0], av.data());
        std::cerr << TOOL << ": cannot run " << argv[0] << ": " << std::strerror(errno)
                  << " (install mega65-tools, or name it with --tool)" << std::endl;
        _exit(127);
    }
    struct sigaction oldInt {}, oldTerm {};
    if (timeoutSec > 0) {
        setpgid(pid, pid);              // (also here: whichever runs first)
        g_toolGroup = pid;
        struct sigaction sa {};
        sa.sa_handler = forwardSignal;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGINT, &sa, &oldInt);
        sigaction(SIGTERM, &sa, &oldTerm);
    }
    auto restore = [&] {
        if (timeoutSec > 0) {
            g_toolGroup = 0;
            sigaction(SIGINT, &oldInt, nullptr);
            sigaction(SIGTERM, &oldTerm, nullptr);
        }
    };
    auto start = std::chrono::steady_clock::now();
    for (;;) {
        int status = 0;
        pid_t r = waitpid(pid, &status, timeoutSec > 0 ? WNOHANG : 0);
        if (r == pid) {
            restore();
            if (WIFEXITED(status)) return WEXITSTATUS(status);
            return 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
        }
        if (r < 0 && errno != EINTR) {
            restore();
            return fail(std::string("waitpid: ") + std::strerror(errno), 127);
        }
        if (timeoutSec > 0 && std::chrono::steady_clock::now() - start > std::chrono::seconds(timeoutSec)) {
            kill(-pid, SIGTERM);            // the tool and what it started
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            kill(-pid, SIGKILL);
            waitpid(pid, &status, 0);
            restore();
            return fail(argv[0] + " did not finish in " + std::to_string(timeoutSec) +
                        " s (is the MEGA65 on and reachable?); --timeout changes the limit", 124);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

// The PRG's mode: $0801 is a C64 program; anything else MEGA65 mode
// (cc45's are $2001). force: "c64", "m65" or "".
bool c64Mode(const std::string& prg, const std::string& force) {
    if (force == "c64") return true;
    if (force == "m65") return false;
    std::ifstream f(prg, std::ios::binary);
    unsigned char b[2] = {0, 0};
    if (!f.read(reinterpret_cast<char*>(b), 2)) return false;
    return (b[0] | (b[1] << 8)) == 0x0801;
}

// An SD card name for an image: 8.3, upper case, letters, digits and _
std::string cardName(const std::string& path) {
    std::string b = baseName(path);
    std::string ext = extOf(b);
    std::string stem = ext.empty() ? b : b.substr(0, b.size() - ext.size() - 1);
    std::string s;
    for (char c : stem) {
        if (std::isalnum((unsigned char)c) || c == '_') s += (char)std::toupper((unsigned char)c);
        if (s.size() == 8) break;
    }
    if (s.empty()) s = "DISK";
    std::string e;
    for (char c : ext) if (std::isalnum((unsigned char)c) && e.size() < 3) e += (char)std::toupper((unsigned char)c);
    return s + "." + (e.empty() ? "D81" : e);
}

// ---- the Ultimate 64's HTTP API --------------------------------------------

// (HttpResult, http(): U64Http.hpp)

// ---- the commands ---------------------------------------------------------

struct Options {
    std::string file;
    std::string host;          // -i
    std::string device;        // -l
    std::string speed;         // -s
    std::string mode;          // c64 / m65 / ""
    std::string tool;          // --tool
    std::string password;      // u64
    std::string drive = "a";   // u64 mount
    std::string name;          // m65mount: the SD card name
    std::string onCard;        // m65mount --on-card NAME
    std::string song;          // u64 sid
    int timeout = -1;
    bool run = true;
    bool reset = true;
    bool dryRun = false;
    bool keepTemp = false;    // u64: leave a PRG's upload in the Ultimate's /Temp
    bool virtualDisk = false;
    bool info = false;
    bool resetOnly = false;
    bool ether = false;        // m65mount --ether
    // u64 memory (#1423): --poke, then --wait-mem, then --peek
    long peekAddr = -1;        // --peek ADDR LEN
    long peekLen = 0;
    long pokeAddr = -1;        // --poke ADDR HEX
    std::string pokeBytes;
    long waitAddr = -1;        // --wait-mem ADDR [!]HEX
    std::string waitBytes;
    bool waitNot = false;      // (!: until the bytes differ)
};

// an address or length: $C0C0, 0xC0C0 or C0C0 (hex) for an address; a
// length decimal unless it has $ / 0x
long parseNum(const std::string& v, bool hexDefault) {
    std::string t = v;
    int base = hexDefault ? 16 : 10;
    if (!t.empty() && t[0] == '$') { t = t.substr(1); base = 16; }
    else if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) { t = t.substr(2); base = 16; }
    if (t.empty()) return -1;
    char* end = nullptr;
    long n = std::strtol(t.c_str(), &end, base);
    return *end ? -1 : n;
}

// hex digits (spaces, '$' and commas ignored) to bytes; false if odd or not hex
bool parseHexBytes(const std::string& v, std::string& out) {
    std::string d;
    for (char c : v) {
        if (c == ' ' || c == ',' || c == '$') continue;
        if (!std::isxdigit((unsigned char)c)) return false;
        d += c;
    }
    if (d.empty() || d.size() % 2) return false;
    out.clear();
    for (size_t i = 0; i < d.size(); i += 2) out += (char)std::strtol(d.substr(i, 2).c_str(), nullptr, 16);
    return true;
}

std::string addr4(long a) {
    char h[8];
    snprintf(h, sizeof h, "$%04lX", a & 0xFFFF);
    return h;
}

std::string hexOf(const std::string& b) {
    std::string s;
    char h[4];
    for (size_t i = 0; i < b.size(); i++) {
        snprintf(h, sizeof h, "%s%02X", i ? " " : "", (unsigned char)b[i]);
        s += h;
    }
    return s;
}

// --poke, --wait-mem, --peek (in that order): the C64's memory over the HTTP API
int u64Memory(const Options& o, const std::string& host, const std::string& password, int timeout) {
    std::string err;
    if (o.pokeAddr >= 0) {
        if (o.dryRun) std::cout << "PUT machine:writemem " << addr4(o.pokeAddr) << " " << hexOf(o.pokeBytes) << std::endl;
        else if (!u64WriteMem(host, password, (unsigned)o.pokeAddr, o.pokeBytes, timeout, TOOL, err))
            return fail("u64: --poke: " + err);
    }
    if (o.waitAddr >= 0) {
        if (o.dryRun) std::cout << "GET machine:readmem " << addr4(o.waitAddr) << " until "
                                << (o.waitNot ? "not " : "") << hexOf(o.waitBytes) << std::endl;
        else {
            // polled every 250 ms; each read's own wait is the smaller of 10 s and what is left
            auto start = std::chrono::steady_clock::now();
            std::string got;
            for (;;) {
                double left = timeout == 0 ? 1e9
                              : timeout - std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                if (left <= 0)
                    return fail("u64: --wait-mem: still " + hexOf(got) + " after " + std::to_string(timeout) + " s", 124);
                int readWait = (int)std::max(1.0, std::min(10.0, left));
                if (u64ReadMem(host, password, (unsigned)o.waitAddr, o.waitBytes.size(), readWait, TOOL, got, err)) {
                    if ((got == o.waitBytes) != o.waitNot) break;
                } else {
                    LOG_INFO(TOOL, "--wait-mem: " << err << " (tried again)");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
        }
    }
    if (o.peekAddr >= 0) {
        if (o.dryRun) { std::cout << "GET machine:readmem " << addr4(o.peekAddr) << " " << o.peekLen << " bytes" << std::endl; return 0; }
        std::string got;
        if (!u64ReadMem(host, password, (unsigned)o.peekAddr, (size_t)o.peekLen, timeout, TOOL, got, err))
            return fail("u64: --peek: " + err);
        std::cout << hexOf(got) << std::endl;
    }
    return 0;
}

int cmdM65Ether(const Options& o) {
    if (o.file.empty()) return fail("m65ether: no program (deploy45 m65ether [options] prog.prg)");
    if (access(o.file.c_str(), R_OK) != 0) return fail("cannot read " + o.file);
    std::vector<std::string> a{findTool(o.tool, "ETHERLOAD", "etherload")};
    std::string host = o.host.empty() ? envOr("M65_HOST", "") : o.host;
    // etherload's -i is the MEGA65's IPv6 link-local address and interface
    // (fe80::...%eth0); an IPv4 address it refuses ("Invalid IP address and
    // interface format"): say so here (#895)
    in_addr v4;
    if (!host.empty() && inet_pton(AF_INET, host.c_str(), &v4) == 1)
        return fail("m65ether: etherload's -i takes the MEGA65's IPv6 address and interface (fe80::...%eth0; "
                    "etherload -D finds it), not an IPv4 address: " + host);
    if (!host.empty()) { a.push_back("-i"); a.push_back(host); }
    if (o.reset) a.push_back(c64Mode(o.file, o.mode) ? "-4" : "-5");
    if (o.run) a.push_back("-r");
    a.push_back(o.file);
    return run(a, o.timeout < 0 ? 60 : o.timeout, o.dryRun);
}

void serialArgs(std::vector<std::string>& a, const Options& o) {
    std::string dev = o.device.empty() ? envOr("M65_DEVICE", "") : o.device;
    if (!dev.empty()) { a.push_back("-l"); a.push_back(dev); }
    std::string speed = o.speed.empty() ? envOr("M65_SPEED", "") : o.speed;
    if (!speed.empty()) { a.push_back("-s"); a.push_back(speed); }
}

int cmdM65Serial(const Options& o) {
    if (o.file.empty()) return fail("m65serial: no program (deploy45 m65serial [options] prog.prg)");
    if (access(o.file.c_str(), R_OK) != 0) return fail("cannot read " + o.file);
    std::vector<std::string> a{findTool(o.tool, "M65", "m65")};
    serialArgs(a, o);
    if (o.reset) a.push_back("-F");
    if (c64Mode(o.file, o.mode)) a.push_back("-4");
    if (o.run) a.push_back("-r");
    a.push_back(o.file);
    return run(a, o.timeout < 0 ? 60 : o.timeout, o.dryRun);
}

int cmdM65Mount(const Options& o) {
    // Ethernet with -i or --ether (or $M65_HOST and no serial port named), else serial
    std::string host = o.host.empty() ? envOr("M65_HOST", "") : o.host;
    bool ether = o.ether || !o.host.empty() || (o.device.empty() && !host.empty() && !std::getenv("M65_DEVICE"));
    if (o.virtualDisk) {
        // m65 -d: the MEGA65's drive reads and writes the local image through m65, while it runs
        if (o.file.empty()) return fail("m65mount --virtual: no image");
        if (ether) return fail("m65mount --virtual works through the serial monitor (-l), not Ethernet");
        if (access(o.file.c_str(), R_OK | W_OK) != 0) return fail("cannot read and write " + o.file);
        std::vector<std::string> a{findTool(o.tool, "M65", "m65")};
        serialArgs(a, o);
        a.push_back("-d");
        a.push_back(o.file);
        if (!o.dryRun) std::cerr << TOOL << ": serving " << o.file << " as the MEGA65's drive; Ctrl-C ends it" << std::endl;
        return run(a, o.timeout < 0 ? 0 : o.timeout, o.dryRun);
    }
    std::string name;
    std::vector<std::string> cmds;
    if (!o.onCard.empty()) {
        name = o.onCard;
    } else {
        if (o.file.empty()) return fail("m65mount: no image (deploy45 m65mount [options] image.d81)");
        std::string ext = extOf(o.file);
        if (ext != "d81" && ext != "d65") return fail("m65mount: the MEGA65 mounts .d81 (and .d65) images, not ." + ext);
        if (access(o.file.c_str(), R_OK) != 0) return fail("cannot read " + o.file);
        if (o.file.find(' ') != std::string::npos)
            return fail("m65mount: mega65_ftp takes no spaces in a file name: copy " + o.file + " to a name without them");
        name = o.name.empty() ? cardName(o.file) : o.name;
        cmds.push_back("put " + o.file + " " + name);
    }
    cmds.push_back("mount " + name);
    cmds.push_back("exit");
    std::vector<std::string> a{findTool(o.tool, "MEGA65_FTP", "mega65_ftp")};
    if (ether) {
        a.push_back("-e");
        if (!host.empty()) { a.push_back("-i"); a.push_back(host); }
    } else {
        serialArgs(a, o);
    }
    for (auto& c : cmds) { a.push_back("-c"); a.push_back(c); }
    return run(a, o.timeout < 0 ? 0 : o.timeout, o.dryRun);
}

int cmdU64(const Options& o) {
    std::string host = o.host.empty() ? envOr("U64_HOST", "") : o.host;
    if (host.empty()) return fail("u64: no host (-i HOST or U64_HOST)");
    std::string password = o.password.empty() ? envOr("U64_PASSWORD", "") : o.password;
    int timeout = o.timeout < 0 ? 30 : o.timeout;
    const bool memory = o.peekAddr >= 0 || o.pokeAddr >= 0 || o.waitAddr >= 0;
    if (memory && (!o.file.empty() || o.info || o.resetOnly))
        return fail("u64: --peek / --poke / --wait-mem go alone (no file, --info or --reset)");
    if (memory) return u64Memory(o, host, password, timeout);
    std::string method = "POST", path, body, what;
    if (o.info) {
        method = "GET"; path = "v1/info"; what = "info";
    } else if (o.resetOnly && o.file.empty()) {
        method = "PUT"; path = "v1/machine:reset"; what = "reset";
    } else {
        if (o.file.empty()) return fail("u64: no file (deploy45 u64 [options] prog.prg|cart.crt|tune.sid|disk.d64)");
        if (!readFile(o.file, body)) return fail("cannot read " + o.file);
        std::string ext = extOf(o.file);
        if (ext == "prg") {
            path = o.run ? "v1/runners:run_prg" : "v1/runners:load_prg";
            what = o.run ? "run" : "loaded";
        } else if (ext == "crt") {
            path = "v1/runners:run_crt"; what = "cartridge started";
        } else if (ext == "sid") {
            path = "v1/runners:sidplay" + (o.song.empty() ? "" : "?songnr=" + o.song); what = "playing";
        } else if (ext == "d64" || ext == "d71" || ext == "d81" || ext == "g64" || ext == "g71") {
            path = "v1/drives/" + o.drive + ":mount?type=" + ext + "&mode=readwrite"; what = "mounted on drive " + o.drive;
        } else {
            return fail("u64: ." + ext + " is not a PRG, CRT, SID or disk image (d64, d71, d81, g64, g71)");
        }
    }
    if (o.dryRun) {
        // (the host as http() uses it: no "http://", no trailing '/'; the
        // line doubled them, #738)
        std::string shown = host;
        if (shown.rfind("http://", 0) == 0) shown = shown.substr(7);
        while (!shown.empty() && shown.back() == '/') shown.pop_back();
        std::cout << method << " http://" << shown << "/" << path
                  << (body.empty() ? "" : " (" + std::to_string(body.size()) + " bytes)")
                  << (password.empty() ? "" : " X-Password") << std::endl;
        return 0;
    }
    LOG_INFO(TOOL, method << " " << host << "/" << path << " " << body.size() << " bytes");
    // a PRG's upload stays in the Ultimate's /Temp (U64Http.hpp): listed before, deleted once it has run
    std::vector<std::string> temp;
    std::string ftpErr;
    const bool cleanUp = method == "POST" && extOf(o.file) == "prg" && !o.keepTemp &&
                         u64TempFiles(host, password, timeout, temp, ftpErr);
    if (!cleanUp && method == "POST" && !o.keepTemp) LOG_INFO(TOOL, "/Temp not listed (" << ftpErr << "): the upload stays there");
    HttpResult r = http(host, method, path, password, body, timeout);
    if (!r.error.empty())
        return r.timedOut ? fail("u64: " + r.error + " after " + std::to_string(timeout) +
                                 " s (is the U64 on and reachable?); --timeout changes the limit", 124)
                          : fail("u64: " + r.error);
    if (r.status == 403) return fail("u64: refused (403): wrong network password (--password or U64_PASSWORD)");
    const bool uploadRefused = method == "POST" && (r.body.find("Cannot open file") != std::string::npos ||
                                                    r.body.find("Could not read data from attachment") != std::string::npos);
    if (method == "POST" && extOf(o.file) == "prg" && u64Refused(r)) {
        // an Ultimate that no longer takes uploads (firmware 3.14, after many: U64Http.hpp): the
        // program written into memory by PUT machine:writemem and started from the keyboard buffer
        std::string why = r.body.substr(0, 120), err;
        LOG_INFO(TOOL, path << " refused (HTTP " << r.status << " " << why << "): loading by DMA");
        if (!u64LoadByDma(host, password, body, o.run, timeout, TOOL, err))
            return fail("u64: " + path + ": HTTP " + std::to_string(r.status) + (why.empty() ? "" : ": " + why) +
                        "; written into memory instead: " + err);
        std::cout << TOOL << ": " << baseName(o.file) << ": " << what << " (by DMA: the Ultimate refused the upload)" << std::endl;
        return 0;
    }
    if (uploadRefused)
        return fail("u64: " + path + ": the Ultimate refuses uploads (" + r.body.substr(0, 120) +
                    "): its /Temp is full of earlier uploads (delete the tempNNNN files there over FTP, or "
                    "power-cycle it); a PRG still loads by DMA");
    if (r.status < 200 || r.status >= 300) {
        std::string msg = r.body.substr(0, 300);
        return fail("u64: " + path + ": HTTP " + std::to_string(r.status) + (msg.empty() ? "" : ": " + msg));
    }
    if (cleanUp) {
        // (after the Ultimate's LOAD: it reads the file once; up to 10 s)
        for (int i = 0; i < 20; i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            int n = u64RemoveNewTemp(host, password, timeout, temp, ftpErr);
            if (n != 0) {
                LOG_INFO(TOOL, (n < 0 ? "/Temp: " + ftpErr : std::string("deleted the upload from /Temp")));
                break;
            }
        }
    }
    if (o.info) std::cout << r.body << (r.body.empty() || r.body.back() == '\n' ? "" : "\n");
    else std::cout << TOOL << ": " << (o.file.empty() ? "" : baseName(o.file) + ": ") << what << std::endl;
    return 0;
}

void usage() {
    std::cout <<
        "Usage: deploy45 <command> [options] <file>\n"
        "       (the options anywhere: before the command too)\n"
        "\n"
        "Commands:\n"
        "  m65ether  <prog.prg>   load (and run) on a MEGA65 over Ethernet (etherload)\n"
        "  m65serial <prog.prg>   load (and run) through the JTAG adapter's serial port (m65)\n"
        "  m65mount  <image.d81>  put a disk image on the MEGA65's SD card and mount it\n"
        "                         (mega65_ftp, serial or -i Ethernet); --virtual: serve it from\n"
        "                         this computer while deploy45 runs (m65 -d, serial)\n"
        "  u64       <file>       an Ultimate 64 over its HTTP API: a PRG run (or --no-run:\n"
        "                         loaded), a CRT started, a SID played, a d64/d71/d81/g64/\n"
        "                         g71 mounted; --info, --reset; --peek, --poke, --wait-mem\n"
        "\n"
        "Options:\n"
        "  -i, --host HOST        the MEGA65's address (etherload / mega65_ftp -i; default\n"
        "                         $M65_HOST, else discovered) or the U64's (name[:port];\n"
        "                         $U64_HOST)\n"
        "  -l, --device DEV       the serial port (/dev/ttyUSB1; default $M65_DEVICE, else\n"
        "                         what m65 finds)\n"
        "  -s, --speed BPS        the serial speed ($M65_SPEED; m65's default otherwise)\n"
        "  --c64, --m65           the mode to start the program in (default: C64 for a\n"
        "                         $0801 program, MEGA65 otherwise)\n"
        "  --no-run               load only\n"
        "  --no-reset             no reset before loading (m65serial, m65ether)\n"
        "  --name NAME.D81        m65mount: the name on the SD card (default: the file's,\n"
        "                         8.3 upper case)\n"
        "  --on-card NAME.D81     m65mount: mount an image already on the SD card\n"
        "  --virtual              m65mount: m65 -d, the image stays on this computer\n"
        "  --ether                m65mount: over Ethernet (mega65_ftp -e) without -i: the\n"
        "                         MEGA65 discovered\n"
        "  --password PW          u64: the network password ($U64_PASSWORD)\n"
        "  --drive a|b            u64: the drive a disk image is mounted on (a)\n"
        "  --song N               u64: a SID's song number\n"
        "  --info                 u64: the device's information (v1/info)\n"
        "  --reset                u64: reset the machine (with no file)\n"
        "  --poke ADDR HEX        u64: write bytes (C0C0 or $C0C0; \"FF FF\" or FFFF)\n"
        "  --wait-mem ADDR [!]HEX u64: wait until the bytes at ADDR are HEX (with !: until\n"
        "                         they are not), polled every 250 ms; exit status 124 after\n"
        "                         --timeout\n"
        "  --peek ADDR LEN        u64: print LEN bytes (hex) from ADDR (as the CPU sees them)\n"
        "                         (with no file; --poke, then --wait-mem, then --peek)\n"
        "  --tool PATH            the mega65-tools program to run (or $ETHERLOAD, $M65,\n"
        "                         $MEGA65_FTP; else the PATH, ~/mega65-tools)\n"
        "  --timeout SEC          give up after SEC seconds (0: never; default 60 for\n"
        "                         loading, 30 for u64, none for m65mount); exit status 124\n"
        "  -n, --dry-run          print the command or request, do nothing (the file must\n"
        "                         still be readable)\n"
        "      --keep-temp        u64: leave a PRG's upload in the Ultimate's /Temp (it is\n"
        "                         deleted over FTP once the program is in: some 300 there\n"
        "                         and the Ultimate refuses uploads)\n"
        "  -v ... -vvvv           log on stderr\n"
        "  -V, --version          the version\n"
        "  -h, --help             this help\n";
}

}  // namespace

int main(int argc, char** argv) {
    Logger::setTool(TOOL);
    argc = Logger::takeFlags(argc, argv);
    if (answerStandardFlags(argc, argv, TOOL, [] { usage(); })) return 0;
    if (argc < 2) { usage(); return 1; }

    // the options anywhere: before the command, between it and the file, after the file
    std::string cmd;
    Options o;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto value = [&](const char* what) -> std::string {
            if (i + 1 >= argc) { fail(std::string(a) + " needs " + what); std::exit(1); }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (a == "-i" || a == "--host") o.host = value("a host");
        else if (a == "-l" || a == "--device") o.device = value("a serial port");
        else if (a == "-s" || a == "--speed") o.speed = value("a speed");
        else if (a == "--c64") o.mode = "c64";
        else if (a == "--m65") o.mode = "m65";
        else if (a == "--no-run") o.run = false;
        else if (a == "--no-reset") o.reset = false;
        else if (a == "--reset") o.resetOnly = true;
        else if (a == "--ether") o.ether = true;
        else if (a == "--name") o.name = value("a name");
        else if (a == "--on-card") o.onCard = value("a name");
        else if (a == "--virtual") o.virtualDisk = true;
        else if (a == "--password") o.password = value("a password");
        else if (a == "--drive") o.drive = lower(value("a or b"));
        else if (a == "--song") o.song = value("a number");
        else if (a == "--info") o.info = true;
        else if (a == "--tool") o.tool = value("a path");
        else if (a == "--peek") {
            std::string ad = value("an address and a length"), ln = value("a length");
            o.peekAddr = parseNum(ad, true);
            o.peekLen = parseNum(ln, false);
            if (o.peekAddr < 0 || o.peekAddr > 0xFFFF) return fail("--peek: not an address ($0000-$FFFF): " + ad);
            if (o.peekLen < 1 || o.peekAddr + o.peekLen > 0x10000) return fail("--peek: not a length in the 64 KB: " + ln);
        }
        else if (a == "--poke") {
            std::string ad = value("an address and hex bytes"), by = value("hex bytes");
            o.pokeAddr = parseNum(ad, true);
            if (o.pokeAddr < 2 || o.pokeAddr > 0xFFFF) return fail("--poke: not an address ($0002-$FFFF): " + ad);
            if (!parseHexBytes(by, o.pokeBytes)) return fail("--poke: not hex bytes: " + by);
            if (o.pokeAddr + (long)o.pokeBytes.size() > 0x10000) return fail("--poke: past $FFFF");
        }
        else if (a == "--wait-mem") {
            std::string ad = value("an address and hex bytes"), by = value("hex bytes");
            o.waitAddr = parseNum(ad, true);
            o.waitNot = !by.empty() && by[0] == '!';
            if (o.waitAddr < 0 || o.waitAddr > 0xFFFF) return fail("--wait-mem: not an address ($0000-$FFFF): " + ad);
            if (!parseHexBytes(o.waitNot ? by.substr(1) : by, o.waitBytes)) return fail("--wait-mem: not hex bytes: " + by);
            if (o.waitAddr + (long)o.waitBytes.size() > 0x10000) return fail("--wait-mem: past $FFFF");
        }
        else if (a == "--timeout") {
            std::string v = value("seconds");
            char* end = nullptr;
            long t = std::strtol(v.c_str(), &end, 10);
            if (v.empty() || *end || t < 0 || t > 86400) return fail("--timeout takes seconds (0: never), not " + v);
            o.timeout = (int)t;
        }
        else if (a == "-n" || a == "--dry-run") o.dryRun = true;
        else if (a == "--keep-temp") o.keepTemp = true;
        else if (!a.empty() && a[0] == '-') return fail("unknown option " + a + " (deploy45 --help)");
        else if (cmd.empty()) cmd = a;
        else if (o.file.empty()) o.file = a;
        else return fail("one file at a time (" + o.file + ", " + a + ")");
    }
    if (o.drive != "a" && o.drive != "b") return fail("--drive is a or b");
    if (cmd.empty()) return fail("no command (m65ether, m65serial, m65mount, u64; deploy45 --help)");

    if (cmd == "m65ether") return cmdM65Ether(o);
    if (cmd == "m65serial") return cmdM65Serial(o);
    if (cmd == "m65mount") return cmdM65Mount(o);
    if (cmd == "u64") return cmdU64(o);
    return fail("unknown command " + cmd + " (m65ether, m65serial, m65mount, u64)");
}
