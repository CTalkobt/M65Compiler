# test_ssh_xemu.c's data: the server's bytes and what the client must send
# (argument "pubkey": -DPUBKEY's, #939: two ssh_auth_publickey calls, the
# first key refused, the second taken, in place of the password;
# argument "exec": -DEXEC's, #1126/#1127: a channel without a terminal, the
# command "cat" (or the subsystem "sftp": client_sha_sub), "abc" sent, EOF,
# the server's output with stderr between, exit status 0)
import hashlib, struct, sys
PUBKEY = len(sys.argv) > 1 and sys.argv[1] == "pubkey"
EXEC = len(sys.argv) > 1 and sys.argv[1] == "exec"
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms
from cryptography.hazmat.primitives.poly1305 import Poly1305
from cryptography.hazmat.primitives import serialization as ser

def u32(v): return struct.pack(">I", v)
def string(b): return u32(len(b)) + b
def mpint(b):
    b = b.lstrip(b"\0")
    if b and b[0] & 0x80: b = b"\0" + b
    return string(b)
def rnd(k, n): return bytes(((k * 29 + i * 7 + 1) & 255) for i in range(n))
def chacha(key, seq, ctr, data):
    nonce = struct.pack("<I", ctr) + b"\0" * 4 + struct.pack(">Q", seq)
    return Cipher(algorithms.ChaCha20(key, nonce), None).encryptor().update(data)
def poly(key, data):
    p = Poly1305(key); p.update(data); return p.finalize()

class Side:
    def __init__(s): s.seq = 0; s.key = None
    def pkt(s, payload, k=None):        # k: the client's random call (its padding)
        enc = s.key is not None
        pad = 8 - ((1 if enc else 5) + len(payload)) % 8
        if pad < 4: pad += 8
        body = bytes([pad]) + payload + (rnd(k, pad) if k is not None else b"\x55" * pad)
        if not enc:
            out = u32(len(body)) + body
        else:
            pk = chacha(s.key[:32], s.seq, 0, b"\0" * 32)
            el = chacha(s.key[32:], s.seq, 0, u32(len(body)))
            eb = chacha(s.key[:32], s.seq, 1, body)
            out = el + eb + poly(pk, el + eb)
        s.seq += 1
        return out

V_C = b"SSH-2.0-cc45_ssh"; V_S = b"SSH-2.0-OpenSSH_9.6"
cookie = rnd(0, 16)
names = lambda *l: string(",".join(l).encode())
I_C = bytes([20]) + cookie + names("curve25519-sha256", "curve25519-sha256@libssh.org", "kex-strict-c-v00@openssh.com") \
    + names("ssh-ed25519") + names("chacha20-poly1305@openssh.com") * 2 + names("hmac-sha2-256") * 2 \
    + names("none") * 2 + u32(0) + u32(0) + b"\0" + u32(0)
I_S = bytes([20]) + bytes(range(100, 116)) + names("curve25519-sha256", "ecdh-sha2-nistp256", "kex-strict-s-v00@openssh.com") \
    + names("rsa-sha2-512", "ssh-ed25519") + names("aes128-ctr", "chacha20-poly1305@openssh.com") * 2 \
    + names("hmac-sha2-256") * 2 + names("none", "zlib@openssh.com") * 2 + u32(0) + u32(0) + b"\0" + u32(0)
cpriv = rnd(2, 32)
Q_C = X25519PrivateKey.from_private_bytes(cpriv).public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)
spriv = X25519PrivateKey.from_private_bytes(bytes(range(40, 72)))
Q_S = spriv.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)
K = spriv.exchange(X25519PublicKey.from_public_bytes(Q_C))
hostk = Ed25519PrivateKey.from_private_bytes(bytes(range(7, 39)))
hpub = hostk.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)
K_S = string(b"ssh-ed25519") + string(hpub)
H = hashlib.sha256(string(V_C) + string(V_S) + string(I_C) + string(I_S) + string(K_S) + string(Q_C) + string(Q_S) + mpint(K)).digest()
sigblob = string(b"ssh-ed25519") + string(hostk.sign(H))
def key64(letter):
    a = hashlib.sha256(mpint(K) + H + letter + H).digest()
    return a + hashlib.sha256(mpint(K) + H + a).digest()
kc, kd = key64(b"C"), key64(b"D")

srv, cli = Side(), Side()
# the server's bytes
S_out = b"Hello there\r\n" + V_S + b"\r\n"
S_out += srv.pkt(I_S)
reply = bytes([31]) + string(K_S) + string(Q_S) + string(sigblob)
sig_at = len(S_out) + 4 + 1 + len(reply) - 20         # a byte of the signature
S_out += srv.pkt(reply)
S_out += srv.pkt(bytes([21]))
srv.seq = 0; srv.key = kd                              # (strict: numbers from 0)
S_out += srv.pkt(bytes([2]) + string(b"padding"))       # an ignore
mac_at = len(S_out) + 6                                # a byte of the next packet
S_out += srv.pkt(bytes([6]) + string(b"ssh-userauth"))
S_out += srv.pkt(bytes([53]) + string(b"Welcome to the test\r\n") + string(b""))
if PUBKEY:
    S_out += srv.pkt(bytes([51]) + string(b"publickey,password") + b"\0")
S_out += srv.pkt(bytes([52]))
S_out += srv.pkt(bytes([80]) + string(b"hostkeys-00@openssh.com") + b"\0" + string(b"x"))
S_out += srv.pkt(bytes([91]) + u32(0) + u32(7) + u32(2000) + u32(32768))
S_out += srv.pkt(bytes([93]) + u32(0) + u32(100))
big = bytes(((i * 13 + 5) & 255) for i in range(700))   # (three pieces to decrypt)
if EXEC:
    S_out += srv.pkt(bytes([99]) + u32(0))             # the command taken
    S_out += srv.pkt(bytes([94]) + u32(0) + string(b"abc"))
    S_out += srv.pkt(bytes([95]) + u32(0) + u32(1) + string(b"warning: one\n"))
    S_out += srv.pkt(bytes([94]) + u32(0) + string(big))
    S_out += srv.pkt(bytes([95]) + u32(0) + u32(1) + string(b"two\n"))
    S_out += srv.pkt(bytes([94]) + u32(0) + string(b"\0\r\n\x7f\xff"))
    S_out += srv.pkt(bytes([96]) + u32(0))
    S_out += srv.pkt(bytes([98]) + u32(0) + string(b"exit-status") + b"\0" + u32(0))
    S_out += srv.pkt(bytes([97]) + u32(0))
    data = b"abc" + big + b"\0\r\n\x7f\xff"
    errdata = b"warning: one\ntwo\n"
else:
    S_out += srv.pkt(bytes([99]) + u32(0))
    S_out += srv.pkt(bytes([99]) + u32(0))
    S_out += srv.pkt(bytes([94]) + u32(0) + string(b"Welcome\r\n$ "))
    S_out += srv.pkt(bytes([94]) + u32(0) + string(big))
    S_out += srv.pkt(bytes([94]) + u32(0) + string(b"a b c\r\n"))
    S_out += srv.pkt(bytes([95]) + u32(0) + u32(1) + string(b"err"))
    S_out += srv.pkt(bytes([96]) + u32(0))             # EOF, then the exit status (OpenSSH's order)
    S_out += srv.pkt(bytes([98]) + u32(0) + string(b"exit-status") + b"\0" + u32(3))
    S_out += srv.pkt(bytes([97]) + u32(0))
    data = b"Welcome\r\n$ " + big + b"a b c\r\nerr"

# what the client sends (its random calls numbered as ssh.c makes them)
C = V_C + b"\r\n"
C += cli.pkt(I_C, 1)
C += cli.pkt(bytes([30]) + string(Q_C), 3)
C += cli.pkt(bytes([21]), 4)
cli.seq = 0; cli.key = kc
C += cli.pkt(bytes([5]) + string(b"ssh-userauth"), 5)
keys = [Ed25519PrivateKey.from_private_bytes(bytes(range(100, 132))), Ed25519PrivateKey.from_private_bytes(bytes(range(200, 232)))]
k0 = 6
if PUBKEY:
    for kk in keys:
        kp = kk.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)
        req = bytes([50]) + string(b"tester") + string(b"ssh-connection") + string(b"publickey") + b"\1" \
            + string(b"ssh-ed25519") + string(string(b"ssh-ed25519") + string(kp))
        sig = kk.sign(string(H) + req)          # (H: the session ID)
        C += cli.pkt(req + string(string(b"ssh-ed25519") + string(sig)), k0)
        k0 += 1
else:
    C += cli.pkt(bytes([50]) + string(b"tester") + string(b"ssh-connection") + string(b"password") + b"\0" + string(b"Secret1"), k0)
    k0 += 1
C += cli.pkt(bytes([90]) + string(b"session") + u32(0) + u32(32768) + u32(32768), k0)
if EXEC:
    def tail(req):
        c2 = Side(); c2.seq = cli.seq; c2.key = cli.key
        t = c2.pkt(req, k0 + 1)
        t += c2.pkt(bytes([94]) + u32(7) + string(b"abc"), k0 + 2)
        t += c2.pkt(bytes([96]) + u32(7), k0 + 3)        # ssh_eof
        t += c2.pkt(bytes([97]) + u32(7), k0 + 4)
        t += c2.pkt(bytes([1]) + u32(11) + string(b"bye") + string(b""), k0 + 5)
        return t
    C_sub = C + tail(bytes([98]) + u32(7) + string(b"subsystem") + b"\1" + string(b"sftp"))
    C += tail(bytes([98]) + u32(7) + string(b"exec") + b"\1" + string(b"cat"))
else:
    C += cli.pkt(bytes([98]) + u32(7) + string(b"pty-req") + b"\1" + string(b"vt100") + u32(80) + u32(25) + u32(0) + u32(0) + string(b"\0"), k0 + 1)
    C += cli.pkt(bytes([98]) + u32(7) + string(b"shell") + b"\1", k0 + 2)
    C += cli.pkt(bytes([94]) + u32(7) + string(b"ls\r"), k0 + 3)
    C += cli.pkt(bytes([97]) + u32(7), k0 + 4)
    C += cli.pkt(bytes([1]) + u32(11) + string(b"bye") + string(b""), k0 + 5)

def arr(name, b):
    lines = []
    for i in range(0, len(b), 24): lines.append("    " + ", ".join("0x%02x" % x for x in b[i:i + 24]) + ",")
    return "static const unsigned char %s[%d] = {\n%s\n};" % (name, len(b), "\n".join(lines))
print(arr("srv", S_out))
print(arr("hostkey", hpub))
print(arr("fingerprint", hashlib.sha256(K_S).digest()))
print(arr("client_sha", hashlib.sha256(C).digest()))
print(arr("data_sha", hashlib.sha256(data).digest()))
print("#define DATA_LEN %d" % len(data))
if EXEC:
    print(arr("err_want", errdata))
    print(arr("client_sha_sub", hashlib.sha256(C_sub).digest()))
    print("#define CLIENT_SUB_LEN %d" % len(C_sub))
if PUBKEY:
    for i, kk in enumerate(keys):
        print(arr("key%d" % i, kk.private_bytes(ser.Encoding.Raw, ser.PrivateFormat.Raw, ser.NoEncryption())
                  + kk.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)))
print("#define SIG_AT %d\n#define MAC_AT %d\n#define CLIENT_LEN %d" % (sig_at, mac_at, len(C)))
