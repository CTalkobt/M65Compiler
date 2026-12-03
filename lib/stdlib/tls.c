/* tls.c — <tls.h>'s TLS 1.3 client (RFC 8446, #878)
 *
 * One cipher suite (TLS_CHACHA20_POLY1305_SHA256), X25519, no certificate
 * check. A record is read into the far buffer through `chunk` (256 bytes
 * in bank 0), its Poly1305 tag checked over the ciphertext as it comes, and
 * only then decrypted there; its content type is the last byte before the
 * zero padding. Handshake messages are parsed from the records as a byte
 * stream into the transcript hash (the certificate is hashed, not kept):
 * only ServerHello's body and Finished's are kept.
 */
#pragma encoding ascii

#include <tls.h>
#include <net.h>
#include <crypto.h>
#include <dma.h>
#include <string.h>
#include <errno.h>

#define REC_MAX (16384 + 256)
#define CHUNK 256
#define SEND_MAX 512

#define CT_CCS 20
#define CT_ALERT 21
#define CT_HS 22
#define CT_APP 23

#define HS_SH 2
#define HS_EE 8
#define HS_CERT 11
#define HS_CV 15
#define HS_FIN 20

void (*tls_keylog)(const char *label, const unsigned char client_random[32], const unsigned char secret[32]);

static unsigned char chunk[CHUNK];
static unsigned char sendbuf[5 + SEND_MAX + 1 + 16];
static const unsigned char zeros[32];

/* the handshake's state (one handshake at a time) */
static sha256_ctx transcript, fin_ctx;
static unsigned char client_random[32];
static unsigned char hs_hdr[4], hs_hpos, hs_type, hs_done;
static unsigned long hs_left;
static unsigned char hs_keep[160];      /* ServerHello's body, or Finished's */
static unsigned int hs_kept;
static unsigned char priv[32], pub[32];
static unsigned char hs_secret[32], c_hs[32], s_hs[32];

static unsigned long lin(const void *p) {
    return (unsigned long)(unsigned int)p;
}

static void put16(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static signed int fail(signed int e) {
    errno = e;
    return -1;
}

/* n bytes from the socket, all of them */
static signed int recv_all(signed int s, unsigned char *p, unsigned int n) {
    signed int r;
    while (n) {
        r = recv(s, p, n, 0);
        if (r < 0) return -1;
        if (r == 0) return fail(ECONNRESET);
        p += r;
        n -= (unsigned int)r;
    }
    return 0;
}

static signed int send_all(signed int s, const unsigned char *p, unsigned int n) {
    signed int r;
    while (n) {
        r = send(s, p, n, 0);
        if (r <= 0) return -1;
        p += r;
        n -= (unsigned int)r;
    }
    return 0;
}

/* HKDF-Expand-Label (RFC 8446 7.1): out = HKDF-Expand(secret, len | "tls13 " label | context) */
static void expand_label(unsigned char *out, unsigned char len, const unsigned char *secret, const char *label,
                         const unsigned char *ctx, unsigned char ctx_len) {
    unsigned char info[3 + 6 + 12 + 1 + 32], k = 0, n = (unsigned char)strlen(label);
    info[k++] = 0;
    info[k++] = len;
    info[k++] = (unsigned char)(6 + n);
    memcpy(info + k, "tls13 ", 6);
    k += 6;
    memcpy(info + k, label, n);
    k += n;
    info[k++] = ctx_len;
    memcpy(info + k, ctx, ctx_len);
    k += ctx_len;
    hkdf_expand(out, len, secret, info, k);
}

/* the hash of the transcript so far (the context left running) */
static void transcript_hash(const sha256_ctx *c, unsigned char out[32]) {
    sha256_ctx t = *c;
    sha256_final(&t, out);
}

static void keylog(const char *label, const unsigned char *secret) {
    if (tls_keylog) tls_keylog(label, client_random, secret);
}

/* a direction's key and IV from its traffic secret */
static void traffic_keys(unsigned char key[32], unsigned char iv[12], const unsigned char *secret) {
    expand_label(key, 32, secret, "key", zeros, 0);
    expand_label(iv, 12, secret, "iv", zeros, 0);
}

/* the record nonce: the IV xored with the sequence number (big-endian, at the right) */
static void nonce(unsigned char n[12], const unsigned char iv[12], unsigned long seq) {
    memcpy(n, iv, 12);
    n[8] ^= (unsigned char)(seq >> 24);
    n[9] ^= (unsigned char)(seq >> 16);
    n[10] ^= (unsigned char)(seq >> 8);
    n[11] ^= (unsigned char)seq;
}

/* ---- records ------------------------------------------------------------------------ */

/* The next record into the far buffer: its content type (the inner one when
   encrypted), t->rlen its plaintext's length; -1 and errno */
static signed int read_record(tls_t *t) {
    unsigned char h[5], n12[12], otk[32], tag[16], tag2[16], b, d;
    unsigned int len, ct, off, n;
    if (recv_all(t->s, h, 5)) return -1;
    len = ((unsigned int)h[3] << 8) | h[4];
    if (len > REC_MAX) return fail(EPROTO);
    if (!t->renc || h[0] != CT_APP) {   /* plaintext: ServerHello, a change_cipher_spec, an early alert */
        for (off = 0; off < len; off += n) {
            n = len - off > CHUNK ? CHUNK : len - off;
            if (recv_all(t->s, chunk, n)) return -1;
            dma_copy_far(t->rec + off, lin(chunk), n);
        }
        t->rlen = len;
        return h[0];
    }
    if (len < 17) return fail(EPROTO);
    ct = len - 16;
    nonce(n12, t->riv, t->rseq);
    memset(otk, 0, 32);
    chacha20(otk, otk, 32, t->rkey, n12, 0);
    poly1305_init(otk);
    poly1305_update(h, 5);                  /* the additional data: the record's header */
    poly1305_update(zeros, 11);
    for (off = 0; off < ct; off += n) {
        n = ct - off > CHUNK ? CHUNK : ct - off;
        if (recv_all(t->s, chunk, n)) return -1;
        poly1305_update(chunk, n);
        dma_copy_far(t->rec + off, lin(chunk), n);
    }
    if (ct & 15) poly1305_update(zeros, 16 - (ct & 15));
    memset(otk, 0, 16);
    otk[0] = 5;
    otk[8] = (unsigned char)ct;
    otk[9] = (unsigned char)(ct >> 8);
    poly1305_update(otk, 16);
    poly1305_finish(tag);
    if (recv_all(t->s, tag2, 16)) return -1;
    d = 0;
    for (b = 0; b < 16; b++) d |= tag[b] ^ tag2[b];
    if (d) return fail(EBADMSG);
    for (off = 0; off < ct; off += n) {     /* authenticated: decrypted in place */
        n = ct - off > CHUNK ? CHUNK : ct - off;
        dma_copy_far(lin(chunk), t->rec + off, n);
        chacha20(chunk, chunk, n, t->rkey, n12, 1 + (off >> 6));
        dma_copy_far(t->rec + off, lin(chunk), n);
    }
    t->rseq++;
    while (ct) {                            /* the content type: the last byte not 0 */
        dma_copy_far(lin(&b), t->rec + ct - 1, 1);
        ct--;
        if (b) break;
    }
    if (!b) return fail(EPROTO);
    t->rlen = ct;
    return b;
}

/* a record of type with len bytes (at most SEND_MAX), encrypted */
static signed int write_record(tls_t *t, unsigned char type, const unsigned char *data, unsigned int len) {
    unsigned char n12[12];
    unsigned int n = len + 1;
    sendbuf[0] = CT_APP;
    sendbuf[1] = 3;
    sendbuf[2] = 3;
    put16(sendbuf + 3, n + 16);
    memcpy(sendbuf + 5, data, len);
    sendbuf[5 + len] = type;
    nonce(n12, t->wiv, t->wseq);
    chacha20_poly1305_encrypt(sendbuf + 5, sendbuf + 5 + n, sendbuf + 5, n, sendbuf, 5, t->wkey, n12);
    t->wseq++;
    return send_all(t->s, sendbuf, 5 + n + 16);
}

/* ---- the handshake ---------------------------------------------------------------- */

static signed int send_client_hello(tls_t *t, const char *host) {
    unsigned char *p = sendbuf + 5, *e, hl = 0, c;
    unsigned int n;
    while (host[hl] && hl < 200) hl++;
    p += 4;                                 /* (the handshake header, below) */
    *p++ = 3;
    *p++ = 3;
    memcpy(p, client_random, 32);
    p += 32;
    *p++ = 32;                              /* a session id (middlebox compatibility mode) */
    crypto_random(p, 32);
    p += 32;
    *p++ = 0;
    *p++ = 2;
    *p++ = 0x13;                            /* TLS_CHACHA20_POLY1305_SHA256 */
    *p++ = 0x03;
    *p++ = 1;
    *p++ = 0;                               /* no compression */
    e = p;
    p += 2;                                 /* the extensions' length */
    *p++ = 0;                               /* server_name */
    *p++ = 0;
    put16(p, hl + 5);
    put16(p + 2, hl + 3);
    p[4] = 0;
    put16(p + 5, hl);
    p += 7;
    for (n = 0; n < hl; n++) {              /* the host in ASCII lower case */
        c = (unsigned char)host[n];
        if (c >= 0xC1 && c <= 0xDA) c = (unsigned char)(c - 0x60);
        else if (c >= 0x41 && c <= 0x5A) c = (unsigned char)(c + 0x20);
        *p++ = c;
    }
    {
        static const unsigned char ext[] = {
            0x00, 0x2B, 0x00, 0x03, 0x02, 0x03, 0x04,             /* supported_versions: TLS 1.3 */
            0x00, 0x0A, 0x00, 0x04, 0x00, 0x02, 0x00, 0x1D,       /* supported_groups: x25519 */
            0x00, 0x0D, 0x00, 0x14, 0x00, 0x12,                   /* signature_algorithms (not checked) */
            0x04, 0x03, 0x08, 0x04, 0x04, 0x01, 0x05, 0x03, 0x08, 0x05, 0x05, 0x01, 0x08, 0x06, 0x06, 0x01, 0x08, 0x07,
            0x00, 0x33, 0x00, 0x26, 0x00, 0x24, 0x00, 0x1D, 0x00, 0x20, /* key_share: x25519, then the key */
        };
        memcpy(p, ext, sizeof ext);
        p += sizeof ext;
    }
    memcpy(p, pub, 32);
    p += 32;
    put16(e, (unsigned int)(p - e - 2));
    n = (unsigned int)(p - (sendbuf + 9));  /* the handshake message */
    sendbuf[5] = 1;                         /* client_hello */
    sendbuf[6] = 0;
    put16(sendbuf + 7, n);
    sha256_update(&transcript, sendbuf + 5, n + 4);
    sendbuf[0] = CT_HS;                     /* the record */
    sendbuf[1] = 3;
    sendbuf[2] = 1;
    put16(sendbuf + 3, n + 4);
    return send_all(t->s, sendbuf, n + 9);
}

/* ServerHello's body: TLS 1.3, our suite, the server's key; the handshake keys */
static signed int server_hello(tls_t *t) {
    static const unsigned char hrr[32] = {0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C,
                                          0x02, 0x1E, 0x65, 0xB8, 0x91, 0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB,
                                          0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};
    unsigned char *p = hs_keep, *end = hs_keep + hs_kept, *spub = 0, version = 0;
    unsigned char th[32], early[32], derived[32], shared[32];
    unsigned int type, len;
    if (hs_kept < 38 || hs_kept >= sizeof hs_keep) return fail(EPROTO);
    if (!memcmp(p + 2, hrr, 32)) return fail(EPROTO);  /* a HelloRetryRequest: not handled */
    p += 34;
    p += 1 + p[0];                          /* the session id echoed */
    if (p + 5 > end || p[0] != 0x13 || p[1] != 0x03) return fail(EPROTO);
    p += 3;
    len = ((unsigned int)p[0] << 8) | p[1];
    p += 2;
    if (p + len > end) return fail(EPROTO);
    end = p + len;
    while (p + 4 <= end) {
        type = ((unsigned int)p[0] << 8) | p[1];
        len = ((unsigned int)p[2] << 8) | p[3];
        p += 4;
        if (p + len > end) return fail(EPROTO);
        if (type == 0x2B && len == 2 && p[0] == 3 && p[1] == 4) version = 1;
        if (type == 0x33 && len == 36 && p[0] == 0 && p[1] == 0x1D && p[3] == 32) spub = p + 4;
        p += len;
    }
    if (!version || !spub) return fail(EPROTO);
    x25519(shared, priv, spub);
    memset(priv, 0, 32);
    transcript_hash(&transcript, th);
    hkdf_extract(early, zeros, 32, zeros, 32);  /* (no PSK) */
    sha256(derived, zeros, 0);
    expand_label(derived, 32, early, "derived", derived, 32);
    hkdf_extract(hs_secret, derived, 32, shared, 32);
    memset(shared, 0, 32);
    expand_label(c_hs, 32, hs_secret, "c hs traffic", th, 32);
    expand_label(s_hs, 32, hs_secret, "s hs traffic", th, 32);
    keylog("CLIENT_HANDSHAKE_TRAFFIC_SECRET", c_hs);
    keylog("SERVER_HANDSHAKE_TRAFFIC_SECRET", s_hs);
    traffic_keys(t->rkey, t->riv, s_hs);
    t->rseq = 0;
    t->renc = 1;
    return 0;
}

/* the server's Finished checked; the client's sent; the application keys */
static signed int finished(tls_t *t) {
    unsigned char th[32], fk[32], v[32], derived[32], master[32], c_ap[32], s_ap[32], msg[36];
    unsigned char i, d = 0;
    if (hs_kept != 32) return fail(EPROTO);
    transcript_hash(&fin_ctx, th);          /* up to CertificateVerify */
    expand_label(fk, 32, s_hs, "finished", zeros, 0);
    hmac_sha256(v, fk, 32, th, 32);
    for (i = 0; i < 32; i++) d |= v[i] ^ hs_keep[i];
    if (d) return fail(EPROTO);
    transcript_hash(&transcript, th);       /* up to the server's Finished */
    sha256(derived, zeros, 0);
    expand_label(derived, 32, hs_secret, "derived", derived, 32);
    hkdf_extract(master, derived, 32, zeros, 32);
    expand_label(c_ap, 32, master, "c ap traffic", th, 32);
    expand_label(s_ap, 32, master, "s ap traffic", th, 32);
    keylog("CLIENT_TRAFFIC_SECRET_0", c_ap);
    keylog("SERVER_TRAFFIC_SECRET_0", s_ap);
    expand_label(fk, 32, c_hs, "finished", zeros, 0);
    msg[0] = HS_FIN;
    msg[1] = 0;
    msg[2] = 0;
    msg[3] = 32;
    hmac_sha256(msg + 4, fk, 32, th, 32);
    {
        static const unsigned char ccs[6] = {CT_CCS, 3, 3, 0, 1, 1};  /* (compatibility mode) */
        if (send_all(t->s, ccs, 6)) return -1;
    }
    traffic_keys(t->wkey, t->wiv, c_hs);
    t->wseq = 0;
    if (write_record(t, CT_HS, msg, 36)) return -1;
    traffic_keys(t->wkey, t->wiv, c_ap);
    t->wseq = 0;
    traffic_keys(t->rkey, t->riv, s_ap);
    t->rseq = 0;
    memset(hs_secret, 0, 32);
    memset(c_hs, 0, 32);
    memset(s_hs, 0, 32);
    memset(master, 0, 32);
    hs_done = 1;
    return 0;
}

/* a handshake message complete */
static signed int hs_message(tls_t *t) {
    switch (hs_type) {
    case HS_SH:
        if (t->renc) return fail(EPROTO);
        return server_hello(t);
    case HS_EE:
    case HS_CERT:                           /* (not checked) */
    case HS_CV:
        if (!t->renc) return fail(EPROTO);
        return 0;
    case HS_FIN:
        return finished(t);
    default:
        return fail(EPROTO);
    }
}

/* the handshake bytes of the record in the far buffer, through the parser */
static signed int hs_feed(tls_t *t) {
    unsigned int off, n, i, k;
    for (off = 0; off < t->rlen && !hs_done; off += n) {
        n = t->rlen - off > CHUNK ? CHUNK : t->rlen - off;
        dma_copy_far(lin(chunk), t->rec + off, n);
        for (i = 0; i < n;) {
            if (hs_hpos < 4) {              /* the message's header */
                if (hs_hpos == 0 && chunk[i] == HS_FIN) fin_ctx = transcript;
                hs_hdr[hs_hpos++] = chunk[i];
                sha256_update(&transcript, chunk + i, 1);
                i++;
                if (hs_hpos == 4) {
                    hs_type = hs_hdr[0];
                    hs_left = ((unsigned long)hs_hdr[1] << 16) | ((unsigned int)hs_hdr[2] << 8) | hs_hdr[3];
                    hs_kept = 0;
                    if (!hs_left && hs_message(t)) return -1;
                    if (!hs_left) hs_hpos = 0;
                }
                continue;
            }
            k = n - i;                      /* the body */
            if (k > hs_left) k = (unsigned int)hs_left;
            sha256_update(&transcript, chunk + i, k);
            if ((hs_type == HS_SH || hs_type == HS_FIN) && hs_kept + k <= sizeof hs_keep) {
                memcpy(hs_keep + hs_kept, chunk + i, k);
                hs_kept += k;
            } else if (hs_type == HS_SH || hs_type == HS_FIN) {
                hs_kept = sizeof hs_keep;   /* (too long: refused) */
            }
            i += k;
            hs_left -= k;
            if (!hs_left) {
                hs_hpos = 0;
                if (hs_message(t)) return -1;
                if (hs_done && (i < n || off + n < t->rlen)) return fail(EPROTO);  /* (data after Finished) */
            }
        }
    }
    return 0;
}

signed int tls_connect(tls_t *t, signed int s, const char *host) {
    signed int type;
    memset(t, 0, sizeof *t);
    t->s = s;
    t->buf = far_malloc(REC_MAX, BANK5);
    if (far_is_null(t->buf)) t->buf = far_malloc(REC_MAX, BANK4);
    if (far_is_null(t->buf)) return fail(ENOMEM);
    t->rec = far_to_linear(t->buf);
    t->state = 1;
    crypto_random(client_random, 32);
    crypto_random(priv, 32);
    x25519_base(pub, priv);
    sha256_init(&transcript);
    hs_hpos = 0;
    hs_done = 0;
    if (send_client_hello(t, host)) goto failed;
    while (!hs_done) {
        type = read_record(t);
        if (type < 0) goto failed;
        if (type == CT_CCS) continue;
        if (type == CT_ALERT) {
            if (t->rlen >= 2) dma_copy_far(lin(&t->alert), t->rec + 1, 1);
            errno = EPROTO;
            goto failed;
        }
        if (type != CT_HS) {
            errno = EPROTO;
            goto failed;
        }
        if (hs_feed(t)) goto failed;
    }
    t->state = 2;
    t->rlen = t->rpos = 0;
    return 0;
failed:
    type = errno;
    far_free(t->buf);
    memset(priv, 0, 32);
    t->state = 0;
    errno = type;
    return -1;
}

signed int tls_send(tls_t *t, const void *data, unsigned int len) {
    const unsigned char *p = (const unsigned char *)data;
    unsigned int n, left = len;
    if (t->state != 2) return fail(ENOTCONN);
    while (left) {
        n = left > SEND_MAX ? SEND_MAX : left;
        if (write_record(t, CT_APP, p, n)) return -1;
        p += n;
        left -= n;
    }
    return (signed int)len;
}

signed int tls_recv(tls_t *t, void *buf, unsigned int len) {
    signed int type;
    unsigned int n;
    unsigned char a[2];
    if (t->state == 3) return 0;
    if (t->state != 2) return fail(ENOTCONN);
    while (t->rpos >= t->rlen) {
        type = read_record(t);
        if (type < 0) return -1;
        t->rpos = 0;
        if (type == CT_APP) continue;
        t->rpos = t->rlen;
        if (type == CT_HS) continue;        /* NewSessionTicket and the like: not used */
        if (type == CT_ALERT) {
            dma_copy_far(lin(a), t->rec, 2);
            t->alert = a[1];
            if (a[1] == 0) {                /* close_notify */
                t->state = 3;
                return 0;
            }
            return fail(EPROTO);
        }
        return fail(EPROTO);
    }
    n = t->rlen - t->rpos;
    if (n > len) n = len;
    dma_copy_far(lin(buf), t->rec + t->rpos, n);
    t->rpos += n;
    return (signed int)n;
}

signed int tls_close(tls_t *t) {
    static const unsigned char close_notify[2] = {1, 0};
    signed int r = 0;
    if (t->state == 2 || t->state == 3) r = write_record(t, CT_ALERT, close_notify, 2);
    if (t->state) far_free(t->buf);
    memset(t->rkey, 0, 32);
    memset(t->wkey, 0, 32);
    t->state = 0;
    return r;
}
