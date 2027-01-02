// U64Http.cpp — the Ultimate's HTTP API: one request (U64Http.hpp)
#include "U64Http.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <set>
#include <vector>

static std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

// host: name[:port] (default port 80); "http://" in front is allowed.
// timeoutSec 0: wait for ever (each wait: the connection, sending, each answer's part)
HttpResult http(const std::string& hostIn, const std::string& method, const std::string& path,
                const std::string& password, const std::string& body, int timeoutSec, const std::string& agent) {
    HttpResult res;
    std::string host = hostIn;
    if (host.rfind("http://", 0) == 0) host = host.substr(7);
    while (!host.empty() && host.back() == '/') host.pop_back();
    std::string port = "80";
    size_t colon = host.rfind(':');
    if (colon != std::string::npos && host.find(']') == std::string::npos && host.find(':') == colon) {
        port = host.substr(colon + 1);
        host = host.substr(0, colon);
    }
    if (host.size() > 2 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
    const int waitMs = timeoutSec > 0 ? timeoutSec * 1000 : -1;   // (poll: -1 never times out)

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* ai = nullptr;
    if (int e = getaddrinfo(host.c_str(), port.c_str(), &hints, &ai); e != 0) {
        res.error = "cannot resolve " + host + ": " + gai_strerror(e);
        return res;
    }
    int fd = -1;
    std::string lastErr = "no address";
    for (addrinfo* p = ai; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        int r = connect(fd, p->ai_addr, p->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS) {
            pollfd pf{fd, POLLOUT, 0};
            r = poll(&pf, 1, waitMs);
            int soerr = 0;
            socklen_t len = sizeof soerr;
            if (r == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) == 0 && soerr == 0) r = 0;
            else {
                lastErr = r == 0 ? "timed out" : std::strerror(soerr ? soerr : errno);
                if (r == 0) res.timedOut = true;
                r = -1;
            }
        } else if (r < 0) {
            lastErr = std::strerror(errno);
        }
        if (r == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(ai);
    if (fd < 0) {
        if (lastErr != "timed out") res.timedOut = false;
        res.error = "cannot connect to " + host + ":" + port + ": " + lastErr;
        return res;
    }

    std::string req = method + " /" + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n" +
                      "User-Agent: " + agent + "\r\n";
    if (!password.empty()) req += "X-Password: " + password + "\r\n";
    if (method == "POST" || method == "PUT") {
        if (!body.empty()) req += "Content-Type: application/octet-stream\r\n";
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n";
    std::string out = req + body;
    size_t sent = 0;
    while (sent < out.size()) {
        pollfd pf{fd, POLLOUT, 0};
        if (poll(&pf, 1, waitMs) != 1) { res.error = "timed out sending"; res.timedOut = true; close(fd); return res; }
        ssize_t n = send(fd, out.data() + sent, out.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) continue;
            res.error = std::string("send: ") + std::strerror(errno);
            close(fd);
            return res;
        }
        sent += (size_t)n;
    }
    std::string in;
    char buf[4096];
    for (;;) {
        pollfd pf{fd, POLLIN, 0};
        int r = poll(&pf, 1, waitMs);
        if (r != 1) {
            if (in.empty()) { res.error = "no answer (timed out)"; res.timedOut = r == 0; }
            break;
        }
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) break;
        in.append(buf, (size_t)n);
    }
    close(fd);
    if (in.empty()) {
        if (res.error.empty()) res.error = "no answer";
        return res;
    }
    // HTTP/1.x NNN ...
    if (in.rfind("HTTP/", 0) != 0 || in.size() < 12) {
        res.error = "not an HTTP answer";
        return res;
    }
    res.status = std::atoi(in.c_str() + in.find(' ') + 1);
    size_t hdrEnd = in.find("\r\n\r\n");
    std::string headers = lower(in.substr(0, hdrEnd == std::string::npos ? in.size() : hdrEnd));
    res.body = hdrEnd == std::string::npos ? "" : in.substr(hdrEnd + 4);
    // (a chunked body: its chunks joined)
    if (headers.find("transfer-encoding: chunked") != std::string::npos) {
        std::string joined;
        size_t p = 0;
        while (p < res.body.size()) {
            size_t eol = res.body.find("\r\n", p);
            if (eol == std::string::npos) break;
            size_t n = std::strtoul(res.body.substr(p, eol - p).c_str(), nullptr, 16);
            if (n == 0) break;
            joined += res.body.substr(eol + 2, n);
            p = eol + 2 + n + 2;
        }
        res.body = joined;
    }
    return res;
}

// Uploads when the Ultimate refuses them (U64Http.hpp)

bool u64Refused(const HttpResult& r) {
    if (!r.error.empty() || r.status < 200 || r.status >= 300) return true;
    return r.body.find("Cannot open file") != std::string::npos ||
           r.body.find("Could not read data from attachment") != std::string::npos;
}

static std::string hex4(unsigned v) {
    char b[8];
    snprintf(b, sizeof b, "%04X", v & 0xFFFF);
    return b;
}

bool u64WriteMem(const std::string& host, const std::string& password, unsigned addr, const std::string& bytes,
                 int timeoutSec, const std::string& agent, std::string& err) {
    if (bytes.empty()) return true;
    if (addr < 2 || addr + bytes.size() > 0x10000) { err = "the Ultimate writes $0002-$FFFF"; return false; }
    std::string path = "v1/machine:writemem?address=" + hex4(addr);
    HttpResult r;
    if (bytes.size() > 2048) {   // (up to 2 KB in the URL: a POST leaves a file in the Ultimate's /Temp)
        std::vector<std::string> temp;
        std::string ftpErr;
        const bool listed = u64TempFiles(host, password, timeoutSec, temp, ftpErr);
        r = http(host, "POST", path, password, bytes, timeoutSec, agent);
        if (u64Refused(r)) r = http(host, "POST", path, password, bytes, timeoutSec, agent);
        if (r.status == 403) { err = "refused (403): wrong network password"; return false; }
        if (listed) u64RemoveNewTemp(host, password, timeoutSec, temp, ftpErr);
        if (!u64Refused(r)) return true;
    }
    // the bytes in the URL: no upload
    for (size_t off = 0; off < bytes.size(); off += 128) {
        std::string q = "v1/machine:writemem?address=" + hex4(addr + (unsigned)off) + "&data=";
        for (size_t i = off; i < std::min(bytes.size(), off + 128); i++) {
            char h[3];
            snprintf(h, sizeof h, "%02X", (unsigned char)bytes[i]);
            q += h;
        }
        HttpResult p = http(host, "PUT", q, password, "", timeoutSec, agent);
        if (u64Refused(p)) p = http(host, "PUT", q, password, "", timeoutSec, agent);
        if (u64Refused(p)) {
            err = "writemem: " + (r.error.empty() ? "HTTP " + std::to_string(r.status) : r.error) + "; with the bytes in the URL: " +
                  (p.error.empty() ? "HTTP " + std::to_string(p.status) + " " + p.body.substr(0, 120) : p.error);
            return false;
        }
    }
    return true;
}

bool u64ReadMem(const std::string& host, const std::string& password, unsigned addr, size_t len, int timeoutSec,
                const std::string& agent, std::string& out, std::string& err) {
    out.clear();
    if (addr > 0xFFFF || addr + len > 0x10000) { err = "the Ultimate reads $0000-$FFFF"; return false; }
    while (out.size() < len) {
        size_t k = std::min<size_t>(len - out.size(), 4096);
        std::string path = "v1/machine:readmem?address=" + hex4(addr + (unsigned)out.size()) + "&length=" + std::to_string(k);
        HttpResult r = http(host, "GET", path, password, "", timeoutSec, agent);
        if (!r.error.empty() || r.status != 200) r = http(host, "GET", path, password, "", timeoutSec, agent);   // (once more)
        if (!r.error.empty()) { err = r.error; return false; }
        if (r.status == 403) { err = "refused (403): wrong network password"; return false; }
        if (r.status != 200 || r.body.size() < k) { err = "readmem: HTTP " + std::to_string(r.status); return false; }
        out.append(r.body, 0, k);
    }
    return true;
}

// READY. on the screen (want) or gone from it (!want), polled every 200 ms up to tries times
static int readyShown(const std::string& host, const std::string& password, int timeoutSec, const std::string& agent,
                      bool want, int tries, std::string& err) {
    static const char ready[] = {18, 5, 1, 4, 25, 46};   // READY. (screen codes)
    for (int i = 0; i < tries; i++) {
        HttpResult r = http(host, "GET", "v1/machine:readmem?address=0400&length=1000", password, "", timeoutSec, agent);
        if (r.status == 403) { err = "refused (403): wrong network password"; return -1; }
        if (r.error.empty() && r.status == 200 && (r.body.find(std::string(ready, sizeof ready)) != std::string::npos) == want)
            return 1;
        usleep(200000);
    }
    return 0;
}

bool u64WaitReady(const std::string& host, const std::string& password, int timeoutSec, const std::string& agent,
                  std::string& err) {
    int r = readyShown(host, password, timeoutSec, agent, true, 100, err);
    if (r == 0) err = "the C64 did not come to READY. after the reset";
    return r == 1;
}

bool u64LoadByDma(const std::string& host, const std::string& password, const std::string& prg, bool run,
                  int timeoutSec, const std::string& agent, std::string& err) {
    if (prg.size() < 3) { err = "no program"; return false; }
    const unsigned load = (unsigned char)prg[0] | (unsigned char)prg[1] << 8, end = load + (unsigned)prg.size() - 2;
    if (load < 2 || end > 0x10000) { err = "the program does not fit $0002-$FFFF"; return false; }
    HttpResult r = http(host, "PUT", "v1/machine:reset", password, "", timeoutSec, agent);
    if (u64Refused(r)) { err = "reset: " + (r.error.empty() ? "HTTP " + std::to_string(r.status) : r.error); return false; }
    // the old screen's READY. gone first (up to 5 s): written before BASIC's cold start, the
    // program would lose $0801's link to it (m65ide #117)
    if (readyShown(host, password, timeoutSec, agent, false, 25, err) < 0) return false;
    if (!u64WaitReady(host, password, timeoutSec, agent, err)) return false;
    // the bytes, and the first 16 read back (once more if they are not there)
    const std::string head = prg.substr(2, 16);
    for (int attempt = 0;; attempt++) {
        if (!u64WriteMem(host, password, load, prg.substr(2), timeoutSec, agent, err)) return false;
        HttpResult b = http(host, "GET", "v1/machine:readmem?address=" + hex4(load) + "&length=" + std::to_string(head.size()),
                            password, "", timeoutSec, agent);
        if (b.error.empty() && b.status == 200 && b.body.compare(0, head.size(), head) == 0) break;
        if (attempt == 1) { err = "the program's first bytes did not stay at $" + hex4(load) + " (read back)"; return false; }
        usleep(500000);
    }
    if (load == 0x0801) {                                // as LOAD leaves them: the variables after the program
        const char lo = (char)(end & 0xFF), hi = (char)(end >> 8);
        if (!u64WriteMem(host, password, 0x2D, std::string{lo, hi, lo, hi, lo, hi}, timeoutSec, agent, err)) return false;   // VARTAB, ARYTAB, STREND
        if (!u64WriteMem(host, password, 0xAE, std::string{lo, hi}, timeoutSec, agent, err)) return false;   // the end of the load
    }
    if (run) {                                           // RUN through the KERNAL's keyboard buffer
        if (!u64WriteMem(host, password, 0x0277, std::string("RUN\r"), timeoutSec, agent, err)) return false;
        if (!u64WriteMem(host, password, 0xC6, std::string(1, '\x04'), timeoutSec, agent, err)) return false;
    }
    return true;
}

// The Ultimate's /Temp (U64Http.hpp): FTP on port 21 of the same host

namespace {
struct Ftp {
    int fd = -1;
    int waitMs = 10000;
    std::string host, err, buffered;
    ~Ftp() { if (fd >= 0) close(fd); }

    static int dial(const std::string& host, const std::string& port, int waitMs, std::string& err) {
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* ai = nullptr;
        if (int e = getaddrinfo(host.c_str(), port.c_str(), &hints, &ai); e != 0) {
            err = "cannot resolve " + host + ": " + gai_strerror(e);
            return -1;
        }
        int fd = -1;
        for (addrinfo* p = ai; p && fd < 0; p = p->ai_next) {
            fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (fd < 0) continue;
            fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
            int r = connect(fd, p->ai_addr, p->ai_addrlen);
            if (r < 0 && errno == EINPROGRESS) {
                pollfd pf{fd, POLLOUT, 0};
                int soerr = 0;
                socklen_t len = sizeof soerr;
                r = poll(&pf, 1, waitMs) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) == 0 && soerr == 0 ? 0 : -1;
            }
            if (r != 0) { close(fd); fd = -1; }
        }
        freeaddrinfo(ai);
        if (fd < 0) err = "cannot connect to " + host + ":" + port;
        return fd;
    }
    // one reply (its last line's code; multi-line replies "NNN-" ... "NNN ")
    int reply(std::string* text = nullptr) {
        for (;;) {
            size_t eol;
            while ((eol = buffered.find("\r\n")) != std::string::npos) {
                std::string line = buffered.substr(0, eol);
                buffered.erase(0, eol + 2);
                if (line.size() >= 4 && std::isdigit((unsigned char)line[0]) && line[3] == ' ') {
                    if (text) *text = line;
                    return std::atoi(line.c_str());
                }
            }
            pollfd pf{fd, POLLIN, 0};
            if (poll(&pf, 1, waitMs) != 1) { err = "FTP: no answer"; return -1; }
            char b[1024];
            ssize_t n = recv(fd, b, sizeof b, 0);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n <= 0) { err = "FTP: connection closed"; return -1; }
            buffered.append(b, (size_t)n);
        }
    }
    int command(const std::string& c, std::string* text = nullptr) {
        std::string line = c + "\r\n";
        if (send(fd, line.data(), line.size(), MSG_NOSIGNAL) != (ssize_t)line.size()) { err = "FTP: send failed"; return -1; }
        return reply(text);
    }
    bool open(const std::string& hostIn, const std::string& password, int timeoutSec) {
        host = hostIn;
        if (host.rfind("http://", 0) == 0) host = host.substr(7);
        while (!host.empty() && host.back() == '/') host.pop_back();
        size_t colon = host.rfind(':');
        if (colon != std::string::npos && host.find(']') == std::string::npos && host.find(':') == colon) host = host.substr(0, colon);
        if (host.size() > 2 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
        if (timeoutSec > 0) waitMs = timeoutSec * 1000;
        const char* port = std::getenv("U64_FTP_PORT");   // (the tests' mock)
        fd = dial(host, port && *port ? port : "21", waitMs, err);
        if (fd < 0) return false;
        std::string t;
        if (reply(&t) != 220) { if (err.empty()) err = "FTP: " + t; return false; }
        int c = command("USER anonymous", &t);
        if (c == 331) c = command("PASS " + (password.empty() ? std::string("deploy45") : password), &t);
        if (c != 230) { if (err.empty()) err = "FTP login: " + t; return false; }
        return true;
    }
    // NLST dir: the names in it (passive mode)
    bool list(const std::string& dir, std::vector<std::string>& names) {
        std::string t;
        if (command("PASV", &t) != 227) { if (err.empty()) err = "FTP PASV: " + t; return false; }
        unsigned a[6];
        size_t lp = t.find('(');
        if (lp == std::string::npos ||
            std::sscanf(t.c_str() + lp, "(%u,%u,%u,%u,%u,%u)", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) != 6) {
            err = "FTP PASV: " + t;
            return false;
        }
        // (the data connection to the address the control connection uses: the Ultimate's)
        int d = dial(host, std::to_string(a[4] * 256 + a[5]), waitMs, err);
        if (d < 0) return false;
        int c = command("NLST " + dir, &t);
        if (c != 150 && c != 125) { close(d); if (err.empty()) err = "FTP NLST: " + t; return false; }
        std::string data;
        for (;;) {
            pollfd pf{d, POLLIN, 0};
            if (poll(&pf, 1, waitMs) != 1) break;
            char b[4096];
            ssize_t n = recv(d, b, sizeof b, 0);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n <= 0) break;
            data.append(b, (size_t)n);
        }
        close(d);
        c = reply(&t);
        if (c != 226 && c != 250) { if (err.empty()) err = "FTP NLST: " + t; return false; }
        size_t p = 0;
        while (p < data.size()) {
            size_t e = data.find('\n', p);
            if (e == std::string::npos) e = data.size();
            std::string n = data.substr(p, e - p);
            if (!n.empty() && n.back() == '\r') n.pop_back();
            if (size_t s = n.rfind('/'); s != std::string::npos) n = n.substr(s + 1);
            if (!n.empty()) names.push_back(n);
            p = e + 1;
        }
        return true;
    }
};
}  // namespace

bool u64TempFiles(const std::string& host, const std::string& password, int timeoutSec, std::vector<std::string>& names,
                  std::string& err) {
    Ftp f;
    names.clear();
    if (!f.open(host, password, timeoutSec) || !f.list("/Temp", names)) { err = f.err; return false; }
    f.command("QUIT");
    return true;
}

int u64RemoveNewTemp(const std::string& host, const std::string& password, int timeoutSec,
                     const std::vector<std::string>& before, std::string& err) {
    Ftp f;
    std::vector<std::string> now;
    if (!f.open(host, password, timeoutSec) || !f.list("/Temp", now)) { err = f.err; return -1; }
    const std::set<std::string> had(before.begin(), before.end());
    int removed = 0;
    for (const auto& n : now) {
        if (had.count(n) || n.rfind("temp", 0) != 0) continue;   // (only the files the upload made)
        std::string t;
        if (f.command("DELE /Temp/" + n, &t) == 250) ++removed;
        else if (err.empty()) err = "FTP DELE /Temp/" + n + ": " + t;
    }
    f.command("QUIT");
    return removed;
}
