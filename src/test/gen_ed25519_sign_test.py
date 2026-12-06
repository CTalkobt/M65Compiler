# test_ed25519_sign_xemu.c's data (#938, #939): RFC 8032's tests 1-3 and a
# 300-byte message, by the cryptography package; prints the C arrays
import random
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives import serialization as ser
def arr(b): return "{"+", ".join("0x%02x"%x for x in b)+"}"
rnd=random.Random(938)
cases=[(bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"),b""),
       (bytes.fromhex("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"),bytes([0x72])),
       (bytes.fromhex("c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7"),bytes([0xaf,0x82])),
       (bytes(rnd.randrange(256) for _ in range(32)),bytes(rnd.randrange(256) for _ in range(300)))]
out=[]
for i,(sk,m) in enumerate(cases):
    k=Ed25519PrivateKey.from_private_bytes(sk)
    pub=k.public_key().public_bytes(ser.Encoding.Raw,ser.PublicFormat.Raw)
    sig=k.sign(m)
    out.append("static const unsigned char sd%d[32] = %s;"%(i,arr(sk)))
    out.append("static const unsigned char pk%d[32] = %s;"%(i,arr(pub)))
    out.append("static const unsigned char sg%d[64] = %s;"%(i,arr(sig)))
    out.append("static const unsigned char ms%d[%d] = %s;"%(i,max(1,len(m)),arr(m) if m else "{0}"))
out.append("static const struct { const unsigned char *seed, *pub, *sig, *msg; unsigned int len; } cases[%d] = {"%len(cases))
for i,(sk,m) in enumerate(cases):
    out.append("    {sd%d, pk%d, sg%d, ms%d, %d},"%(i,i,i,i,len(m)))
out.append("};")
print("\n".join(out))
