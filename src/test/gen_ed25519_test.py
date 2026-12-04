# test_ed25519_xemu.c's data (#912): signatures by a small Ed25519 (RFC 8032), each
# checked with the cryptography package; prints the C arrays
import hashlib
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
p=2**255-19; L=2**252+27742317777372353535851937790883648493
d=(-121665*pow(121666,p-2,p))%p; I=pow(2,(p-1)//4,p)
def inv(x): return pow(x,p-2,p)
def recx(y,s):
    xx=(y*y-1)*inv(d*y*y+1)%p
    x=pow(xx,(p+3)//8,p)
    if (x*x-xx)%p: x=x*I%p
    if (x*x-xx)%p: return None
    if x%2!=s: x=p-x
    return x
By=4*inv(5)%p; B=(recx(By,0),By)
def add(P,Q):
    x1,y1=P;x2,y2=Q
    x3=(x1*y2+x2*y1)*inv(1+d*x1*x2*y1*y2)%p
    y3=(y1*y2+x1*x2)*inv(1-d*x1*x2*y1*y2)%p
    return (x3,y3)
def mul(k,P):
    R=(0,1)
    while k:
        if k&1: R=add(R,P)
        P=add(P,P); k>>=1
    return R
def enc(P): x,y=P; return (y|((x&1)<<255)).to_bytes(32,'little')
def H(m): return int.from_bytes(hashlib.sha512(m).digest(),'little')
def keypair(sk):
    h=hashlib.sha512(sk).digest(); a=int.from_bytes(h[:32],'little')
    a&=(1<<254)-8; a|=1<<254
    return a,h[32:],enc(mul(a,B))
def sign(sk,m):
    a,pre,A=keypair(sk)
    r=H(pre+m)%L; R=enc(mul(r,B))
    S=(r+H(R+A+m)*a)%L
    return R+S.to_bytes(32,'little'),A
def arr(b): return "{"+", ".join("0x%02x"%x for x in b)+"}"
cases=[]  # (sig, pub, msg, valid, label)
sk1=bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
sk2=bytes.fromhex("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb")
sk3=bytes.fromhex("c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7")
msgs=[(sk1,b""),(sk3,bytes([0xaf,0x82]))]
import random; rnd=random.Random(912)
for n in (32,300):
    msgs.append((bytes(rnd.randrange(256) for _ in range(32)),bytes(rnd.randrange(256) for _ in range(n))))
valid=[]
for sk,m in msgs:
    sig,A=sign(sk,m)
    Ed25519PublicKey.from_public_bytes(A).verify(sig,m)   # cross-check
    valid.append((sig,A,m))
inval=[]
sig,A,m=valid[2]
mm=bytearray(m); mm[5]^=1; inval.append((sig,A,bytes(mm),"message changed"))
s2=bytearray(sig); s2[3]^=0x10; inval.append((bytes(s2),A,m,"R changed"))
S=int.from_bytes(sig[32:],'little')+L; inval.append((sig[:32]+S.to_bytes(32,'little'),A,m,"S + L"))
A2=bytearray(A); A2[31]^=0x80; inval.append((sig,bytes(A2),m,"pub's sign flipped"))
# a y with no x
y=2
while recx(y,0) is not None: y+=1
inval.append((sig,y.to_bytes(32,'little'),m,"pub not a point"))
inval.append((sig,(p+1).to_bytes(32,'little'),m,"pub's y >= p"))
for s_,a_,m_,lab in inval:
    try:
        Ed25519PublicKey.from_public_bytes(a_).verify(s_,m_); raise SystemExit("valid?! "+lab)
    except SystemExit: raise
    except Exception: pass
out=[]
allc=[(s,a,m,1,"") for s,a,m in valid]+[(s,a,m,0,l) for s,a,m,l in inval]
for i,(s,a,m,v,l) in enumerate(allc):
    out.append("static const unsigned char sg%d[64] = %s;"%(i,arr(s)))
    out.append("static const unsigned char pk%d[32] = %s;"%(i,arr(a)))
    out.append("static const unsigned char ms%d[%d] = %s;"%(i,max(1,len(m)),arr(m) if m else "{0}"))
out.append("static const struct { const unsigned char *sig, *pub, *msg; unsigned int len; unsigned char valid; } cases[%d] = {"%len(allc))
for i,(s,a,m,v,l) in enumerate(allc):
    out.append("    {sg%d, pk%d, ms%d, %d, %d},%s"%(i,i,i,len(m),v,("  /* %s */"%l) if l else ""))
out.append("};")
out.append("#define NVALID %d"%len(valid))
print("\n".join(out))
