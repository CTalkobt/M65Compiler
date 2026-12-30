// U64Http.hpp — the Ultimate 64's / C64 Ultimate's HTTP API: one request
// (deploy45's u64 commands, dbg45's --u64 target, #1308). Plain HTTP/1.1,
// one connection a request, the network password as X-Password.
#pragma once
#include <string>

struct HttpResult {
    int status = 0;
    std::string body;
    std::string error;
    bool timedOut = false;     // (exit status 124, as the m65 commands')
};

// host: name[:port] (default port 80); "http://" in front is allowed.
// timeoutSec 0: wait for ever (each wait: the connection, sending, each
// answer's part). A POST / PUT sends body as application/octet-stream.
HttpResult http(const std::string& host, const std::string& method, const std::string& path,
                const std::string& password, const std::string& body, int timeoutSec,
                const std::string& agent = "deploy45");
