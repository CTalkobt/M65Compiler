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

// Uploads when the Ultimate refuses them (#116 in m65ide; firmware 3.14):
// after many uploads in one session it stops taking a POST's body
// (runners:* answer "Cannot open file", machine:writemem "Could not read
// data from attachment") until it is power-cycled, while PUT
// machine:writemem?address=XXXX&data=<hex> still works. These fall back
// to that. Each returns false with err set.

// r: a POST the Ultimate did not take (any error or status but 2xx, or one
// of the refusals' texts in its body)
bool u64Refused(const HttpResult& r);
// bytes at addr ($0002-$FFFF): POST machine:writemem, else PUT with the
// bytes as hex in the URL, 128 a request
bool u64WriteMem(const std::string& host, const std::string& password, unsigned addr, const std::string& bytes,
                 int timeoutSec, const std::string& agent, std::string& err);
// READY. on the screen ($0400; up to 20 s)
bool u64WaitReady(const std::string& host, const std::string& password, int timeoutSec, const std::string& agent,
                  std::string& err);
// a PRG loaded as runners:load_prg does it, by memory writes: the machine
// reset to READY., the bytes at its load address, BASIC's pointers set for
// one at $0801 (as LOAD leaves them), then with run "RUN" and RETURN in the
// KERNAL's keyboard buffer
bool u64LoadByDma(const std::string& host, const std::string& password, const std::string& prg, bool run,
                  int timeoutSec, const std::string& agent, std::string& err);
