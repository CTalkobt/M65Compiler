// U64Http.cpp — the Ultimate's HTTP API: one request (U64Http.hpp)
#include "U64Http.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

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
