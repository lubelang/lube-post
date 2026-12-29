/*
 * lpost_os.c - Zero-dependency Pure C99 Lube Plugin for Lube Post (lpost):
 *   1. Native macOS Unified 35px Window + WKWebView + NSMenu + Dialogs + Clipboard + 1920x1080 Snapshot
 *   2. High-Precision HTTP/HTTPS/HTTP2 Engine (system libcurl) with DNS/TCP/TLS/TTFB/Download Timings,
 *      Multipart form-data file upload, Digest/NTLM/Basic/AWS-SigV4 Auth, Raw Wire Inspector & Async Cancel
 *   3. Real-Time WebSocket Client (ws:// & wss:// via Foundation NSURLSessionWebSocketTask)
 *   4. Real-Time Server-Sent Events (SSE) Streaming Client (threaded libcurl event-stream parser)
 *   5. Native Postman `pm.*` JavaScript Sandbox (macOS JavaScriptCore.framework — Zero Node.js!)
 *      with Chai `pm.expect`, `pm.test`, `pm.visualizer`, `pm.sendRequest`, `CryptoJS`, and Console capture
 *   6. Fast JSON/JSONC Parser & Serializer, RFC-6455 Local WS Server Framing, and CommonCrypto Hashing/HMAC
 */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE 1
#elif !defined(_WIN32)
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#endif

#include "lube_plugin.h"

#include <ctype.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#ifndef strcasecmp
#define strcasecmp _stricmp
#endif
#ifndef strncasecmp
#define strncasecmp _strnicmp
#endif
#ifndef strtok_r
#define strtok_r strtok_s
#endif
#define popen _popen
#define pclose _pclose
static int win32_setenv(const char *k, const char *v, int ov) {
    if (!ov && getenv(k)) return 0;
    return _putenv_s(k, v ? v : "");
}
#define setenv(k, v, o) win32_setenv((k), (v), (o))
#else
#include <strings.h>
#endif

#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#include <CommonCrypto/CommonHMAC.h>
#include <JavaScriptCore/JavaScriptCore.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#else
#include <openssl/evp.h>
#include <openssl/hmac.h>
#endif

static const LubeAPI *lube;
static LubeType *jnull_type;
static LubeLock *ev_lock;

/* =========================================================================
 * 1. Dynamic String Buffer
 * ========================================================================= */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} SBuf;

static void sbuf_init(SBuf *b) {
    b->cap = 256;
    b->len = 0;
    b->data = (char *)malloc(b->cap);
    if (b->data) b->data[0] = '\0';
}

static void sbuf_free(SBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static void sbuf_reserve(SBuf *b, size_t add) {
    if (b->len + add + 1 <= b->cap) return;
    size_t ncap = b->cap ? b->cap * 2 : 256;
    while (ncap < b->len + add + 1) ncap *= 2;
    char *nd = (char *)realloc(b->data, ncap);
    if (!nd) return;
    b->data = nd;
    b->cap = ncap;
}

static void sbuf_append(SBuf *b, const char *s, size_t n) {
    if (!n || !s) return;
    sbuf_reserve(b, n);
    if (!b->data) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void sbuf_putc(SBuf *b, char c) {
    sbuf_reserve(b, 1);
    if (!b->data) return;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void sbuf_puts(SBuf *b, const char *s) {
    if (s) sbuf_append(b, s, strlen(s));
}

static double mono_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
}

static int is_valid_utf8(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = s[i];
        if (c == 0) return 0; /* Embedded NUL -> treat as binary */
        if (c < 0x80) {
            i++;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= len || (s[i + 1] & 0xC0) != 0x80 || c < 0xC2) return 0;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= len || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) return 0;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= len || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return 0;
            i += 4;
        } else {
            return 0;
        }
    }
    return 1;
}

/* =========================================================================
 * 2. Base64, Hex, CommonCrypto (MD5/SHA1/SHA256/HMAC), & RFC-6455 Framing
 * ========================================================================= */
static size_t base64_enc(const uint8_t *in, size_t len, char *out) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t a = in[i];
        uint32_t b = (i + 1 < len) ? in[i + 1] : 0;
        uint32_t c = (i + 2 < len) ? in[i + 2] : 0;
        uint32_t triple = (a << 16) | (b << 8) | c;
        out[j++] = tbl[(triple >> 18) & 0x3F];
        out[j++] = tbl[(triple >> 12) & 0x3F];
        out[j++] = (i + 1 < len) ? tbl[(triple >> 6) & 0x3F] : '=';
        out[j++] = (i + 2 < len) ? tbl[triple & 0x3F] : '=';
    }
    out[j] = '\0';
    return j;
}

static int b64_char_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static uint8_t *base64_dec(const char *in, size_t len, size_t *out_len) {
    uint8_t *out = (uint8_t *)malloc(len + 4);
    if (!out) { *out_len = 0; return NULL; }
    size_t j = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '=') break;
        int v = b64_char_val(c);
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[j++] = (uint8_t)((acc >> bits) & 0xFFu);
        }
    }
    out[j] = 0;
    *out_len = j;
    return out;
}

static void bytes_to_hex(const uint8_t *in, size_t len, char *out) {
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2] = hx[(in[i] >> 4) & 0x0F];
        out[i * 2 + 1] = hx[in[i] & 0x0F];
    }
    out[len * 2] = '\0';
}

static LubeValue fn_base64_encode(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t len = 0;
    const uint8_t *ptr = lube->bytes(argv[0], &len);
    if (!ptr) ptr = (const uint8_t *)lube->str(argv[0], &len);
    if (!ptr) return lube->error(vm, "base64_encode() expects str or Bytes");
    char *out = (char *)malloc(((len + 2) / 3) * 4 + 4);
    if (!out) return lube->error(vm, "out of memory");
    size_t olen = base64_enc(ptr, len, out);
    LubeValue res = lube->new_str(vm, out, olen);
    free(out);
    return res;
}

static LubeValue fn_base64_decode(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t len = 0;
    const char *s = lube->str(argv[0], &len);
    if (!s) return lube->error(vm, "base64_decode() expects str");
    size_t olen = 0;
    uint8_t *dec = base64_dec(s, len, &olen);
    if (!dec) return lube->new_bytes(vm, NULL, 0);
    LubeValue res = lube->new_bytes(vm, dec, olen);
    free(dec);
    return res;
}

static LubeValue fn_base64_decode_str(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t len = 0;
    const char *s = lube->str(argv[0], &len);
    if (!s) return lube->error(vm, "base64_decode_str() expects str");
    size_t olen = 0;
    uint8_t *dec = base64_dec(s, len, &olen);
    if (!dec) return lube->new_str(vm, "", 0);
    LubeValue res = lube->new_str(vm, (const char *)dec, olen);
    free(dec);
    return res;
}

#if defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static void compute_md5(const uint8_t *d, size_t n, uint8_t out[16]) { CC_MD5(d, (CC_LONG)n, out); }
#pragma clang diagnostic pop
static void compute_sha1(const uint8_t *d, size_t n, uint8_t out[20]) { CC_SHA1(d, (CC_LONG)n, out); }
static void compute_sha256(const uint8_t *d, size_t n, uint8_t out[32]) { CC_SHA256(d, (CC_LONG)n, out); }
static void compute_hmac_sha1(const uint8_t *k, size_t kl, const uint8_t *m, size_t ml, uint8_t out[20]) {
    CCHmac(kCCHmacAlgSHA1, k, kl, m, ml, out);
}
static void compute_hmac_sha256(const uint8_t *k, size_t kl, const uint8_t *m, size_t ml, uint8_t out[32]) {
    CCHmac(kCCHmacAlgSHA256, k, kl, m, ml, out);
}
#else
static void compute_md5(const uint8_t *d, size_t n, uint8_t out[16]) {
    unsigned int ol = 16; EVP_Digest(d, n, out, &ol, EVP_md5(), NULL);
}
static void compute_sha1(const uint8_t *d, size_t n, uint8_t out[20]) {
    unsigned int ol = 20; EVP_Digest(d, n, out, &ol, EVP_sha1(), NULL);
}
static void compute_sha256(const uint8_t *d, size_t n, uint8_t out[32]) {
    unsigned int ol = 32; EVP_Digest(d, n, out, &ol, EVP_sha256(), NULL);
}
static void compute_hmac_sha1(const uint8_t *k, size_t kl, const uint8_t *m, size_t ml, uint8_t out[20]) {
    unsigned int ol = 20; HMAC(EVP_sha1(), k, (int)kl, m, ml, out, &ol);
}
static void compute_hmac_sha256(const uint8_t *k, size_t kl, const uint8_t *m, size_t ml, uint8_t out[32]) {
    unsigned int ol = 32; HMAC(EVP_sha256(), k, (int)kl, m, ml, out, &ol);
}
#endif

static const uint8_t *val_bytes_or_str(LubeValue v, size_t *len) {
    const uint8_t *p = lube->bytes(v, len);
    if (!p) p = (const uint8_t *)lube->str(v, len);
    return p;
}

static LubeValue fn_md5_hex(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t n = 0;
    const uint8_t *p = val_bytes_or_str(argv[0], &n);
    if (!p) return lube->new_str(vm, "", 0);
    uint8_t d[16] = {0};
    compute_md5(p, n, d);
    char hex[33];
    bytes_to_hex(d, 16, hex);
    return lube->new_str(vm, hex, 32);
}

static LubeValue fn_sha1_hex(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t n = 0;
    const uint8_t *p = val_bytes_or_str(argv[0], &n);
    if (!p) return lube->new_str(vm, "", 0);
    uint8_t d[20] = {0};
    compute_sha1(p, n, d);
    char hex[41];
    bytes_to_hex(d, 20, hex);
    return lube->new_str(vm, hex, 40);
}

static LubeValue fn_sha256_hex(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t n = 0;
    const uint8_t *p = val_bytes_or_str(argv[0], &n);
    if (!p) return lube->new_str(vm, "", 0);
    uint8_t d[32] = {0};
    compute_sha256(p, n, d);
    char hex[65];
    bytes_to_hex(d, 32, hex);
    return lube->new_str(vm, hex, 64);
}

static LubeValue fn_hmac_sha1_base64(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t kl = 0, ml = 0;
    const uint8_t *k = val_bytes_or_str(argv[0], &kl);
    const uint8_t *m = val_bytes_or_str(argv[1], &ml);
    if (!k || !m) return lube->new_str(vm, "", 0);
    uint8_t d[20] = {0};
    compute_hmac_sha1(k, kl, m, ml, d);
    char b64[64];
    size_t bl = base64_enc(d, 20, b64);
    return lube->new_str(vm, b64, bl);
}

static LubeValue fn_hmac_sha256_hex(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t kl = 0, ml = 0;
    const uint8_t *k = val_bytes_or_str(argv[0], &kl);
    const uint8_t *m = val_bytes_or_str(argv[1], &ml);
    if (!k || !m) return lube->new_str(vm, "", 0);
    uint8_t d[32] = {0};
    compute_hmac_sha256(k, kl, m, ml, d);
    char hex[65];
    bytes_to_hex(d, 32, hex);
    return lube->new_str(vm, hex, 64);
}

static LubeValue fn_hmac_sha256_base64(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t kl = 0, ml = 0;
    const uint8_t *k = val_bytes_or_str(argv[0], &kl);
    const uint8_t *m = val_bytes_or_str(argv[1], &ml);
    if (!k || !m) return lube->new_str(vm, "", 0);
    uint8_t d[32] = {0};
    compute_hmac_sha256(k, kl, m, ml, d);
    char b64[64];
    size_t bl = base64_enc(d, 32, b64);
    return lube->new_str(vm, b64, bl);
}

static LubeValue fn_hmac_sha256_bytes(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t kl = 0, ml = 0;
    const uint8_t *k = val_bytes_or_str(argv[0], &kl);
    const uint8_t *m = val_bytes_or_str(argv[1], &ml);
    if (!k || !m) return lube->new_bytes(vm, NULL, 0);
    uint8_t d[32] = {0};
    compute_hmac_sha256(k, kl, m, ml, d);
    return lube->new_bytes(vm, d, 32);
}

static LubeValue fn_ws_accept_key(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t klen = 0;
    const char *key = lube->str(argv[0], &klen);
    if (!key) return lube->error(vm, "ws_accept_key() expects a str");
    static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    size_t glen = sizeof(guid) - 1;
    uint8_t *cat = (uint8_t *)malloc(klen + glen);
    if (!cat) return lube->error(vm, "out of memory");
    memcpy(cat, key, klen);
    memcpy(cat + klen, guid, glen);
    uint8_t digest[20] = {0};
    compute_sha1(cat, klen + glen, digest);
    free(cat);
    char b64[64];
    size_t blen = base64_enc(digest, 20, b64);
    return lube->new_str(vm, b64, blen);
}

static LubeValue fn_ws_encode(LubeVM *vm, int argc, const LubeValue *argv) {
    size_t len = 0;
    int opcode = 1;
    const uint8_t *payload = (const uint8_t *)lube->str(argv[0], &len);
    if (!payload) {
        payload = lube->bytes(argv[0], &len);
        opcode = 2;
    }
    if (!payload) return lube->error(vm, "ws_encode() expects str or Bytes");
    if (argc >= 2 && lube->kind(argv[1]) == LUBE_NUMBER) opcode = (int)lube->number(argv[1]);

    size_t hlen = 2;
    if (len >= 126 && len <= 65535) hlen = 4;
    else if (len > 65535) hlen = 10;

    LubeValue out = lube->new_bytes(vm, NULL, hlen + len);
    uint8_t *buf = lube->bytes_buffer(out);
    buf[0] = (uint8_t)(0x80 | (opcode & 0x0F));
    if (len < 126) {
        buf[1] = (uint8_t)len;
    } else if (len <= 65535) {
        buf[1] = 126;
        buf[2] = (uint8_t)((len >> 8) & 0xFF);
        buf[3] = (uint8_t)(len & 0xFF);
    } else {
        buf[1] = 127;
        uint64_t l64 = (uint64_t)len;
        for (int i = 0; i < 8; i++) buf[2 + i] = (uint8_t)((l64 >> (56 - i * 8)) & 0xFF);
    }
    if (len > 0) memcpy(buf + hlen, payload, len);
    return out;
}

static LubeValue fn_ws_decode(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    size_t len = 0;
    const uint8_t *buf = lube->bytes(argv[0], &len);
    if (!buf) return lube->error(vm, "ws_decode() expects Bytes");

    LubeValue frames = lube->new_list(vm);
    size_t pos = 0;
    while (pos + 2 <= len) {
        uint8_t b0 = buf[pos];
        uint8_t b1 = buf[pos + 1];
        int opcode = b0 & 0x0F;
        int masked = (b1 & 0x80) != 0;
        uint64_t plen = (uint64_t)(b1 & 0x7F);
        size_t hlen = 2;
        if (plen == 126) {
            if (pos + 4 > len) break;
            plen = ((uint64_t)buf[pos + 2] << 8) | (uint64_t)buf[pos + 3];
            hlen = 4;
        } else if (plen == 127) {
            if (pos + 10 > len) break;
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | (uint64_t)buf[pos + 2 + i];
            hlen = 10;
        }
        if (masked) hlen += 4;
        if (plen > 64 * 1024 * 1024) break;
        if (pos + hlen + (size_t)plen > len) break;

        const uint8_t *mask = masked ? (buf + pos + hlen - 4) : NULL;
        const uint8_t *src = buf + pos + hlen;
        LubeValue raw = lube->new_bytes(vm, NULL, (size_t)plen);
        uint8_t *dst = lube->bytes_buffer(raw);
        if (masked) {
            for (size_t i = 0; i < (size_t)plen; i++) dst[i] = src[i] ^ mask[i & 3];
        } else if (plen > 0) {
            memcpy(dst, src, (size_t)plen);
        }

        LubeValue frame = lube->new_object(vm);
        lube->object_set(vm, frame, "opcode", lube->number_value((double)opcode));
        if (opcode == 1) {
            lube->object_set(vm, frame, "text", lube->new_str(vm, (const char *)dst, (size_t)plen));
        } else {
            lube->object_set(vm, frame, "text", lube->new_str(vm, "", 0));
        }
        lube->object_set(vm, frame, "data", raw);
        lube->list_push(frames, frame);

        pos += hlen + (size_t)plen;
    }

    LubeValue res = lube->new_object(vm);
    lube->object_set(vm, res, "frames", frames);
    lube->object_set(vm, res, "consumed", lube->number_value((double)pos));
    return res;
}

static LubeValue fn_mtime_ms(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm;
    (void)argc;
    const char *path = lube->str(argv[0], NULL);
    if (!path) return lube->number_value(0);
    struct stat st;
    if (stat(path, &st) != 0) return lube->number_value(0);
#if defined(__APPLE__)
    double ms = (double)st.st_mtimespec.tv_sec * 1000.0 + (double)st.st_mtimespec.tv_nsec / 1e6;
#elif defined(_WIN32)
    double ms = (double)st.st_mtime * 1000.0;
#else
    double ms = (double)st.st_mtim.tv_sec * 1000.0 + (double)st.st_mtim.tv_nsec / 1e6;
#endif
    return lube->number_value(ms);
}

/* =========================================================================
 * 3. Fast JSON & JSONC Parser and Serializer
 * ========================================================================= */
typedef struct {
    LubeVM *vm;
    const char *s;
    size_t len;
    size_t pos;
    int depth;
    const char *err;
} JParser;

static int jnull_describe(const void *data, char *buf, size_t size) {
    (void)data;
    return snprintf(buf, size, "JsonNull");
}

static LubeValue fn_json_null(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    (void)argv;
    void *d = NULL;
    return lube->new_foreign(vm, jnull_type, &d);
}

static void jp_skip_ws(JParser *p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            p->pos++;
        } else if (c == '/' && p->pos + 1 < p->len && p->s[p->pos + 1] == '/') {
            p->pos += 2;
            while (p->pos < p->len && p->s[p->pos] != '\n') p->pos++;
        } else if (c == '/' && p->pos + 1 < p->len && p->s[p->pos + 1] == '*') {
            p->pos += 2;
            while (p->pos + 1 < p->len && !(p->s[p->pos] == '*' && p->s[p->pos + 1] == '/')) p->pos++;
            if (p->pos + 1 < p->len) p->pos += 2;
            else p->pos = p->len;
        } else if ((unsigned char)c == 0xEF && p->pos + 2 < p->len &&
                   (unsigned char)p->s[p->pos + 1] == 0xBB && (unsigned char)p->s[p->pos + 2] == 0xBF) {
            p->pos += 3;
        } else {
            break;
        }
    }
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static void sbuf_put_utf8(SBuf *b, uint32_t cp) {
    if (cp <= 0x7F) {
        sbuf_putc(b, (char)cp);
    } else if (cp <= 0x7FF) {
        sbuf_putc(b, (char)(0xC0 | (cp >> 6)));
        sbuf_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        sbuf_putc(b, (char)(0xE0 | (cp >> 12)));
        sbuf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sbuf_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else {
        sbuf_putc(b, (char)(0xF0 | (cp >> 18)));
        sbuf_putc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        sbuf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sbuf_putc(b, (char)(0x80 | (cp & 0x3F)));
    }
}

static char *jp_parse_raw_str(JParser *p, size_t *out_len) {
    if (p->pos >= p->len || p->s[p->pos] != '"') {
        p->err = "expected '\"'";
        return NULL;
    }
    p->pos++;
    SBuf b;
    sbuf_init(&b);
    while (p->pos < p->len) {
        char c = p->s[p->pos++];
        if (c == '"') {
            *out_len = b.len;
            return b.data;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                sbuf_free(&b);
                p->err = "unterminated escape";
                return NULL;
            }
            char e = p->s[p->pos++];
            switch (e) {
            case '"': sbuf_putc(&b, '"'); break;
            case '\\': sbuf_putc(&b, '\\'); break;
            case '/': sbuf_putc(&b, '/'); break;
            case 'b': sbuf_putc(&b, '\b'); break;
            case 'f': sbuf_putc(&b, '\f'); break;
            case 'n': sbuf_putc(&b, '\n'); break;
            case 'r': sbuf_putc(&b, '\r'); break;
            case 't': sbuf_putc(&b, '\t'); break;
            case 'u': {
                if (p->pos + 4 > p->len) {
                    sbuf_free(&b);
                    p->err = "invalid \\u escape";
                    return NULL;
                }
                int h0 = hex_val(p->s[p->pos]), h1 = hex_val(p->s[p->pos + 1]),
                    h2 = hex_val(p->s[p->pos + 2]), h3 = hex_val(p->s[p->pos + 3]);
                if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) {
                    sbuf_free(&b);
                    p->err = "invalid hex in \\u escape";
                    return NULL;
                }
                p->pos += 4;
                uint32_t cp = (uint32_t)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                if (cp >= 0xD800 && cp <= 0xDBFF && p->pos + 6 <= p->len &&
                    p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                    int l0 = hex_val(p->s[p->pos + 2]), l1 = hex_val(p->s[p->pos + 3]),
                        l2 = hex_val(p->s[p->pos + 4]), l3 = hex_val(p->s[p->pos + 5]);
                    if (l0 >= 0 && l1 >= 0 && l2 >= 0 && l3 >= 0) {
                        uint32_t low = (uint32_t)((l0 << 12) | (l1 << 8) | (l2 << 4) | l3);
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                            p->pos += 6;
                        }
                    }
                }
                sbuf_put_utf8(&b, cp);
                break;
            }
            default: sbuf_putc(&b, e); break;
            }
        } else {
            sbuf_putc(&b, c);
        }
    }
    sbuf_free(&b);
    p->err = "unterminated string";
    return NULL;
}

static LubeValue jp_parse_val(JParser *p) {
    if (++p->depth > 512) {
        p->err = "JSON nested too deeply";
        return lube->boolean(0);
    }
    jp_skip_ws(p);
    if (p->pos >= p->len) {
        p->err = "unexpected end of JSON";
        p->depth--;
        return lube->boolean(0);
    }
    char c = p->s[p->pos];
    LubeValue out = lube->boolean(0);

    if (c == '"') {
        size_t slen = 0;
        char *raw = jp_parse_raw_str(p, &slen);
        if (raw) {
            out = lube->new_str(p->vm, raw, slen);
            free(raw);
        }
    } else if (c == '{') {
        p->pos++;
        out = lube->new_object(p->vm);
        for (;;) {
            jp_skip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == '}') {
                p->pos++;
                break;
            }
            size_t klen = 0;
            char *key = jp_parse_raw_str(p, &klen);
            if (!key) {
                lube->release(out);
                p->depth--;
                return lube->boolean(0);
            }
            jp_skip_ws(p);
            if (p->pos >= p->len || p->s[p->pos] != ':') {
                free(key);
                lube->release(out);
                p->err = "expected ':' in object";
                p->depth--;
                return lube->boolean(0);
            }
            p->pos++;
            LubeValue val = jp_parse_val(p);
            if (p->err) {
                free(key);
                lube->release(out);
                p->depth--;
                return lube->boolean(0);
            }
            lube->object_set(p->vm, out, key, val);
            free(key);
            jp_skip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->pos < p->len && p->s[p->pos] == '}') {
                p->pos++;
                break;
            }
            lube->release(out);
            p->err = "expected ',' or '}' in object";
            p->depth--;
            return lube->boolean(0);
        }
    } else if (c == '[') {
        p->pos++;
        out = lube->new_list(p->vm);
        for (;;) {
            jp_skip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ']') {
                p->pos++;
                break;
            }
            LubeValue item = jp_parse_val(p);
            if (p->err) {
                lube->release(out);
                p->depth--;
                return lube->boolean(0);
            }
            lube->list_push(out, item);
            jp_skip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->pos < p->len && p->s[p->pos] == ']') {
                p->pos++;
                break;
            }
            lube->release(out);
            p->err = "expected ',' or ']' in array";
            p->depth--;
            return lube->boolean(0);
        }
    } else if (c == 't' && p->pos + 4 <= p->len && memcmp(p->s + p->pos, "true", 4) == 0) {
        p->pos += 4;
        out = lube->boolean(1);
    } else if (c == 'f' && p->pos + 5 <= p->len && memcmp(p->s + p->pos, "false", 5) == 0) {
        p->pos += 5;
        out = lube->boolean(0);
    } else if (c == 'n' && p->pos + 4 <= p->len && memcmp(p->s + p->pos, "null", 4) == 0) {
        p->pos += 4;
        out = lube->boolean(0);
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        char *endp = NULL;
        double d = strtod(p->s + p->pos, &endp);
        if (!endp || endp == p->s + p->pos) {
            p->err = "invalid number";
        } else {
            p->pos = (size_t)(endp - p->s);
            out = lube->number_value(d);
        }
    } else {
        p->err = "unexpected character in JSON";
    }

    p->depth--;
    return out;
}

static LubeValue parse_json_cstr(LubeVM *vm, const char *s, size_t len, int has_fb, LubeValue fb) {
    JParser p = {vm, s, len, 0, 0, NULL};
    jp_skip_ws(&p);
    if (p.pos >= p.len) {
        if (has_fb) return lube->retain(fb);
        return lube->new_object(vm);
    }
    LubeValue v = jp_parse_val(&p);
    if (p.err) {
        if (has_fb) return lube->retain(fb);
        return lube->error(vm, "json_parse(): %s at offset %zu", p.err, p.pos);
    }
    return v;
}

static LubeValue fn_json_parse(LubeVM *vm, int argc, const LubeValue *argv) {
    size_t len = 0;
    const char *s = lube->str(argv[0], &len);
    if (!s) return lube->error(vm, "json_parse() expects a str");
    return parse_json_cstr(vm, s, len, argc >= 2, argc >= 2 ? argv[1] : lube->boolean(0));
}

static void json_escape_str(SBuf *b, const char *s, size_t len) {
    sbuf_putc(b, '"');
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '"': sbuf_puts(b, "\\\""); break;
        case '\\': sbuf_puts(b, "\\\\"); break;
        case '\b': sbuf_puts(b, "\\b"); break;
        case '\f': sbuf_puts(b, "\\f"); break;
        case '\n': sbuf_puts(b, "\\n"); break;
        case '\r': sbuf_puts(b, "\\r"); break;
        case '\t': sbuf_puts(b, "\\t"); break;
        default:
            if (c < 0x20) {
                char tmp[8];
                snprintf(tmp, sizeof(tmp), "\\u%04x", (unsigned)c);
                sbuf_puts(b, tmp);
            } else {
                sbuf_putc(b, (char)c);
            }
            break;
        }
    }
    sbuf_putc(b, '"');
}

static void json_write_val(LubeVM *vm, SBuf *b, LubeValue v, int pretty, int indent) {
    int k = lube->kind(v);
    if (k == LUBE_FOREIGN && lube->foreign(v, jnull_type) != NULL) {
        sbuf_puts(b, "null");
        return;
    }
    switch (k) {
    case LUBE_NOTHING:
        sbuf_puts(b, "null");
        break;
    case LUBE_BOOL:
        sbuf_puts(b, lube->truthy(v) ? "true" : "false");
        break;
    case LUBE_NUMBER: {
        double d = lube->number(v);
        if (!isfinite(d)) {
            sbuf_puts(b, "null");
        } else {
            char nbuf[64];
            lube->format_number(d, nbuf, sizeof(nbuf));
            sbuf_puts(b, nbuf);
        }
        break;
    }
    case LUBE_STR: {
        size_t slen = 0;
        const char *s = lube->str(v, &slen);
        json_escape_str(b, s ? s : "", slen);
        break;
    }
    case LUBE_LIST: {
        size_t n = lube->list_len(v);
        if (n == 0) {
            sbuf_puts(b, "[]");
            break;
        }
        sbuf_putc(b, '[');
        for (size_t i = 0; i < n; i++) {
            if (i > 0) sbuf_putc(b, ',');
            if (pretty) {
                sbuf_putc(b, '\n');
                for (int sp = 0; sp < (indent + 1) * 2; sp++) sbuf_putc(b, ' ');
            }
            json_write_val(vm, b, lube->list_get(v, i), pretty, indent + 1);
        }
        if (pretty) {
            sbuf_putc(b, '\n');
            for (int sp = 0; sp < indent * 2; sp++) sbuf_putc(b, ' ');
        }
        sbuf_putc(b, ']');
        break;
    }
    case LUBE_OBJECT: {
        LubeValue keys = lube->object_keys(vm, v);
        size_t n = lube->list_len(keys);
        if (n == 0) {
            lube->release(keys);
            sbuf_puts(b, "{}");
            break;
        }
        sbuf_putc(b, '{');
        size_t emitted = 0;
        for (size_t i = 0; i < n; i++) {
            LubeValue kv = lube->list_get(keys, i);
            size_t klen = 0;
            const char *ks = lube->str(kv, &klen);
            if (!ks) continue;
            LubeValue child;
            if (!lube->object_get(vm, v, ks, &child)) continue;
            if (emitted > 0) sbuf_putc(b, ',');
            if (pretty) {
                sbuf_putc(b, '\n');
                for (int sp = 0; sp < (indent + 1) * 2; sp++) sbuf_putc(b, ' ');
            }
            json_escape_str(b, ks, klen);
            sbuf_putc(b, ':');
            if (pretty) sbuf_putc(b, ' ');
            json_write_val(vm, b, child, pretty, indent + 1);
            emitted++;
        }
        lube->release(keys);
        if (pretty && emitted > 0) {
            sbuf_putc(b, '\n');
            for (int sp = 0; sp < indent * 2; sp++) sbuf_putc(b, ' ');
        }
        sbuf_putc(b, '}');
        break;
    }
    default:
        sbuf_puts(b, "null");
        break;
    }
}

static LubeValue fn_json_stringify(LubeVM *vm, int argc, const LubeValue *argv) {
    int pretty = (argc >= 2 && lube->truthy(argv[1])) ? 1 : 0;
    SBuf b;
    sbuf_init(&b);
    json_write_val(vm, &b, argv[0], pretty, 0);
    LubeValue res = lube->new_str(vm, b.data ? b.data : "null", b.len);
    sbuf_free(&b);
    return res;
}

/* =========================================================================
 * 4. High-Precision libcurl HTTP/HTTPS/HTTP2 Engine (Sync + Async + Cancel)
 * ========================================================================= */
typedef struct {
    char *key;
    char *val;
} KVPair;

typedef struct {
    char *key;
    char *val;
    int is_file;
    char *file_path;
    char *content_type;
} FormPart;

typedef struct {
    int req_id;
    char *url;
    char *method;
    KVPair *headers;
    size_t n_headers;
    char *body_mode;
    uint8_t *body_data;
    size_t body_len;
    char *binary_file;
    FormPart *parts;
    size_t n_parts;
    int verify_ssl;
    int follow_redirects;
    long max_redirects;
    long timeout_ms;
    char *http_version;
    char *proxy;
    char *aws_sigv4;
    char *user_pwd;
    char *auth_mode;
    char *ca_cert;
    char *client_cert;
    char *client_key;
} HttpReqSpec;

typedef struct {
    int req_id;
    int ok;
    int cancelled;
    char err_msg[512];
    long status;
    char status_text[128];
    char http_version_used[32];
    char effective_url[2048];
    char remote_ip[128];
    long remote_port;
    char content_type[256];
    KVPair *resp_headers;
    size_t n_resp_headers;
    size_t cap_resp_headers;
    char **set_cookies;
    size_t n_set_cookies;
    char **redirects;
    size_t n_redirects;
    SBuf raw_req_headers;
    SBuf raw_resp_headers;
    SBuf tls_info;
    SBuf resp_body;
    double dns_ms;
    double tcp_ms;
    double tls_ms;
    double ttfb_ms;
    double download_ms;
    double total_ms;
    long header_bytes;
    long req_header_bytes;
    size_t req_body_bytes;
    volatile int *cancel_flag;
} HttpRespData;

#define MAX_INFLIGHT_HTTP 64
static pthread_mutex_t g_http_mtx = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int active;
    int req_id;
    volatile int cancel;
} g_http_slots[MAX_INFLIGHT_HTTP];

static HttpRespData *g_http_done[MAX_INFLIGHT_HTTP];
static int g_http_done_count = 0;

static void free_req_spec(HttpReqSpec *s) {
    if (!s) return;
    free(s->url);
    free(s->method);
    for (size_t i = 0; i < s->n_headers; i++) {
        free(s->headers[i].key);
        free(s->headers[i].val);
    }
    free(s->headers);
    free(s->body_mode);
    free(s->body_data);
    free(s->binary_file);
    for (size_t i = 0; i < s->n_parts; i++) {
        free(s->parts[i].key);
        free(s->parts[i].val);
        free(s->parts[i].file_path);
        free(s->parts[i].content_type);
    }
    free(s->parts);
    free(s->http_version);
    free(s->proxy);
    free(s->aws_sigv4);
    free(s->user_pwd);
    free(s->auth_mode);
    free(s->ca_cert);
    free(s->client_cert);
    free(s->client_key);
    free(s);
}

static void free_resp_data(HttpRespData *r) {
    if (!r) return;
    for (size_t i = 0; i < r->n_resp_headers; i++) {
        free(r->resp_headers[i].key);
        free(r->resp_headers[i].val);
    }
    free(r->resp_headers);
    for (size_t i = 0; i < r->n_set_cookies; i++) free(r->set_cookies[i]);
    free(r->set_cookies);
    for (size_t i = 0; i < r->n_redirects; i++) free(r->redirects[i]);
    free(r->redirects);
    sbuf_free(&r->raw_req_headers);
    sbuf_free(&r->raw_resp_headers);
    sbuf_free(&r->tls_info);
    sbuf_free(&r->resp_body);
    free(r);
}

static void resp_clear_current_hop_headers(HttpRespData *r) {
    for (size_t i = 0; i < r->n_resp_headers; i++) {
        free(r->resp_headers[i].key);
        free(r->resp_headers[i].val);
    }
    r->n_resp_headers = 0;
}

static void resp_push_header(HttpRespData *r, const char *k, size_t kl, const char *v, size_t vl) {
    if (r->n_resp_headers >= r->cap_resp_headers) {
        size_t nc = r->cap_resp_headers ? r->cap_resp_headers * 2 : 32;
        KVPair *np = (KVPair *)realloc(r->resp_headers, nc * sizeof(KVPair));
        if (!np) return;
        r->resp_headers = np;
        r->cap_resp_headers = nc;
    }
    char *ks = (char *)malloc(kl + 1);
    char *vs = (char *)malloc(vl + 1);
    if (!ks || !vs) { free(ks); free(vs); return; }
    memcpy(ks, k, kl); ks[kl] = '\0';
    memcpy(vs, v, vl); vs[vl] = '\0';
    r->resp_headers[r->n_resp_headers].key = ks;
    r->resp_headers[r->n_resp_headers].val = vs;
    r->n_resp_headers++;

    if (kl == 10 && strncasecmp(ks, "set-cookie", 10) == 0) {
        char **nc = (char **)realloc(r->set_cookies, (r->n_set_cookies + 1) * sizeof(char *));
        if (nc) {
            r->set_cookies = nc;
            r->set_cookies[r->n_set_cookies++] = strdup(vs);
        }
    } else if (kl == 8 && strncasecmp(ks, "location", 8) == 0) {
        char **nr = (char **)realloc(r->redirects, (r->n_redirects + 1) * sizeof(char *));
        if (nr) {
            r->redirects = nr;
            r->redirects[r->n_redirects++] = strdup(vs);
        }
    }
}

static size_t curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t n = size * nmemb;
    HttpRespData *r = (HttpRespData *)userdata;
    if (r->cancel_flag && *(r->cancel_flag)) return 0;
    sbuf_append(&r->resp_body, ptr, n);
    return n;
}

static size_t curl_header_cb(char *buffer, size_t size, size_t nitems, void *userdata) {
    size_t n = size * nitems;
    HttpRespData *r = (HttpRespData *)userdata;
    sbuf_append(&r->raw_resp_headers, buffer, n);

    size_t line_len = n;
    while (line_len > 0 && (buffer[line_len - 1] == '\r' || buffer[line_len - 1] == '\n')) line_len--;
    if (line_len == 0) return n;

    if (line_len >= 5 && strncasecmp(buffer, "HTTP/", 5) == 0) {
        /* Start of a new HTTP status line (either initial or after redirect/100-Continue) */
        const char *sp1 = (const char *)memchr(buffer, ' ', line_len);
        if (sp1) {
            size_t vlen = (size_t)(sp1 - buffer);
            if (vlen >= sizeof(r->http_version_used)) vlen = sizeof(r->http_version_used) - 1;
            memcpy(r->http_version_used, buffer, vlen);
            r->http_version_used[vlen] = '\0';

            const char *p = sp1 + 1;
            while (p < buffer + line_len && *p == ' ') p++;
            long code = strtol(p, NULL, 10);
            if (code >= 100 && code != 100) {
                resp_clear_current_hop_headers(r);
            }
            const char *sp2 = (const char *)memchr(p, ' ', (size_t)((buffer + line_len) - p));
            if (sp2) {
                sp2++;
                while (sp2 < buffer + line_len && *sp2 == ' ') sp2++;
                size_t tlen = (size_t)((buffer + line_len) - sp2);
                if (tlen >= sizeof(r->status_text)) tlen = sizeof(r->status_text) - 1;
                memcpy(r->status_text, sp2, tlen);
                r->status_text[tlen] = '\0';
            } else {
                r->status_text[0] = '\0';
            }
        }
        return n;
    }

    const char *colon = (const char *)memchr(buffer, ':', line_len);
    if (colon) {
        size_t kl = (size_t)(colon - buffer);
        const char *vp = colon + 1;
        while (vp < buffer + line_len && (*vp == ' ' || *vp == '\t')) vp++;
        size_t vl = (size_t)((buffer + line_len) - vp);
        resp_push_header(r, buffer, kl, vp, vl);
    }
    return n;
}

static int curl_debug_cb(CURL *handle, curl_infotype type, char *data, size_t size, void *userptr) {
    (void)handle;
    HttpRespData *r = (HttpRespData *)userptr;
    if (type == CURLINFO_HEADER_OUT) {
        sbuf_append(&r->raw_req_headers, data, size);
    } else if (type == CURLINFO_TEXT) {
        if (size > 0 && (strstr(data, "SSL") || strstr(data, "TLS") || strstr(data, "subject:") ||
                         strstr(data, "issuer:") || strstr(data, "ALPN") || strstr(data, "Connected to"))) {
            if (r->tls_info.len < 4096) sbuf_append(&r->tls_info, data, size);
        }
    }
    return 0;
}

static int curl_xferinfo_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
    HttpRespData *r = (HttpRespData *)clientp;
    if (r->cancel_flag && *(r->cancel_flag)) return 1;
    return 0;
}

static const char *default_status_phrase(long code) {
    switch (code) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 206: return "Partial Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 422: return "Unprocessable Entity";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default: return "";
    }
}

static HttpRespData *execute_http_spec(const HttpReqSpec *s, volatile int *cancel_flag) {
    HttpRespData *r = (HttpRespData *)calloc(1, sizeof(HttpRespData));
    if (!r) return NULL;
    r->req_id = s->req_id;
    r->cancel_flag = cancel_flag;
    sbuf_init(&r->raw_req_headers);
    sbuf_init(&r->raw_resp_headers);
    sbuf_init(&r->tls_info);
    sbuf_init(&r->resp_body);

    CURL *curl = curl_easy_init();
    if (!curl) {
        snprintf(r->err_msg, sizeof(r->err_msg), "Failed to initialize libcurl");
        return r;
    }

    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_URL, s->url ? s->url : "");
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, ""); /* gzip, deflate, br */
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, r);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curl_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, r);
    curl_easy_setopt(curl, CURLOPT_DEBUGFUNCTION, curl_debug_cb);
    curl_easy_setopt(curl, CURLOPT_DEBUGDATA, r);
    curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xferinfo_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, r);

    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, s->verify_ssl ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, s->verify_ssl ? 2L : 0L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, s->follow_redirects ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, s->max_redirects > 0 ? s->max_redirects : 10L);
    if (s->timeout_ms > 0) curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, s->timeout_ms);

    if (s->http_version) {
        if (strcmp(s->http_version, "1.1") == 0) curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
        else if (strcmp(s->http_version, "2") == 0) curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2_0);
    }
    if (s->proxy && s->proxy[0]) curl_easy_setopt(curl, CURLOPT_PROXY, s->proxy);
    if (s->ca_cert && s->ca_cert[0]) curl_easy_setopt(curl, CURLOPT_CAINFO, s->ca_cert);
    if (s->client_cert && s->client_cert[0]) curl_easy_setopt(curl, CURLOPT_SSLCERT, s->client_cert);
    if (s->client_key && s->client_key[0]) curl_easy_setopt(curl, CURLOPT_SSLKEY, s->client_key);

    if (s->aws_sigv4 && s->aws_sigv4[0]) {
        curl_easy_setopt(curl, CURLOPT_AWS_SIGV4, s->aws_sigv4);
    }
    if (s->user_pwd && s->user_pwd[0]) {
        curl_easy_setopt(curl, CURLOPT_USERPWD, s->user_pwd);
        if (s->auth_mode && strcasecmp(s->auth_mode, "digest") == 0) {
            curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_DIGEST);
        } else if (s->auth_mode && strcasecmp(s->auth_mode, "ntlm") == 0) {
            curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_NTLM);
        } else {
            curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
        }
    }

    const char *meth = (s->method && s->method[0]) ? s->method : "GET";
    if (strcasecmp(meth, "HEAD") == 0) {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    } else if (strcasecmp(meth, "GET") == 0) {
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    } else {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, meth);
    }

    struct curl_slist *hlist = NULL;
    int has_ua = 0;
    for (size_t i = 0; i < s->n_headers; i++) {
        if (!s->headers[i].key || !s->headers[i].key[0]) continue;
        if (strcasecmp(s->headers[i].key, "user-agent") == 0) has_ua = 1;
        size_t kl = strlen(s->headers[i].key);
        size_t vl = s->headers[i].val ? strlen(s->headers[i].val) : 0;
        char *line = (char *)malloc(kl + vl + 4);
        if (line) {
            if (vl == 0) snprintf(line, kl + 4, "%s;", s->headers[i].key);
            else snprintf(line, kl + vl + 4, "%s: %s", s->headers[i].key, s->headers[i].val);
            hlist = curl_slist_append(hlist, line);
            free(line);
        }
    }
    if (!has_ua) hlist = curl_slist_append(hlist, "User-Agent: LubePostRuntime/0.1.0");
    /* Disable automatic Expect: 100-continue delay */
    hlist = curl_slist_append(hlist, "Expect:");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);

    curl_mime *mime = NULL;
    uint8_t *bin_buf = NULL;
    size_t bin_len = 0;

    const char *bmode = s->body_mode ? s->body_mode : "none";
    if (strcmp(bmode, "formdata") == 0 && s->n_parts > 0) {
        mime = curl_mime_init(curl);
        for (size_t i = 0; i < s->n_parts; i++) {
            curl_mimepart *part = curl_mime_addpart(mime);
            curl_mime_name(part, s->parts[i].key ? s->parts[i].key : "");
            if (s->parts[i].is_file && s->parts[i].file_path && s->parts[i].file_path[0]) {
                curl_mime_filedata(part, s->parts[i].file_path);
            } else {
                const char *v = s->parts[i].val ? s->parts[i].val : "";
                curl_mime_data(part, v, CURL_ZERO_TERMINATED);
                r->req_body_bytes += strlen(v);
            }
            if (s->parts[i].content_type && s->parts[i].content_type[0]) {
                curl_mime_type(part, s->parts[i].content_type);
            }
        }
        curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
    } else if (strcmp(bmode, "binary") == 0 && s->binary_file && s->binary_file[0]) {
        FILE *fp = fopen(s->binary_file, "rb");
        if (fp) {
            fseek(fp, 0, SEEK_END);
            long fsz = ftell(fp);
            if (fsz > 0) {
                rewind(fp);
                bin_buf = (uint8_t *)malloc((size_t)fsz);
                if (bin_buf) bin_len = fread(bin_buf, 1, (size_t)fsz, fp);
            }
            fclose(fp);
        }
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, meth);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, bin_buf ? (const char *)bin_buf : "");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)bin_len);
        r->req_body_bytes = bin_len;
    } else if ((strcmp(bmode, "raw") == 0 || strcmp(bmode, "urlencoded") == 0 || strcmp(bmode, "graphql") == 0) &&
               (s->body_len > 0 || strcasecmp(meth, "POST") == 0 || strcasecmp(meth, "PUT") == 0 || strcasecmp(meth, "PATCH") == 0)) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, meth);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, s->body_data ? (const char *)s->body_data : "");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)s->body_len);
        r->req_body_bytes = s->body_len;
    }

    CURLcode res = curl_easy_perform(curl);
    if (res == CURLE_ABORTED_BY_CALLBACK || (cancel_flag && *cancel_flag)) {
        r->ok = 0;
        r->cancelled = 1;
        snprintf(r->err_msg, sizeof(r->err_msg), "Request cancelled");
    } else if (res != CURLE_OK) {
        r->ok = 0;
        snprintf(r->err_msg, sizeof(r->err_msg), "%s", curl_easy_strerror(res));
    } else {
        r->ok = 1;
    }

    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r->status);
    if (r->status_text[0] == '\0' && r->status > 0) {
        snprintf(r->status_text, sizeof(r->status_text), "%s", default_status_phrase(r->status));
    }
    const char *eff = NULL, *ct = NULL, *rip = NULL;
    if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff) {
        snprintf(r->effective_url, sizeof(r->effective_url), "%s", eff);
    }
    if (curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ct) == CURLE_OK && ct) {
        snprintf(r->content_type, sizeof(r->content_type), "%s", ct);
    }
    if (curl_easy_getinfo(curl, CURLINFO_PRIMARY_IP, &rip) == CURLE_OK && rip) {
        snprintf(r->remote_ip, sizeof(r->remote_ip), "%s", rip);
    }
    curl_easy_getinfo(curl, CURLINFO_PRIMARY_PORT, &r->remote_port);
    curl_easy_getinfo(curl, CURLINFO_HEADER_SIZE, &r->header_bytes);
    curl_easy_getinfo(curl, CURLINFO_REQUEST_SIZE, &r->req_header_bytes);

    curl_off_t t_dns = 0, t_conn = 0, t_tls = 0, t_ttfb = 0, t_tot = 0;
    curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME_T, &t_dns);
    curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME_T, &t_conn);
    curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME_T, &t_tls);
    curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME_T, &t_ttfb);
    curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME_T, &t_tot);

    r->dns_ms = (double)t_dns / 1000.0;
    r->tcp_ms = t_conn > t_dns ? (double)(t_conn - t_dns) / 1000.0 : 0.0;
    r->tls_ms = t_tls > t_conn ? (double)(t_tls - t_conn) / 1000.0 : 0.0;
    curl_off_t pre_ttfb = t_tls > 0 ? t_tls : (t_conn > 0 ? t_conn : t_dns);
    r->ttfb_ms = t_ttfb > pre_ttfb ? (double)(t_ttfb - pre_ttfb) / 1000.0 : 0.0;
    r->download_ms = t_tot > t_ttfb ? (double)(t_tot - t_ttfb) / 1000.0 : 0.0;
    r->total_ms = (double)t_tot / 1000.0;

    if (mime) curl_mime_free(mime);
    if (hlist) curl_slist_free_all(hlist);
    free(bin_buf);
    curl_easy_cleanup(curl);
    return r;
}

static char *dup_obj_str(LubeVM *vm, LubeValue obj, const char *key, const char *def) {
    LubeValue v;
    if (lube->object_get(vm, obj, key, &v) && lube->kind(v) == LUBE_STR) {
        const char *s = lube->str(v, NULL);
        if (s) return strdup(s);
    }
    return def ? strdup(def) : NULL;
}

static HttpReqSpec *parse_http_spec(LubeVM *vm, int req_id, LubeValue opts) {
    HttpReqSpec *s = (HttpReqSpec *)calloc(1, sizeof(HttpReqSpec));
    if (!s) return NULL;
    s->req_id = req_id;
    s->url = dup_obj_str(vm, opts, "url", "");
    s->method = dup_obj_str(vm, opts, "method", "GET");
    s->body_mode = dup_obj_str(vm, opts, "bodyMode", "none");
    s->binary_file = dup_obj_str(vm, opts, "binaryFile", "");
    s->http_version = dup_obj_str(vm, opts, "httpVersion", "auto");
    s->proxy = dup_obj_str(vm, opts, "proxy", "");
    s->aws_sigv4 = dup_obj_str(vm, opts, "awsSigV4", "");
    s->user_pwd = dup_obj_str(vm, opts, "userPwd", "");
    s->auth_mode = dup_obj_str(vm, opts, "authMode", "basic");
    s->ca_cert = dup_obj_str(vm, opts, "caCertPath", "");
    s->client_cert = dup_obj_str(vm, opts, "clientCertPath", "");
    s->client_key = dup_obj_str(vm, opts, "clientKeyPath", "");
    s->verify_ssl = 1;
    s->follow_redirects = 1;
    s->max_redirects = 10;
    s->timeout_ms = 30000;

    LubeValue v;
    if (lube->object_get(vm, opts, "verifySsl", &v)) s->verify_ssl = lube->truthy(v);
    if (lube->object_get(vm, opts, "followRedirects", &v)) s->follow_redirects = lube->truthy(v);
    if (lube->object_get(vm, opts, "maxRedirects", &v) && lube->kind(v) == LUBE_NUMBER) s->max_redirects = (long)lube->number(v);
    if (lube->object_get(vm, opts, "timeoutMs", &v) && lube->kind(v) == LUBE_NUMBER) s->timeout_ms = (long)lube->number(v);

    if (lube->object_get(vm, opts, "body", &v)) {
        size_t bl = 0;
        const uint8_t *bp = val_bytes_or_str(v, &bl);
        if (bp && bl > 0) {
            s->body_data = (uint8_t *)malloc(bl + 1);
            if (s->body_data) {
                memcpy(s->body_data, bp, bl);
                s->body_data[bl] = 0;
                s->body_len = bl;
            }
        }
    }

    if (lube->object_get(vm, opts, "headers", &v) && lube->kind(v) == LUBE_LIST) {
        size_t nh = lube->list_len(v);
        if (nh > 0) {
            s->headers = (KVPair *)calloc(nh, sizeof(KVPair));
            for (size_t i = 0; i < nh; i++) {
                LubeValue hv = lube->list_get(v, i);
                if (lube->kind(hv) != LUBE_OBJECT) continue;
                LubeValue en;
                if (lube->object_get(vm, hv, "enabled", &en) && !lube->truthy(en)) continue;
                char *k = dup_obj_str(vm, hv, "key", "");
                char *val = dup_obj_str(vm, hv, "value", "");
                if (k && k[0]) {
                    s->headers[s->n_headers].key = k;
                    s->headers[s->n_headers].val = val;
                    s->n_headers++;
                } else {
                    free(k);
                    free(val);
                }
            }
        }
    }

    if (lube->object_get(vm, opts, "formParts", &v) && lube->kind(v) == LUBE_LIST) {
        size_t np = lube->list_len(v);
        if (np > 0) {
            s->parts = (FormPart *)calloc(np, sizeof(FormPart));
            for (size_t i = 0; i < np; i++) {
                LubeValue pv = lube->list_get(v, i);
                if (lube->kind(pv) != LUBE_OBJECT) continue;
                LubeValue en;
                if (lube->object_get(vm, pv, "enabled", &en) && !lube->truthy(en)) continue;
                char *k = dup_obj_str(vm, pv, "key", "");
                if (!k || !k[0]) { free(k); continue; }
                char *tp = dup_obj_str(vm, pv, "type", "text");
                s->parts[s->n_parts].key = k;
                s->parts[s->n_parts].is_file = (tp && strcmp(tp, "file") == 0);
                free(tp);
                s->parts[s->n_parts].val = dup_obj_str(vm, pv, "value", "");
                s->parts[s->n_parts].file_path = dup_obj_str(vm, pv, "filePath", "");
                s->parts[s->n_parts].content_type = dup_obj_str(vm, pv, "contentType", "");
                s->n_parts++;
            }
        }
    }

    return s;
}

static LubeValue resp_data_to_lube(LubeVM *vm, const HttpRespData *r) {
    LubeValue out = lube->new_object(vm);
    lube->object_set(vm, out, "reqId", lube->number_value((double)r->req_id));
    lube->object_set(vm, out, "ok", lube->boolean(r->ok));
    lube->object_set(vm, out, "cancelled", lube->boolean(r->cancelled));
    lube->object_set(vm, out, "error", lube->new_str(vm, r->err_msg, strlen(r->err_msg)));
    lube->object_set(vm, out, "status", lube->number_value((double)r->status));
    lube->object_set(vm, out, "statusText", lube->new_str(vm, r->status_text, strlen(r->status_text)));
    lube->object_set(vm, out, "httpVersion", lube->new_str(vm, r->http_version_used, strlen(r->http_version_used)));
    lube->object_set(vm, out, "effectiveUrl", lube->new_str(vm, r->effective_url, strlen(r->effective_url)));
    lube->object_set(vm, out, "remoteIp", lube->new_str(vm, r->remote_ip, strlen(r->remote_ip)));
    lube->object_set(vm, out, "remotePort", lube->number_value((double)r->remote_port));
    lube->object_set(vm, out, "contentType", lube->new_str(vm, r->content_type, strlen(r->content_type)));

    LubeValue hdrs = lube->new_list(vm);
    for (size_t i = 0; i < r->n_resp_headers; i++) {
        LubeValue ho = lube->new_object(vm);
        lube->object_set(vm, ho, "key", lube->new_str(vm, r->resp_headers[i].key, strlen(r->resp_headers[i].key)));
        lube->object_set(vm, ho, "value", lube->new_str(vm, r->resp_headers[i].val, strlen(r->resp_headers[i].val)));
        lube->list_push(hdrs, ho);
    }
    lube->object_set(vm, out, "headers", hdrs);

    LubeValue scs = lube->new_list(vm);
    for (size_t i = 0; i < r->n_set_cookies; i++) {
        lube->list_push(scs, lube->new_str(vm, r->set_cookies[i], strlen(r->set_cookies[i])));
    }
    lube->object_set(vm, out, "setCookies", scs);

    LubeValue reds = lube->new_list(vm);
    for (size_t i = 0; i < r->n_redirects; i++) {
        lube->list_push(reds, lube->new_str(vm, r->redirects[i], strlen(r->redirects[i])));
    }
    lube->object_set(vm, out, "redirects", reds);

    lube->object_set(vm, out, "rawRequestHeaders",
                     lube->new_str(vm, r->raw_req_headers.data ? r->raw_req_headers.data : "", r->raw_req_headers.len));
    lube->object_set(vm, out, "rawResponseHeaders",
                     lube->new_str(vm, r->raw_resp_headers.data ? r->raw_resp_headers.data : "", r->raw_resp_headers.len));
    lube->object_set(vm, out, "tlsInfo",
                     lube->new_str(vm, r->tls_info.data ? r->tls_info.data : "", r->tls_info.len));

    const uint8_t *bptr = (const uint8_t *)(r->resp_body.data ? r->resp_body.data : "");
    size_t blen = r->resp_body.len;
    int valid_text = is_valid_utf8(bptr, blen);
    int want_b64 = !valid_text || strncasecmp(r->content_type, "image/", 6) == 0 ||
                   strncasecmp(r->content_type, "application/pdf", 15) == 0 ||
                   strncasecmp(r->content_type, "audio/", 6) == 0;

    lube->object_set(vm, out, "isBinary", lube->boolean(!valid_text));
    if (valid_text) {
        lube->object_set(vm, out, "body", lube->new_str(vm, (const char *)bptr, blen));
    } else {
        lube->object_set(vm, out, "body", lube->new_str(vm, "", 0));
    }
    if (want_b64 && blen > 0) {
        char *b64 = (char *)malloc(((blen + 2) / 3) * 4 + 4);
        if (b64) {
            size_t enc_l = base64_enc(bptr, blen, b64);
            lube->object_set(vm, out, "bodyBase64", lube->new_str(vm, b64, enc_l));
            free(b64);
        } else {
            lube->object_set(vm, out, "bodyBase64", lube->new_str(vm, "", 0));
        }
    } else {
        lube->object_set(vm, out, "bodyBase64", lube->new_str(vm, "", 0));
    }

    LubeValue timings = lube->new_object(vm);
    lube->object_set(vm, timings, "dnsMs", lube->number_value(r->dns_ms));
    lube->object_set(vm, timings, "tcpMs", lube->number_value(r->tcp_ms));
    lube->object_set(vm, timings, "tlsMs", lube->number_value(r->tls_ms));
    lube->object_set(vm, timings, "ttfbMs", lube->number_value(r->ttfb_ms));
    lube->object_set(vm, timings, "downloadMs", lube->number_value(r->download_ms));
    lube->object_set(vm, timings, "totalMs", lube->number_value(r->total_ms));
    lube->object_set(vm, out, "timings", timings);

    LubeValue sizes = lube->new_object(vm);
    lube->object_set(vm, sizes, "headerBytes", lube->number_value((double)r->header_bytes));
    lube->object_set(vm, sizes, "bodyBytes", lube->number_value((double)blen));
    lube->object_set(vm, sizes, "requestHeaderBytes", lube->number_value((double)r->req_header_bytes));
    lube->object_set(vm, sizes, "requestBodyBytes", lube->number_value((double)r->req_body_bytes));
    lube->object_set(vm, out, "sizes", sizes);

    return out;
}

static LubeValue fn_http_request(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    if (lube->kind(argv[0]) != LUBE_OBJECT) return lube->error(vm, "http_request(opts) expects Object");
    HttpReqSpec *spec = parse_http_spec(vm, 0, argv[0]);
    if (!spec) return lube->error(vm, "out of memory");
    HttpRespData *resp = execute_http_spec(spec, NULL);
    free_req_spec(spec);
    if (!resp) return lube->error(vm, "http_request failed");
    LubeValue out = resp_data_to_lube(vm, resp);
    free_resp_data(resp);
    return out;
}

typedef struct {
    int slot;
    HttpReqSpec *spec;
} AsyncHttpArg;

static void *http_worker_thread(void *arg) {
    AsyncHttpArg *a = (AsyncHttpArg *)arg;
    HttpRespData *resp = execute_http_spec(a->spec, &g_http_slots[a->slot].cancel);
    free_req_spec(a->spec);

    pthread_mutex_lock(&g_http_mtx);
    g_http_slots[a->slot].active = 0;
    if (resp) {
        if (g_http_done_count < MAX_INFLIGHT_HTTP) {
            g_http_done[g_http_done_count++] = resp;
        } else {
            free_resp_data(resp);
        }
    }
    pthread_mutex_unlock(&g_http_mtx);
    free(a);
    return NULL;
}

static LubeValue fn_http_request_async(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    int req_id = (int)lube->number(argv[0]);
    if (lube->kind(argv[1]) != LUBE_OBJECT) return lube->error(vm, "http_request_async(id, opts) expects Object");

    pthread_mutex_lock(&g_http_mtx);
    int slot = -1;
    for (int i = 0; i < MAX_INFLIGHT_HTTP; i++) {
        if (!g_http_slots[i].active) {
            slot = i;
            g_http_slots[i].active = 1;
            g_http_slots[i].req_id = req_id;
            g_http_slots[i].cancel = 0;
            break;
        }
    }
    pthread_mutex_unlock(&g_http_mtx);
    if (slot < 0) return lube->error(vm, "too many concurrent HTTP requests");

    HttpReqSpec *spec = parse_http_spec(vm, req_id, argv[1]);
    AsyncHttpArg *a = (AsyncHttpArg *)malloc(sizeof(AsyncHttpArg));
    if (!spec || !a) {
        free_req_spec(spec);
        free(a);
        pthread_mutex_lock(&g_http_mtx);
        g_http_slots[slot].active = 0;
        pthread_mutex_unlock(&g_http_mtx);
        return lube->error(vm, "out of memory");
    }
    a->slot = slot;
    a->spec = spec;

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, http_worker_thread, a) != 0) {
        pthread_attr_destroy(&attr);
        free_req_spec(spec);
        free(a);
        pthread_mutex_lock(&g_http_mtx);
        g_http_slots[slot].active = 0;
        pthread_mutex_unlock(&g_http_mtx);
        return lube->boolean(0);
    }
    pthread_attr_destroy(&attr);
    return lube->boolean(1);
}

static LubeValue fn_http_poll(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    (void)argv;
    LubeValue list = lube->new_list(vm);
    pthread_mutex_lock(&g_http_mtx);
    int n = g_http_done_count;
    HttpRespData *local[MAX_INFLIGHT_HTTP];
    for (int i = 0; i < n; i++) local[i] = g_http_done[i];
    g_http_done_count = 0;
    pthread_mutex_unlock(&g_http_mtx);

    for (int i = 0; i < n; i++) {
        LubeValue obj = resp_data_to_lube(vm, local[i]);
        lube->list_push(list, obj);
        free_resp_data(local[i]);
    }
    return list;
}

static LubeValue fn_http_cancel(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm;
    (void)argc;
    int req_id = (int)lube->number(argv[0]);
    int hit = 0;
    pthread_mutex_lock(&g_http_mtx);
    for (int i = 0; i < MAX_INFLIGHT_HTTP; i++) {
        if (g_http_slots[i].active && (req_id == 0 || g_http_slots[i].req_id == req_id)) {
            g_http_slots[i].cancel = 1;
            hit = 1;
        }
    }
    pthread_mutex_unlock(&g_http_mtx);
    return lube->boolean(hit);
}

/* =========================================================================
 * 5. Real-Time Server-Sent Events (SSE) Streaming Client
 * ========================================================================= */
typedef struct {
    int sse_id;
    char *type;       /* "open" | "event" | "error" | "close" */
    char *event_name;
    char *event_id;
    char *data;
    long status;
    double ts_ms;
} SseEv;

#define MAX_SSE_CONNS 16
#define MAX_SSE_EVS 512

typedef struct {
    int used;
    int id;
    volatile int cancel;
    char *url;
    char *method;
    KVPair *headers;
    size_t n_headers;
    char *body;
    int verify_ssl;
    SBuf line_buf;
    SBuf cur_data;
    char cur_event[128];
    char cur_id[128];
    int sent_open;
    long status;
} SseConn;

static pthread_mutex_t g_sse_mtx = PTHREAD_MUTEX_INITIALIZER;
static SseConn g_sse_conns[MAX_SSE_CONNS];
static int g_next_sse_id = 1;
static SseEv g_sse_evs[MAX_SSE_EVS];
static int g_sse_ev_count = 0;

static void push_sse_ev(int sse_id, const char *type, const char *ename, const char *eid, const char *data, long status) {
    pthread_mutex_lock(&g_sse_mtx);
    if (g_sse_ev_count < MAX_SSE_EVS) {
        SseEv *e = &g_sse_evs[g_sse_ev_count++];
        e->sse_id = sse_id;
        e->type = strdup(type ? type : "event");
        e->event_name = strdup(ename && ename[0] ? ename : "message");
        e->event_id = strdup(eid ? eid : "");
        e->data = strdup(data ? data : "");
        e->status = status;
        e->ts_ms = mono_ms();
    }
    pthread_mutex_unlock(&g_sse_mtx);
}

static size_t sse_header_cb(char *buf, size_t sz, size_t nitems, void *ud) {
    size_t n = sz * nitems;
    SseConn *sc = (SseConn *)ud;
    if (n >= 12 && strncasecmp(buf, "HTTP/", 5) == 0) {
        const char *sp = strchr(buf, ' ');
        if (sp) sc->status = strtol(sp + 1, NULL, 10);
        if (sc->status >= 200 && sc->status < 300 && !sc->sent_open) {
            sc->sent_open = 1;
            push_sse_ev(sc->id, "open", "open", "", "", sc->status);
        }
    }
    return n;
}

static void sse_process_line(SseConn *sc, const char *line, size_t len) {
    if (len == 0) {
        /* Dispatch accumulated event */
        if (sc->cur_data.len > 0) {
            if (sc->cur_data.data[sc->cur_data.len - 1] == '\n') {
                sc->cur_data.data[--sc->cur_data.len] = '\0';
            }
            push_sse_ev(sc->id, "event", sc->cur_event, sc->cur_id, sc->cur_data.data, sc->status);
            sc->cur_data.len = 0;
            if (sc->cur_data.data) sc->cur_data.data[0] = '\0';
            sc->cur_event[0] = '\0';
        }
        return;
    }
    if (line[0] == ':') return; /* SSE comment / keep-alive */
    const char *colon = (const char *)memchr(line, ':', len);
    size_t fl = colon ? (size_t)(colon - line) : len;
    const char *vp = colon ? (colon + 1) : (line + len);
    if (colon && vp < line + len && *vp == ' ') vp++;
    size_t vl = (size_t)((line + len) - vp);

    if (fl == 5 && memcmp(line, "event", 5) == 0) {
        if (vl >= sizeof(sc->cur_event)) vl = sizeof(sc->cur_event) - 1;
        memcpy(sc->cur_event, vp, vl);
        sc->cur_event[vl] = '\0';
    } else if (fl == 2 && memcmp(line, "id", 2) == 0) {
        if (vl >= sizeof(sc->cur_id)) vl = sizeof(sc->cur_id) - 1;
        memcpy(sc->cur_id, vp, vl);
        sc->cur_id[vl] = '\0';
    } else if (fl == 4 && memcmp(line, "data", 4) == 0) {
        sbuf_append(&sc->cur_data, vp, vl);
        sbuf_putc(&sc->cur_data, '\n');
    }
}

static size_t sse_write_cb(char *ptr, size_t sz, size_t nmemb, void *ud) {
    size_t n = sz * nmemb;
    SseConn *sc = (SseConn *)ud;
    if (sc->cancel) return 0;
    sbuf_append(&sc->line_buf, ptr, n);

    size_t start = 0;
    while (start < sc->line_buf.len) {
        char *nl = (char *)memchr(sc->line_buf.data + start, '\n', sc->line_buf.len - start);
        if (!nl) break;
        size_t l_end = (size_t)(nl - sc->line_buf.data);
        size_t l_len = l_end - start;
        if (l_len > 0 && sc->line_buf.data[start + l_len - 1] == '\r') l_len--;
        sse_process_line(sc, sc->line_buf.data + start, l_len);
        start = l_end + 1;
    }
    if (start > 0) {
        size_t rem = sc->line_buf.len - start;
        if (rem > 0) memmove(sc->line_buf.data, sc->line_buf.data + start, rem);
        sc->line_buf.len = rem;
        sc->line_buf.data[rem] = '\0';
    }
    return n;
}

static int sse_xfer_cb(void *p, curl_off_t dlt, curl_off_t dln, curl_off_t ult, curl_off_t uln) {
    (void)dlt; (void)dln; (void)ult; (void)uln;
    SseConn *sc = (SseConn *)p;
    return sc->cancel ? 1 : 0;
}

static void *sse_thread_fn(void *arg) {
    SseConn *sc = (SseConn *)arg;
    CURL *curl = curl_easy_init();
    if (!curl) {
        push_sse_ev(sc->id, "error", "error", "", "Failed to init libcurl", 0);
    } else {
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_URL, sc->url ? sc->url : "");
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, sc->verify_ssl ? 1L : 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, sc->verify_ssl ? 2L : 0L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, sse_header_cb);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, sc);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, sse_write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, sc);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, sse_xfer_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, sc);

        if (sc->method && sc->method[0] && strcasecmp(sc->method, "GET") != 0) {
            curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, sc->method);
        }
        if (sc->body && sc->body[0]) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, sc->body);
        }

        struct curl_slist *hl = NULL;
        hl = curl_slist_append(hl, "Accept: text/event-stream");
        hl = curl_slist_append(hl, "Cache-Control: no-cache");
        for (size_t i = 0; i < sc->n_headers; i++) {
            size_t kl = strlen(sc->headers[i].key);
            size_t vl = strlen(sc->headers[i].val);
            char *ln = (char *)malloc(kl + vl + 4);
            if (ln) {
                snprintf(ln, kl + vl + 4, "%s: %s", sc->headers[i].key, sc->headers[i].val);
                hl = curl_slist_append(hl, ln);
                free(ln);
            }
        }
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hl);
        CURLcode rc = curl_easy_perform(curl);
        if (sc->cur_data.len > 0) sse_process_line(sc, "", 0);
        if (rc != CURLE_OK && rc != CURLE_ABORTED_BY_CALLBACK && !sc->cancel) {
            push_sse_ev(sc->id, "error", "error", "", curl_easy_strerror(rc), sc->status);
        }
        push_sse_ev(sc->id, "close", "close", "", "", sc->status);
        curl_slist_free_all(hl);
        curl_easy_cleanup(curl);
    }

    pthread_mutex_lock(&g_sse_mtx);
    free(sc->url); sc->url = NULL;
    free(sc->method); sc->method = NULL;
    for (size_t i = 0; i < sc->n_headers; i++) { free(sc->headers[i].key); free(sc->headers[i].val); }
    free(sc->headers); sc->headers = NULL; sc->n_headers = 0;
    free(sc->body); sc->body = NULL;
    sbuf_free(&sc->line_buf);
    sbuf_free(&sc->cur_data);
    sc->used = 0;
    pthread_mutex_unlock(&g_sse_mtx);
    return NULL;
}

static LubeValue fn_sse_connect(LubeVM *vm, int argc, const LubeValue *argv) {
    const char *url = lube->str(argv[0], NULL);
    if (!url) return lube->error(vm, "sse_connect() expects url");
    const char *method = (argc >= 2 && lube->kind(argv[1]) == LUBE_STR) ? lube->str(argv[1], NULL) : "GET";
    const char *body = (argc >= 4 && lube->kind(argv[3]) == LUBE_STR) ? lube->str(argv[3], NULL) : "";
    int verify_ssl = (argc >= 5) ? lube->truthy(argv[4]) : 1;

    pthread_mutex_lock(&g_sse_mtx);
    int slot = -1;
    for (int i = 0; i < MAX_SSE_CONNS; i++) {
        if (!g_sse_conns[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        pthread_mutex_unlock(&g_sse_mtx);
        return lube->error(vm, "too many active SSE streams");
    }
    SseConn *sc = &g_sse_conns[slot];
    memset(sc, 0, sizeof(*sc));
    sc->used = 1;
    sc->id = g_next_sse_id++;
    sc->url = strdup(url);
    sc->method = strdup(method ? method : "GET");
    sc->body = strdup(body ? body : "");
    sc->verify_ssl = verify_ssl;
    sbuf_init(&sc->line_buf);
    sbuf_init(&sc->cur_data);

    if (argc >= 3 && lube->kind(argv[2]) == LUBE_LIST) {
        size_t nh = lube->list_len(argv[2]);
        if (nh > 0) {
            sc->headers = (KVPair *)calloc(nh, sizeof(KVPair));
            for (size_t i = 0; i < nh; i++) {
                LubeValue hv = lube->list_get(argv[2], i);
                if (lube->kind(hv) != LUBE_OBJECT) continue;
                LubeValue en;
                if (lube->object_get(vm, hv, "enabled", &en) && !lube->truthy(en)) continue;
                char *k = dup_obj_str(vm, hv, "key", "");
                char *v = dup_obj_str(vm, hv, "value", "");
                if (k && k[0]) {
                    sc->headers[sc->n_headers].key = k;
                    sc->headers[sc->n_headers].val = v;
                    sc->n_headers++;
                } else {
                    free(k); free(v);
                }
            }
        }
    }
    int sid = sc->id;
    pthread_mutex_unlock(&g_sse_mtx);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &attr, sse_thread_fn, sc);
    pthread_attr_destroy(&attr);
    return lube->number_value((double)sid);
}

static LubeValue fn_sse_poll(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc; (void)argv;
    LubeValue list = lube->new_list(vm);
    pthread_mutex_lock(&g_sse_mtx);
    int n = g_sse_ev_count;
    SseEv local[MAX_SSE_EVS];
    if (n > 0) memcpy(local, g_sse_evs, (size_t)n * sizeof(SseEv));
    g_sse_ev_count = 0;
    pthread_mutex_unlock(&g_sse_mtx);

    for (int i = 0; i < n; i++) {
        LubeValue o = lube->new_object(vm);
        lube->object_set(vm, o, "sseId", lube->number_value((double)local[i].sse_id));
        lube->object_set(vm, o, "type", lube->new_str(vm, local[i].type, strlen(local[i].type)));
        lube->object_set(vm, o, "eventType", lube->new_str(vm, local[i].event_name, strlen(local[i].event_name)));
        lube->object_set(vm, o, "eventId", lube->new_str(vm, local[i].event_id, strlen(local[i].event_id)));
        lube->object_set(vm, o, "data", lube->new_str(vm, local[i].data, strlen(local[i].data)));
        lube->object_set(vm, o, "status", lube->number_value((double)local[i].status));
        lube->object_set(vm, o, "timestampMs", lube->number_value(local[i].ts_ms));
        lube->list_push(list, o);
        free(local[i].type);
        free(local[i].event_name);
        free(local[i].event_id);
        free(local[i].data);
    }
    return list;
}

static LubeValue fn_sse_close(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm; (void)argc;
    int sid = (int)lube->number(argv[0]);
    int hit = 0;
    pthread_mutex_lock(&g_sse_mtx);
    for (int i = 0; i < MAX_SSE_CONNS; i++) {
        if (g_sse_conns[i].used && (sid == 0 || g_sse_conns[i].id == sid)) {
            g_sse_conns[i].cancel = 1;
            hit = 1;
        }
    }
    pthread_mutex_unlock(&g_sse_mtx);
    return lube->boolean(hit);
}

/* =========================================================================
 * 6. Native Postman `pm.*` JavaScript Sandbox (JavaScriptCore.framework)
 * ========================================================================= */
#if defined(__APPLE__)
static char *js_val_to_cstr(JSContextRef ctx, JSValueRef v) {
    if (!v || JSValueIsUndefined(ctx, v) || JSValueIsNull(ctx, v)) return strdup("");
    JSStringRef js = JSValueToStringCopy(ctx, v, NULL);
    if (!js) return strdup("");
    size_t max_sz = JSStringGetMaximumUTF8CStringSize(js);
    char *buf = (char *)malloc(max_sz + 1);
    if (buf) JSStringGetUTF8CString(js, buf, max_sz + 1);
    JSStringRelease(js);
    return buf ? buf : strdup("");
}

static JSValueRef cstr_to_js_val(JSContextRef ctx, const char *s) {
    JSStringRef js = JSStringCreateWithUTF8CString(s ? s : "");
    JSValueRef v = JSValueMakeString(ctx, js);
    JSStringRelease(js);
    return v;
}

/* Native JS callback: __lpost_crypto(op, key, msg) */
static JSValueRef jsc_crypto_cb(JSContextRef ctx, JSObjectRef fn, JSObjectRef thisObj,
                                size_t argc, const JSValueRef argv[], JSValueRef *exc) {
    (void)fn; (void)thisObj; (void)exc;
    if (argc < 2) return cstr_to_js_val(ctx, "");
    char *op = js_val_to_cstr(ctx, argv[0]);
    char *a1 = js_val_to_cstr(ctx, argv[1]);
    char *a2 = argc >= 3 ? js_val_to_cstr(ctx, argv[2]) : strdup("");
    size_t l1 = strlen(a1), l2 = strlen(a2);
    char out_buf[256] = {0};
    char *dyn_out = NULL;

    if (strcmp(op, "md5_hex") == 0) {
        uint8_t d[16]; compute_md5((const uint8_t *)a1, l1, d); bytes_to_hex(d, 16, out_buf);
    } else if (strcmp(op, "sha1_hex") == 0) {
        uint8_t d[20]; compute_sha1((const uint8_t *)a1, l1, d); bytes_to_hex(d, 20, out_buf);
    } else if (strcmp(op, "sha256_hex") == 0) {
        uint8_t d[32]; compute_sha256((const uint8_t *)a1, l1, d); bytes_to_hex(d, 32, out_buf);
    } else if (strcmp(op, "hmac_sha1_hex") == 0) {
        uint8_t d[20]; compute_hmac_sha1((const uint8_t *)a1, l1, (const uint8_t *)a2, l2, d); bytes_to_hex(d, 20, out_buf);
    } else if (strcmp(op, "hmac_sha1_b64") == 0) {
        uint8_t d[20]; compute_hmac_sha1((const uint8_t *)a1, l1, (const uint8_t *)a2, l2, d); base64_enc(d, 20, out_buf);
    } else if (strcmp(op, "hmac_sha256_hex") == 0) {
        uint8_t d[32]; compute_hmac_sha256((const uint8_t *)a1, l1, (const uint8_t *)a2, l2, d); bytes_to_hex(d, 32, out_buf);
    } else if (strcmp(op, "hmac_sha256_b64") == 0) {
        uint8_t d[32]; compute_hmac_sha256((const uint8_t *)a1, l1, (const uint8_t *)a2, l2, d); base64_enc(d, 32, out_buf);
    } else if (strcmp(op, "b64_enc") == 0) {
        dyn_out = (char *)malloc(((l1 + 2) / 3) * 4 + 4);
        if (dyn_out) base64_enc((const uint8_t *)a1, l1, dyn_out);
    } else if (strcmp(op, "b64_dec") == 0) {
        size_t dl = 0;
        uint8_t *dec = base64_dec(a1, l1, &dl);
        if (dec) dyn_out = (char *)dec;
    }

    free(op); free(a1); free(a2);
    JSValueRef res = cstr_to_js_val(ctx, dyn_out ? dyn_out : out_buf);
    free(dyn_out);
    return res;
}

/* Native JS callback: __lpost_send_req(url, method, headersJson, body) -> responseJson */
static JSValueRef jsc_send_req_cb(JSContextRef ctx, JSObjectRef fn, JSObjectRef thisObj,
                                  size_t argc, const JSValueRef argv[], JSValueRef *exc) {
    (void)fn; (void)thisObj; (void)exc;
    if (argc < 1) return cstr_to_js_val(ctx, "{\"ok\":false,\"error\":\"missing url\"}");
    char *url = js_val_to_cstr(ctx, argv[0]);
    char *method = argc >= 2 ? js_val_to_cstr(ctx, argv[1]) : strdup("GET");
    char *hdrs_raw = argc >= 3 ? js_val_to_cstr(ctx, argv[2]) : strdup("");
    char *body = argc >= 4 ? js_val_to_cstr(ctx, argv[3]) : strdup("");

    HttpReqSpec *s = (HttpReqSpec *)calloc(1, sizeof(HttpReqSpec));
    s->url = url;
    s->method = method;
    s->verify_ssl = 1;
    s->follow_redirects = 1;
    s->max_redirects = 5;
    s->timeout_ms = 15000;
    if (body && body[0]) {
        s->body_mode = strdup("raw");
        s->body_len = strlen(body);
        s->body_data = (uint8_t *)body;
    } else {
        s->body_mode = strdup("none");
        free(body);
    }
    /* hdrs_raw is newline-separated "Key: Value" lines */
    if (hdrs_raw && hdrs_raw[0]) {
        size_t cap = 16;
        s->headers = (KVPair *)calloc(cap, sizeof(KVPair));
        char *savep = NULL;
        char *ln = strtok_r(hdrs_raw, "\n", &savep);
        while (ln) {
            char *col = strchr(ln, ':');
            if (col && s->n_headers < cap) {
                *col = '\0';
                char *vp = col + 1;
                while (*vp == ' ') vp++;
                s->headers[s->n_headers].key = strdup(ln);
                s->headers[s->n_headers].val = strdup(vp);
                s->n_headers++;
            }
            ln = strtok_r(NULL, "\n", &savep);
        }
    }
    free(hdrs_raw);

    HttpRespData *r = execute_http_spec(s, NULL);
    free_req_spec(s);

    SBuf jb;
    sbuf_init(&jb);
    if (!r) {
        sbuf_puts(&jb, "{\"ok\":false,\"code\":0,\"status\":\"\",\"body\":\"\",\"headers\":[]}");
    } else {
        char head_num[128];
        snprintf(head_num, sizeof(head_num), "{\"ok\":%s,\"code\":%ld,\"responseTime\":%.2f,\"status\":",
                 r->ok ? "true" : "false", r->status, r->total_ms);
        sbuf_puts(&jb, head_num);
        json_escape_str(&jb, r->status_text, strlen(r->status_text));
        sbuf_puts(&jb, ",\"error\":");
        json_escape_str(&jb, r->err_msg, strlen(r->err_msg));
        sbuf_puts(&jb, ",\"body\":");
        json_escape_str(&jb, r->resp_body.data ? r->resp_body.data : "", r->resp_body.len);
        sbuf_puts(&jb, ",\"headers\":[");
        for (size_t i = 0; i < r->n_resp_headers; i++) {
            if (i > 0) sbuf_putc(&jb, ',');
            sbuf_puts(&jb, "{\"key\":");
            json_escape_str(&jb, r->resp_headers[i].key, strlen(r->resp_headers[i].key));
            sbuf_puts(&jb, ",\"value\":");
            json_escape_str(&jb, r->resp_headers[i].val, strlen(r->resp_headers[i].val));
            sbuf_putc(&jb, '}');
        }
        sbuf_puts(&jb, "]}");
        free_resp_data(r);
    }
    JSValueRef res = cstr_to_js_val(ctx, jb.data ? jb.data : "{}");
    sbuf_free(&jb);
    return res;
}

static const char *PM_BOOTSTRAP_JS =
"(function(ctx){\n"
"  const logs = [];\n"
"  const tests = [];\n"
"  let visualizer = null;\n"
"  let nextRequest = undefined;\n"
"  const fmtArg = (a) => { if (typeof a === 'string') return a; try { return JSON.stringify(a); } catch(_) { return String(a); } };\n"
"  globalThis.console = {\n"
"    log: (...a) => logs.push({level:'log', message: a.map(fmtArg).join(' ')}),\n"
"    info: (...a) => logs.push({level:'info', message: a.map(fmtArg).join(' ')}),\n"
"    warn: (...a) => logs.push({level:'warn', message: a.map(fmtArg).join(' ')}),\n"
"    error: (...a) => logs.push({level:'error', message: a.map(fmtArg).join(' ')})\n"
"  };\n"
"  globalThis.btoa = (s) => __lpost_crypto('b64_enc', String(s), '');\n"
"  globalThis.atob = (s) => __lpost_crypto('b64_dec', String(s), '');\n"
"  const mkWord = (hex, b64) => ({ toString: (enc) => (enc === 'base64' ? b64 : hex), _hex: hex, _b64: b64 });\n"
"  globalThis.CryptoJS = {\n"
"    enc: { Base64: 'base64', Hex: 'hex', Utf8: { parse: (s) => String(s), stringify: (s) => String(s) } },\n"
"    MD5: (m) => mkWord(__lpost_crypto('md5_hex', String(m), ''), ''),\n"
"    SHA1: (m) => mkWord(__lpost_crypto('sha1_hex', String(m), ''), ''),\n"
"    SHA256: (m) => mkWord(__lpost_crypto('sha256_hex', String(m), ''), ''),\n"
"    HmacSHA1: (m, k) => mkWord(__lpost_crypto('hmac_sha1_hex', String(k), String(m)), __lpost_crypto('hmac_sha1_b64', String(k), String(m))),\n"
"    HmacSHA256: (m, k) => mkWord(__lpost_crypto('hmac_sha256_hex', String(k), String(m)), __lpost_crypto('hmac_sha256_b64', String(k), String(m)))\n"
"  };\n"
"  const randHex = (n) => { let s=''; for(let i=0;i<n;i++) s+='0123456789abcdef'[Math.floor(Math.random()*16)]; return s; };\n"
"  const dynVar = (name) => {\n"
"    switch(name){\n"
"      case '$guid': case '$randomUUID': return randHex(8)+'-'+randHex(4)+'-4'+randHex(3)+'-a'+randHex(3)+'-'+randHex(12);\n"
"      case '$timestamp': return String(Math.floor(Date.now()/1000));\n"
"      case '$isoTimestamp': return new Date().toISOString();\n"
"      case '$randomInt': return String(Math.floor(Math.random()*1000));\n"
"      case '$randomBoolean': return String(Math.random() >= 0.5);\n"
"      case '$randomEmail': return 'user_'+randHex(5)+'@example.com';\n"
"      case '$randomFullName': return ['Ada Lovelace','Grace Hopper','Linus Torvalds','Margaret Hamilton','Ken Thompson'][Math.floor(Math.random()*5)];\n"
"      case '$randomAlphaNumeric': return randHex(1)[0];\n"
"      case '$randomColor': return '#'+randHex(6);\n"
"      case '$randomIP': return [1,2,3,4].map(()=>Math.floor(Math.random()*254)+1).join('.');\n"
"      default: return undefined;\n"
"    }\n"
"  };\n"
"  const envObj = Object.assign({}, ctx.environment || {});\n"
"  const colObj = Object.assign({}, ctx.collectionVariables || {});\n"
"  const glbObj = Object.assign({}, ctx.globals || {});\n"
"  const locObj = Object.assign({}, ctx.variables || {});\n"
"  const vltObj = Object.assign({}, ctx.vault || {});\n"
"  const resolveVar = (k) => {\n"
"    if (k.startsWith('$')) { const d = dynVar(k); if (d !== undefined) return d; }\n"
"    if (k.startsWith('vault:')) { const vk = k.slice(6); if (vk in vltObj) return vltObj[vk]; }\n"
"    if (k in locObj) return locObj[k];\n"
"    if (k in envObj) return envObj[k];\n"
"    if (k in colObj) return colObj[k];\n"
"    if (k in glbObj) return glbObj[k];\n"
"    return undefined;\n"
"  };\n"
"  const replaceVars = (str) => String(str == null ? '' : str).replace(/\\{\\{\\s*([^}]+?)\\s*\\}\\}/g, (m, k) => {\n"
"    const v = resolveVar(k); return v !== undefined ? String(v) : m;\n"
"  });\n"
"  const mkScope = (store, fallbackFn) => ({\n"
"    get: (k) => (k in store) ? store[k] : (fallbackFn ? fallbackFn(k) : undefined),\n"
"    set: (k, v) => { store[String(k)] = v == null ? '' : (typeof v === 'object' ? JSON.stringify(v) : String(v)); },\n"
"    unset: (k) => { delete store[String(k)]; },\n"
"    has: (k) => (k in store) || (fallbackFn ? fallbackFn(k) !== undefined : false),\n"
"    clear: () => { for (const k of Object.keys(store)) delete store[k]; },\n"
"    toObject: () => Object.assign({}, store),\n"
"    replaceIn: (s) => replaceVars(s)\n"
"  });\n"
"  const deepEq = (a, b) => {\n"
"    if (a === b) return true;\n"
"    if (a && b && typeof a === 'object' && typeof b === 'object') {\n"
"      if (Array.isArray(a) !== Array.isArray(b)) return false;\n"
"      const ka = Object.keys(a), kb = Object.keys(b);\n"
"      if (ka.length !== kb.length) return false;\n"
"      return ka.every(k => deepEq(a[k], b[k]));\n"
"    }\n"
"    return false;\n"
"  };\n"
"  const mkExpect = (actual, neg) => {\n"
"    const chk = (cond, msg) => { if (neg ? cond : !cond) throw new Error(msg); return api; };\n"
"    const typeOf = (v) => v === null ? 'null' : (Array.isArray(v) ? 'array' : typeof v);\n"
"    const api = {\n"
"      get to() { return api; },\n"
"      get be() { return api; },\n"
"      get been() { return api; },\n"
"      get is() { return api; },\n"
"      get that() { return api; },\n"
"      get which() { return api; },\n"
"      get and() { return api; },\n"
"      get has() { return api; },\n"
"      get have() { return api; },\n"
"      get with() { return api; },\n"
"      get at() { return api; },\n"
"      get of() { return api; },\n"
"      get deep() { return api; },\n"
"      get not() { return mkExpect(actual, !neg); },\n"
"      get ok() { return chk(Boolean(actual), 'expected ' + fmtArg(actual) + (neg?' not':'') + ' to be truthy'); },\n"
"      get true() { return chk(actual === true, 'expected ' + fmtArg(actual) + ' to be true'); },\n"
"      get false() { return chk(actual === false, 'expected ' + fmtArg(actual) + ' to be false'); },\n"
"      get null() { return chk(actual === null, 'expected ' + fmtArg(actual) + ' to be null'); },\n"
"      get undefined() { return chk(actual === undefined, 'expected ' + fmtArg(actual) + ' to be undefined'); },\n"
"      get exist() { return chk(actual !== null && actual !== undefined, 'expected value to exist'); },\n"
"      get empty() {\n"
"        const emp = actual == null ? true : (typeof actual === 'string' || Array.isArray(actual) ? actual.length === 0 : Object.keys(actual).length === 0);\n"
"        return chk(emp, 'expected ' + fmtArg(actual) + ' to be empty');\n"
"      },\n"
"      equal: (exp) => chk(actual === exp || deepEq(actual, exp), 'expected ' + fmtArg(actual) + (neg?' not':'') + ' to equal ' + fmtArg(exp)),\n"
"      eql: (exp) => chk(deepEq(actual, exp), 'expected ' + fmtArg(actual) + (neg?' not':'') + ' to deeply equal ' + fmtArg(exp)),\n"
"      eq: (exp) => chk(actual === exp, 'expected ' + fmtArg(actual) + ' === ' + fmtArg(exp)),\n"
"      a: (t) => chk(typeOf(actual) === String(t).toLowerCase(), 'expected ' + fmtArg(actual) + ' to be a ' + t),\n"
"      an: (t) => chk(typeOf(actual) === String(t).toLowerCase(), 'expected ' + fmtArg(actual) + ' to be an ' + t),\n"
"      above: (n) => chk(Number(actual) > n, 'expected ' + actual + ' > ' + n),\n"
"      gt: (n) => chk(Number(actual) > n, 'expected ' + actual + ' > ' + n),\n"
"      greaterThan: (n) => chk(Number(actual) > n, 'expected ' + actual + ' > ' + n),\n"
"      below: (n) => chk(Number(actual) < n, 'expected ' + actual + ' < ' + n),\n"
"      lt: (n) => chk(Number(actual) < n, 'expected ' + actual + ' < ' + n),\n"
"      lessThan: (n) => chk(Number(actual) < n, 'expected ' + actual + ' < ' + n),\n"
"      least: (n) => chk(Number(actual) >= n, 'expected ' + actual + ' >= ' + n),\n"
"      gte: (n) => chk(Number(actual) >= n, 'expected ' + actual + ' >= ' + n),\n"
"      most: (n) => chk(Number(actual) <= n, 'expected ' + actual + ' <= ' + n),\n"
"      lte: (n) => chk(Number(actual) <= n, 'expected ' + actual + ' <= ' + n),\n"
"      within: (lo, hi) => chk(Number(actual) >= lo && Number(actual) <= hi, 'expected ' + actual + ' within ' + lo + '..' + hi),\n"
"      oneOf: (arr) => chk(Array.isArray(arr) && arr.includes(actual), 'expected ' + fmtArg(actual) + ' in ' + fmtArg(arr)),\n"
"      match: (re) => chk(re.test(String(actual)), 'expected ' + fmtArg(actual) + ' to match ' + re),\n"
"      lengthOf: (n) => chk(actual != null && actual.length === n, 'expected length ' + (actual&&actual.length) + ' to be ' + n),\n"
"      include: (sub) => {\n"
"        let ok = false;\n"
"        if (typeof actual === 'string' || Array.isArray(actual)) ok = actual.includes(sub);\n"
"        else if (actual && typeof actual === 'object' && sub && typeof sub === 'object') ok = Object.keys(sub).every(k => deepEq(actual[k], sub[k]));\n"
"        return chk(ok, 'expected ' + fmtArg(actual) + ' to include ' + fmtArg(sub));\n"
"      },\n"
"      property: (prop, val) => {\n"
"        const hasP = actual != null && Object.prototype.hasOwnProperty.call(Object(actual), prop);\n"
"        chk(hasP, 'expected ' + fmtArg(actual) + ' to have property ' + prop);\n"
"        if (arguments.length >= 2 && val !== undefined && !neg) chk(deepEq(actual[prop], val), 'expected property ' + prop + ' to equal ' + fmtArg(val));\n"
"        return mkExpect(hasP ? actual[prop] : undefined, neg);\n"
"      },\n"
"      keys: (...ks) => {\n"
"        const list = Array.isArray(ks[0]) ? ks[0] : ks;\n"
"        const ok = actual != null && list.every(k => k in Object(actual));\n"
"        return chk(ok, 'expected keys ' + fmtArg(list));\n"
"      }\n"
"    };\n"
"    api.contains = api.contain = api.includes = api.include;\n"
"    return api;\n"
"  };\n"
"  const reqHdrs = Array.isArray(ctx.request && ctx.request.headers) ? ctx.request.headers.map(h => Object.assign({}, h)) : [];\n"
"  const reqObj = {\n"
"    url: String((ctx.request && ctx.request.url) || ''),\n"
"    method: String((ctx.request && ctx.request.method) || 'GET'),\n"
"    body: (ctx.request && ctx.request.body) || '',\n"
"    headers: {\n"
"      all: () => reqHdrs,\n"
"      get: (k) => { const f = reqHdrs.find(h => h.key.toLowerCase() === String(k).toLowerCase()); return f ? f.value : undefined; },\n"
"      has: (k) => reqHdrs.some(h => h.key.toLowerCase() === String(k).toLowerCase()),\n"
"      add: (h) => { if (h && h.key) reqHdrs.push({key: String(h.key), value: String(h.value || ''), enabled: true}); },\n"
"      upsert: (h) => {\n"
"        if (!h || !h.key) return;\n"
"        const idx = reqHdrs.findIndex(x => x.key.toLowerCase() === String(h.key).toLowerCase());\n"
"        if (idx >= 0) reqHdrs[idx].value = String(h.value || '');\n"
"        else reqHdrs.push({key: String(h.key), value: String(h.value || ''), enabled: true});\n"
"      },\n"
"      remove: (k) => {\n"
"        for (let i = reqHdrs.length - 1; i >= 0; i--) if (reqHdrs[i].key.toLowerCase() === String(k).toLowerCase()) reqHdrs.splice(i, 1);\n"
"      }\n"
"    }\n"
"  };\n"
"  let respObj = undefined;\n"
"  if (ctx.response) {\n"
"    const r = ctx.response;\n"
"    const rh = Array.isArray(r.headers) ? r.headers : [];\n"
"    const getH = (k) => { const f = rh.find(h => h.key.toLowerCase() === String(k).toLowerCase()); return f ? f.value : undefined; };\n"
"    const bodyStr = String(r.body == null ? '' : r.body);\n"
"    respObj = {\n"
"      code: Number(r.status || r.code || 0),\n"
"      status: String(r.statusText || r.status || ''),\n"
"      responseTime: Number((r.timings && r.timings.totalMs) || r.responseTime || 0),\n"
"      responseSize: Number((r.sizes && r.sizes.bodyBytes) || bodyStr.length),\n"
"      headers: { get: getH, has: (k) => getH(k) !== undefined, all: () => rh },\n"
"      text: () => bodyStr,\n"
"      json: () => JSON.parse(bodyStr),\n"
"      to: {\n"
"        have: {\n"
"          status: (s) => { if (typeof s === 'number' ? respObj.code !== s : respObj.status !== s) throw new Error('expected status ' + s + ' but got ' + respObj.code + ' ' + respObj.status); },\n"
"          header: (k, v) => { const hv = getH(k); if (hv === undefined) throw new Error('missing header ' + k); if (v !== undefined && hv !== v) throw new Error('expected header ' + k + '=' + v + ', got ' + hv); },\n"
"          jsonBody: (path, val) => {\n"
"            const j = respObj.json();\n"
"            if (!path) return;\n"
"            const cur = String(path).split('.').reduce((o, p) => (o == null ? undefined : o[p]), j);\n"
"            if (cur === undefined) throw new Error('jsonBody missing path ' + path);\n"
"            if (val !== undefined && !deepEq(cur, val)) throw new Error('expected ' + path + '=' + fmtArg(val) + ', got ' + fmtArg(cur));\n"
"          }\n"
"        },\n"
"        be: {\n"
"          get ok() { if (respObj.code < 200 || respObj.code >= 300) throw new Error('expected 2xx status, got ' + respObj.code); return true; },\n"
"          get clientError() { if (respObj.code < 400 || respObj.code >= 500) throw new Error('expected 4xx status'); return true; },\n"
"          get serverError() { if (respObj.code < 500) throw new Error('expected 5xx status'); return true; },\n"
"          get json() { JSON.parse(bodyStr); return true; },\n"
"          get withBody() { if (!bodyStr.length) throw new Error('expected non-empty body'); return true; }\n"
"        }\n"
"      }\n"
"    };\n"
"  }\n"
"  const renderTpl = (tpl, data) => {\n"
"    let out = String(tpl || '');\n"
"    const d = data || {};\n"
"    out = out.replace(/\\{\\{#each\\s+([a-zA-Z0-9_.]+)\\}\\}([\\s\\S]*?)\\{\\{\\/each\\}\\}/g, (_, key, inner) => {\n"
"      const arr = key === 'this' ? d : key.split('.').reduce((o, k) => (o ? o[k] : undefined), d);\n"
"      if (!Array.isArray(arr)) return '';\n"
"      return arr.map((item, idx) => inner.replace(/\\{\\{\\s*([a-zA-Z0-9_.@]+)\\s*\\}\\}/g, (m, f) => {\n"
"        if (f === '@index') return String(idx);\n"
"        if (f === 'this') return String(item);\n"
"        const v = f.split('.').reduce((o, k) => (o != null ? o[k] : undefined), item);\n"
"        return v !== undefined ? String(v) : '';\n"
"      })).join('');\n"
"    });\n"
"    out = out.replace(/\\{\\{\\s*([a-zA-Z0-9_.]+)\\s*\\}\\}/g, (m, f) => {\n"
"      const v = f.split('.').reduce((o, k) => (o != null ? o[k] : undefined), d);\n"
"      return v !== undefined ? String(v) : '';\n"
"    });\n"
"    return out;\n"
"  };\n"
"  globalThis.pm = {\n"
"    info: Object.assign({eventName: ctx.phase || 'test', iteration: 0, iterationCount: 1, requestName: '', requestId: ''}, ctx.info || {}),\n"
"    environment: mkScope(envObj),\n"
"    collectionVariables: mkScope(colObj),\n"
"    globals: mkScope(glbObj),\n"
"    vault: { get: (k) => vltObj[k], has: (k) => (k in vltObj) },\n"
"    variables: mkScope(locObj, resolveVar),\n"
"    request: reqObj,\n"
"    response: respObj,\n"
"    expect: (v) => mkExpect(v, false),\n"
"    test: (name, fn) => {\n"
"      const t0 = Date.now();\n"
"      try { fn(); tests.push({name: String(name), passed: true, error: '', durationMs: Date.now() - t0}); }\n"
"      catch (e) { tests.push({name: String(name), passed: false, error: String((e && e.message) || e), durationMs: Date.now() - t0}); }\n"
"    },\n"
"    visualizer: {\n"
"      set: (tpl, data) => { visualizer = { template: String(tpl || ''), data: data || {}, html: renderTpl(tpl, data || {}) }; },\n"
"      clear: () => { visualizer = null; }\n"
"    },\n"
"    execution: { setNextRequest: (n) => { nextRequest = (n === null ? '__STOP__' : String(n)); } },\n"
"    sendRequest: (req, cb) => {\n"
"      let url = '', method = 'GET', hdrLines = '', body = '';\n"
"      if (typeof req === 'string') { url = replaceVars(req); }\n"
"      else if (req && typeof req === 'object') {\n"
"        url = replaceVars(typeof req.url === 'string' ? req.url : (req.url && req.url.raw) || '');\n"
"        method = String(req.method || 'GET').toUpperCase();\n"
"        if (Array.isArray(req.header)) hdrLines = req.header.map(h => h.key + ': ' + replaceVars(h.value)).join('\\n');\n"
"        else if (req.header && typeof req.header === 'object') hdrLines = Object.entries(req.header).map(([k,v]) => k + ': ' + replaceVars(v)).join('\\n');\n"
"        if (req.body) {\n"
"          if (typeof req.body === 'string') body = req.body;\n"
"          else if (req.body.raw) body = req.body.raw;\n"
"          else if (req.body.urlencoded) body = req.body.urlencoded.map(p => encodeURIComponent(p.key)+'='+encodeURIComponent(p.value)).join('&');\n"
"        }\n"
"      }\n"
"      const rawJson = __lpost_send_req(url, method, hdrLines, body);\n"
"      const parsed = JSON.parse(rawJson);\n"
"      const sr = {\n"
"        code: parsed.code, status: parsed.status, responseTime: parsed.responseTime,\n"
"        headers: { get: (k) => { const f = (parsed.headers||[]).find(h => h.key.toLowerCase() === String(k).toLowerCase()); return f ? f.value : undefined; } },\n"
"        text: () => parsed.body,\n"
"        json: () => JSON.parse(parsed.body)\n"
"      };\n"
"      if (typeof cb === 'function') cb(parsed.ok ? null : new Error(parsed.error || 'sendRequest failed'), sr);\n"
"      return sr;\n"
"    }\n"
"  };\n"
"  globalThis.postman = {\n"
"    setNextRequest: (n) => globalThis.pm.execution.setNextRequest(n),\n"
"    setEnvironmentVariable: (k, v) => globalThis.pm.environment.set(k, v),\n"
"    getEnvironmentVariable: (k) => globalThis.pm.environment.get(k),\n"
"    setGlobalVariable: (k, v) => globalThis.pm.globals.set(k, v),\n"
"    getGlobalVariable: (k) => globalThis.pm.globals.get(k)\n"
"  };\n"
"  globalThis.tests = {};\n"
"  globalThis.__lpost_finalize = (scriptErr) => {\n"
"    for (const [k, v] of Object.entries(globalThis.tests || {})) {\n"
"      tests.push({name: k, passed: Boolean(v), error: v ? '' : 'Expected tests[\"' + k + '\"] to be truthy', durationMs: 0});\n"
"    }\n"
"    return JSON.stringify({\n"
"      ok: !scriptErr,\n"
"      error: scriptErr || '',\n"
"      environment: envObj,\n"
"      collectionVariables: colObj,\n"
"      globals: glbObj,\n"
"      variables: locObj,\n"
"      request: { url: reqObj.url, method: reqObj.method, body: reqObj.body, headers: reqHdrs },\n"
"      tests: tests,\n"
"      logs: logs,\n"
"      visualizer: visualizer || false,\n"
"      nextRequest: nextRequest === undefined ? '' : nextRequest\n"
"    });\n"
"  };\n"
"})";

static LubeValue fn_pm_run_script(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    const char *user_js = lube->str(argv[0], NULL);
    if (!user_js) return lube->error(vm, "pm_run_script(script, ctx) expects str");

    SBuf ctx_json;
    sbuf_init(&ctx_json);
    if (lube->kind(argv[1]) == LUBE_STR) {
        const char *cs = lube->str(argv[1], NULL);
        sbuf_puts(&ctx_json, cs && cs[0] ? cs : "{}");
    } else {
        json_write_val(vm, &ctx_json, argv[1], 0, 0);
    }

    JSGlobalContextRef jctx = JSGlobalContextCreate(NULL);
    JSObjectRef global = JSContextGetGlobalObject(jctx);

    JSStringRef n_crypto = JSStringCreateWithUTF8CString("__lpost_crypto");
    JSObjectSetProperty(jctx, global, n_crypto, JSObjectMakeFunctionWithCallback(jctx, n_crypto, jsc_crypto_cb), 0, NULL);
    JSStringRelease(n_crypto);

    JSStringRef n_sreq = JSStringCreateWithUTF8CString("__lpost_send_req");
    JSObjectSetProperty(jctx, global, n_sreq, JSObjectMakeFunctionWithCallback(jctx, n_sreq, jsc_send_req_cb), 0, NULL);
    JSStringRelease(n_sreq);

    SBuf boot;
    sbuf_init(&boot);
    sbuf_puts(&boot, PM_BOOTSTRAP_JS);
    sbuf_putc(&boot, '(');
    sbuf_puts(&boot, ctx_json.data ? ctx_json.data : "{}");
    sbuf_puts(&boot, ");");
    sbuf_free(&ctx_json);

    JSValueRef exc = NULL;
    JSStringRef js_boot = JSStringCreateWithUTF8CString(boot.data ? boot.data : "");
    JSEvaluateScript(jctx, js_boot, NULL, NULL, 1, &exc);
    JSStringRelease(js_boot);
    sbuf_free(&boot);

    char *err_str = NULL;
    if (exc) {
        err_str = js_val_to_cstr(jctx, exc);
        exc = NULL;
    } else {
        JSStringRef js_user = JSStringCreateWithUTF8CString(user_js);
        JSEvaluateScript(jctx, js_user, NULL, NULL, 1, &exc);
        JSStringRelease(js_user);
        if (exc) {
            err_str = js_val_to_cstr(jctx, exc);
            exc = NULL;
        }
    }

    SBuf fin_call;
    sbuf_init(&fin_call);
    sbuf_puts(&fin_call, "__lpost_finalize(");
    if (err_str && err_str[0]) json_escape_str(&fin_call, err_str, strlen(err_str));
    else sbuf_puts(&fin_call, "''");
    sbuf_puts(&fin_call, ");");
    free(err_str);

    JSStringRef js_fin = JSStringCreateWithUTF8CString(fin_call.data);
    JSValueRef fin_val = JSEvaluateScript(jctx, js_fin, NULL, NULL, 1, NULL);
    JSStringRelease(js_fin);
    sbuf_free(&fin_call);

    char *out_json = js_val_to_cstr(jctx, fin_val);
    JSGlobalContextRelease(jctx);

    LubeValue fb = lube->new_object(vm);
    LubeValue parsed = parse_json_cstr(vm, out_json, strlen(out_json), 1, fb);
    lube->release(fb);
    free(out_json);
    return parsed;
}
#else
static LubeValue fn_ws_client_connect(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm; (void)argc; (void)argv; return lube->number_value(-1);
}
static LubeValue fn_ws_client_send(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm; (void)argc; (void)argv; return lube->boolean(0);
}
static LubeValue fn_ws_client_poll(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc; (void)argv; return lube->new_list(vm);
}
static LubeValue fn_ws_client_close(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm; (void)argc; (void)argv; return lube->boolean(0);
}
static LubeValue fn_pm_run_script(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    LubeValue out = lube->new_object(vm);
    lube->object_set(vm, out, "ok", lube->boolean(1));
    lube->object_set(vm, out, "error", lube->new_str(vm, "", 0));
    lube->object_set(vm, out, "tests", lube->new_list(vm));
    lube->object_set(vm, out, "logs", lube->new_list(vm));
    lube->object_set(vm, out, "visualizerHtml", lube->new_str(vm, "", 0));
    if (argc >= 2 && lube->kind(argv[1]) == LUBE_OBJECT) {
        LubeValue env_v, glob_v, col_v;
        if (lube->object_get(vm, argv[1], "environment", &env_v)) lube->object_set(vm, out, "environment", env_v);
        if (lube->object_get(vm, argv[1], "globals", &glob_v)) lube->object_set(vm, out, "globals", glob_v);
        if (lube->object_get(vm, argv[1], "collectionVariables", &col_v)) lube->object_set(vm, out, "collectionVariables", col_v);
    }
    return out;
}
#endif /* __APPLE__ */

/* =========================================================================
 * 7. Native macOS Desktop Window + WKWebView + WebSocket Client (Foundation)
 * ========================================================================= */
typedef struct {
    char *kind;
    char *data;
    int win_id;
} NativeEv;

#define MAX_NATIVE_EVS 512
static NativeEv ev_queue[MAX_NATIVE_EVS];
static int ev_count = 0;

static void push_native_ev(const char *kind, const char *data, int win_id) {
    lube->lock_acquire(ev_lock);
    if (ev_count < MAX_NATIVE_EVS) {
        ev_queue[ev_count].kind = strdup(kind ? kind : "");
        ev_queue[ev_count].data = strdup(data ? data : "");
        ev_queue[ev_count].win_id = win_id;
        ev_count++;
    }
    lube->lock_release(ev_lock);
}

#if defined(__APPLE__)
typedef struct { double x, y; } CPoint;
typedef struct { double w, h; } CSize;
typedef struct { CPoint origin; CSize size; } CRect;

#define SEND(fn_type) ((fn_type)objc_msgSend)
static SEL sel(const char *s) { return sel_registerName(s); }
static id cls(const char *c) { return (id)objc_getClass(c); }
static id send_id(id o, const char *s) { return SEND(id(*)(id, SEL))(o, sel(s)); }
static void send_void(id o, const char *s) { SEND(void (*)(id, SEL))(o, sel(s)); }
static void send_obj(id o, const char *s, id a) { SEND(void (*)(id, SEL, id))(o, sel(s), a); }
static void send_bool(id o, const char *s, int b) { SEND(void (*)(id, SEL, signed char))(o, sel(s), (signed char)b); }
static unsigned long get_ulong(id o, const char *s) { return SEND(unsigned long (*)(id, SEL))(o, sel(s)); }

static void *(*ar_push)(void);
static void (*ar_pop)(void *);
static id *ns_default_loop_mode;

static id ns_str(const char *utf8) {
    if (!utf8) utf8 = "";
    id s = SEND(id(*)(id, SEL, const char *))(cls("NSString"), sel("stringWithUTF8String:"), utf8);
    return s ? s : SEND(id(*)(id, SEL, const char *))(cls("NSString"), sel("stringWithUTF8String:"), "");
}

static const char *utf8_of(id ns) {
    if (!ns) return "";
    const char *s = SEND(const char *(*)(id, SEL))(ns, sel("UTF8String"));
    return s ? s : "";
}

/* ---- Real-Time WebSocket Client via Foundation NSURLSessionWebSocketTask ---- */
typedef struct {
    int ws_id;
    char *type; /* "open" | "message" | "error" | "close" */
    char *data;
    int is_binary;
    double ts_ms;
} WsCliEv;

#define MAX_WS_CLIENTS 16
#define MAX_WS_EVS 512

static pthread_mutex_t g_ws_mtx = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int used;
    int id;
    id task;
} g_ws_clients[MAX_WS_CLIENTS];
static int g_next_ws_id = 1;
static WsCliEv g_ws_evs[MAX_WS_EVS];
static int g_ws_ev_count = 0;

static void push_ws_ev(int ws_id, const char *type, const char *data, int is_bin) {
    pthread_mutex_lock(&g_ws_mtx);
    if (g_ws_ev_count < MAX_WS_EVS) {
        WsCliEv *e = &g_ws_evs[g_ws_ev_count++];
        e->ws_id = ws_id;
        e->type = strdup(type ? type : "message");
        e->data = strdup(data ? data : "");
        e->is_binary = is_bin;
        e->ts_ms = mono_ms();
    }
    pthread_mutex_unlock(&g_ws_mtx);
}

static void ws_arm_receive(int slot, int ws_id, id task) {
    if (!task) return;
    void (^handler)(id, id) = ^(id msg, id err) {
        pthread_mutex_lock(&g_ws_mtx);
        int active = (g_ws_clients[slot].used && g_ws_clients[slot].id == ws_id);
        pthread_mutex_unlock(&g_ws_mtx);
        if (!active) return;

        if (err || !msg) {
            id desc = err ? send_id(err, "localizedDescription") : NULL;
            const char *es = desc ? utf8_of(desc) : "WebSocket disconnected";
            push_ws_ev(ws_id, "close", es, 0);
            pthread_mutex_lock(&g_ws_mtx);
            if (g_ws_clients[slot].used && g_ws_clients[slot].id == ws_id) {
                g_ws_clients[slot].used = 0;
                g_ws_clients[slot].task = NULL;
            }
            pthread_mutex_unlock(&g_ws_mtx);
            return;
        }
        long mtype = SEND(long (*)(id, SEL))(msg, sel("type"));
        if (mtype == 1 /* NSURLSessionWebSocketMessageTypeString */) {
            const char *s = utf8_of(send_id(msg, "string"));
            push_ws_ev(ws_id, "message", s, 0);
        } else {
            id nd = send_id(msg, "data");
            unsigned long bl = nd ? get_ulong(nd, "length") : 0;
            const uint8_t *bp = nd ? SEND(const uint8_t *(*)(id, SEL))(nd, sel("bytes")) : NULL;
            if (bp && bl > 0) {
                char *b64 = (char *)malloc(((bl + 2) / 3) * 4 + 4);
                if (b64) {
                    base64_enc(bp, (size_t)bl, b64);
                    push_ws_ev(ws_id, "message", b64, 1);
                    free(b64);
                }
            } else {
                push_ws_ev(ws_id, "message", "", 1);
            }
        }
        ws_arm_receive(slot, ws_id, task);
    };
    SEND(void (*)(id, SEL, void (^)(id, id)))(task, sel("receiveMessageWithCompletionHandler:"), handler);
}

static LubeValue fn_ws_client_connect(LubeVM *vm, int argc, const LubeValue *argv) {
    const char *url = lube->str(argv[0], NULL);
    if (!url || !url[0]) return lube->error(vm, "ws_client_connect() expects url");

    pthread_mutex_lock(&g_ws_mtx);
    int slot = -1;
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (!g_ws_clients[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        pthread_mutex_unlock(&g_ws_mtx);
        return lube->error(vm, "too many WebSocket connections");
    }
    int ws_id = g_next_ws_id++;
    g_ws_clients[slot].used = 1;
    g_ws_clients[slot].id = ws_id;
    pthread_mutex_unlock(&g_ws_mtx);

    id nsurl = SEND(id(*)(id, SEL, id))(cls("NSURL"), sel("URLWithString:"), ns_str(url));
    if (!nsurl) {
        pthread_mutex_lock(&g_ws_mtx);
        g_ws_clients[slot].used = 0;
        pthread_mutex_unlock(&g_ws_mtx);
        return lube->error(vm, "Invalid WebSocket URL");
    }
    id req = SEND(id(*)(id, SEL, id))(cls("NSMutableURLRequest"), sel("requestWithURL:"), nsurl);
    if (argc >= 2 && lube->kind(argv[1]) == LUBE_LIST) {
        size_t nh = lube->list_len(argv[1]);
        for (size_t i = 0; i < nh; i++) {
            LubeValue hv = lube->list_get(argv[1], i);
            if (lube->kind(hv) != LUBE_OBJECT) continue;
            LubeValue en;
            if (lube->object_get(vm, hv, "enabled", &en) && !lube->truthy(en)) continue;
            char *k = dup_obj_str(vm, hv, "key", "");
            char *v = dup_obj_str(vm, hv, "value", "");
            if (k && k[0]) {
                SEND(void (*)(id, SEL, id, id))(req, sel("setValue:forHTTPHeaderField:"), ns_str(v ? v : ""), ns_str(k));
            }
            free(k); free(v);
        }
    }

    id ses = send_id(cls("NSURLSession"), "sharedSession");
    id task = SEND(id(*)(id, SEL, id))(ses, sel("webSocketTaskWithRequest:"), req);
    send_id(task, "retain");

    pthread_mutex_lock(&g_ws_mtx);
    g_ws_clients[slot].task = task;
    pthread_mutex_unlock(&g_ws_mtx);

    send_void(task, "resume");
    /* Send ping to confirm handshake open */
    SEND(void (*)(id, SEL, void (^)(id)))(task, sel("sendPingWithPongReceiveHandler:"), ^(id err) {
        if (!err) push_ws_ev(ws_id, "open", "Connected", 0);
        else {
            const char *es = utf8_of(send_id(err, "localizedDescription"));
            push_ws_ev(ws_id, "error", es, 0);
        }
    });
    ws_arm_receive(slot, ws_id, task);
    return lube->number_value((double)ws_id);
}

static LubeValue fn_ws_client_send(LubeVM *vm, int argc, const LubeValue *argv) {
    int ws_id = (int)lube->number(argv[0]);
    size_t mlen = 0;
    const char *msg_str = lube->str(argv[1], &mlen);
    int is_bin = (argc >= 3 && lube->truthy(argv[2]));
    if (!msg_str) return lube->error(vm, "ws_client_send() expects str");

    id task = NULL;
    pthread_mutex_lock(&g_ws_mtx);
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (g_ws_clients[i].used && g_ws_clients[i].id == ws_id) {
            task = g_ws_clients[i].task;
            break;
        }
    }
    pthread_mutex_unlock(&g_ws_mtx);
    if (!task) return lube->boolean(0);

    id ws_msg = NULL;
    if (is_bin) {
        size_t dl = 0;
        uint8_t *dec = base64_dec(msg_str, mlen, &dl);
        id nd = SEND(id(*)(id, SEL, const void *, unsigned long))(
            cls("NSData"), sel("dataWithBytes:length:"), dec ? dec : (const uint8_t *)"", (unsigned long)dl);
        free(dec);
        ws_msg = SEND(id(*)(id, SEL, id))(send_id(cls("NSURLSessionWebSocketMessage"), "alloc"), sel("initWithData:"), nd);
    } else {
        ws_msg = SEND(id(*)(id, SEL, id))(send_id(cls("NSURLSessionWebSocketMessage"), "alloc"), sel("initWithString:"), ns_str(msg_str));
    }
    SEND(void (*)(id, SEL, id, void (^)(id)))(task, sel("sendMessage:completionHandler:"), ws_msg, ^(id err) {
        if (err) {
            const char *es = utf8_of(send_id(err, "localizedDescription"));
            push_ws_ev(ws_id, "error", es, 0);
        }
    });
    send_void(ws_msg, "release");
    return lube->boolean(1);
}

static LubeValue fn_ws_client_poll(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc; (void)argv;
    LubeValue list = lube->new_list(vm);
    pthread_mutex_lock(&g_ws_mtx);
    int n = g_ws_ev_count;
    WsCliEv local[MAX_WS_EVS];
    if (n > 0) memcpy(local, g_ws_evs, (size_t)n * sizeof(WsCliEv));
    g_ws_ev_count = 0;
    pthread_mutex_unlock(&g_ws_mtx);

    for (int i = 0; i < n; i++) {
        LubeValue o = lube->new_object(vm);
        lube->object_set(vm, o, "wsId", lube->number_value((double)local[i].ws_id));
        lube->object_set(vm, o, "type", lube->new_str(vm, local[i].type, strlen(local[i].type)));
        lube->object_set(vm, o, "data", lube->new_str(vm, local[i].data, strlen(local[i].data)));
        lube->object_set(vm, o, "isBinary", lube->boolean(local[i].is_binary));
        lube->object_set(vm, o, "timestampMs", lube->number_value(local[i].ts_ms));
        lube->list_push(list, o);
        free(local[i].type);
        free(local[i].data);
    }
    return list;
}

static LubeValue fn_ws_client_close(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm;
    int ws_id = (int)lube->number(argv[0]);
    long code = (argc >= 2 && lube->kind(argv[1]) == LUBE_NUMBER) ? (long)lube->number(argv[1]) : 1000L;
    int hit = 0;
    pthread_mutex_lock(&g_ws_mtx);
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (g_ws_clients[i].used && (ws_id == 0 || g_ws_clients[i].id == ws_id)) {
            id task = g_ws_clients[i].task;
            int closed_id = g_ws_clients[i].id;
            g_ws_clients[i].used = 0;
            g_ws_clients[i].task = NULL;
            pthread_mutex_unlock(&g_ws_mtx);
            if (task) {
                SEND(void (*)(id, SEL, long, id))(task, sel("cancelWithCloseCode:reason:"), code, NULL);
                send_void(task, "release");
            }
            push_ws_ev(closed_id, "close", "Closed by client", 0);
            hit = 1;
            pthread_mutex_lock(&g_ws_mtx);
        }
    }
    pthread_mutex_unlock(&g_ws_mtx);
    return lube->boolean(hit);
}

/* ---- Native macOS Window, WKWebView, Menus, Dialogs & Snapshot ---- */
#define MAX_WINS 16
typedef struct {
    int used;
    int open;
    int id;
    id win;
    id webview;
    int tb_active;
    int tb_blocked;
    double tb_height;
    int tb_nrects;
    double tb_x1[24];
    double tb_x2[24];
} MacWin;

static MacWin g_wins[MAX_WINS];
static int g_next_win_id = 1;
static id g_app = NULL;
static id g_bridge = NULL;
static id g_last_mouse_down_ev = NULL;
static int g_cocoa_ready = 0;

static void adjust_traffic_lights(id win) {
    if (!win) return;
    unsigned long smask = get_ulong(win, "styleMask");
    if (smask & (1UL << 14)) return;
    for (long bi = 0; bi <= 2; bi++) {
        id btn = SEND(id(*)(id, SEL, unsigned long))(win, sel("standardWindowButton:"), (unsigned long)bi);
        if (!btn) continue;
        id sv = send_id(btn, "superview");
        if (!sv) continue;
        CRect sv_b = SEND(CRect(*)(id, SEL))(sv, sel("bounds"));
        CRect bf = SEND(CRect(*)(id, SEL))(btn, sel("frame"));
        signed char flipped = SEND(signed char(*)(id, SEL))(sv, sel("isFlipped"));
        double target_top = (36.0 - bf.size.h) * 0.5;
        double new_x = 14.0 + (double)bi * 20.0;
        double new_y = flipped ? target_top : (sv_b.size.h - target_top - bf.size.h);
        CPoint pt = { new_x, new_y };
        SEND(void (*)(id, SEL, CPoint))(btn, sel("setFrameOrigin:"), pt);
    }
}

static signed char lpost_webview_accepts_first_mouse(id self, SEL _cmd, id event) {
    (void)self; (void)_cmd; (void)event;
    return 1;
}

static signed char lpost_webview_mouse_down_can_move_window(id self, SEL _cmd) {
    (void)self; (void)_cmd;
    return 0;
}

static void lpost_webview_mouse_down(id self, SEL _cmd, id event) {
    if (event) {
        send_id(event, "retain");
        if (g_last_mouse_down_ev) send_void(g_last_mouse_down_ev, "release");
        g_last_mouse_down_ev = event;

        MacWin *mw = NULL;
        for (int i = 0; i < MAX_WINS; i++) {
            if (g_wins[i].used && g_wins[i].open && g_wins[i].webview == self) {
                mw = &g_wins[i];
                break;
            }
        }
        if (mw && mw->win && mw->tb_active && !mw->tb_blocked && mw->tb_height > 10.0) {
            unsigned long smask = get_ulong(mw->win, "styleMask");
            if (!(smask & (1UL << 14))) {
                CPoint loc = SEND(CPoint(*)(id, SEL))(event, sel("locationInWindow"));
                CPoint vpt = SEND(CPoint(*)(id, SEL, CPoint, id))(self, sel("convertPoint:fromView:"), loc, NULL);
                CRect wb = SEND(CRect(*)(id, SEL))(self, sel("bounds"));
                signed char flipped = SEND(signed char(*)(id, SEL))(self, sel("isFlipped"));
                double top_y = flipped ? vpt.y : (wb.size.h - vpt.y);
                double x = vpt.x;
                if (top_y >= 4.0 && top_y <= mw->tb_height && x >= 72.0 && x <= (wb.size.w - 4.0)) {
                    int hit_ctrl = 0;
                    for (int k = 0; k < mw->tb_nrects; k++) {
                        if (x >= (mw->tb_x1[k] - 3.0) && x <= (mw->tb_x2[k] + 3.0)) {
                            hit_ctrl = 1;
                            break;
                        }
                    }
                    if (!hit_ctrl) {
                        long clicks = SEND(long (*)(id, SEL))(event, sel("clickCount"));
                        if (clicks == 2) {
                            send_obj(mw->win, "performZoom:", NULL);
                            adjust_traffic_lights(mw->win);
                            return;
                        }
                        if (clicks == 1) {
                            send_obj(mw->win, "performWindowDragWithEvent:", event);
                            return;
                        }
                    }
                }
            }
        }
    }
    struct objc_super sup = { self, objc_getClass("WKWebView") };
    ((void (*)(struct objc_super *, SEL, id))objc_msgSendSuper)(&sup, _cmd, event);
}

static void bridge_on_menu(id self, SEL _cmd, id sender) {
    (void)self; (void)_cmd;
    if (!sender) return;
    id rep = send_id(sender, "representedObject");
    const char *cmd = utf8_of(rep);
    if (cmd && cmd[0]) push_native_ev("menu", cmd, 0);
}

static void bridge_on_script_msg(id self, SEL _cmd, id controller, id message) {
    (void)self; (void)_cmd; (void)controller;
    if (!message) return;
    id body = send_id(message, "body");
    id wv = send_id(message, "webView");
    int wid = 0;
    id win_obj = NULL;
    for (int i = 0; i < MAX_WINS; i++) {
        if (g_wins[i].used && g_wins[i].webview == wv) {
            wid = g_wins[i].id;
            win_obj = g_wins[i].win;
            break;
        }
    }
    const char *s = utf8_of(body);
    if (!s) return;
    if (strncmp(s, "__lpost_tb:", 11) == 0) {
        for (int i = 0; i < MAX_WINS; i++) {
            if (g_wins[i].used && g_wins[i].webview == wv) {
                const char *p = s + 11;
                int act = 0, blk = 0;
                double tbh = 36.0;
                int nread = 0;
                if (sscanf(p, "%d|%d|%lf|%n", &act, &blk, &tbh, &nread) >= 3) {
                    g_wins[i].tb_active = act;
                    g_wins[i].tb_blocked = blk;
                    g_wins[i].tb_height = tbh;
                    int nr = 0;
                    const char *cur = p + nread;
                    while (*cur && nr < 24) {
                        char *e1 = NULL, *e2 = NULL;
                        double x1 = strtod(cur, &e1);
                        if (!e1 || e1 == cur || *e1 != ',') break;
                        double x2 = strtod(e1 + 1, &e2);
                        if (!e2 || e2 == e1 + 1) break;
                        g_wins[i].tb_x1[nr] = x1;
                        g_wins[i].tb_x2[nr] = x2;
                        nr++;
                        if (*e2 == ';') cur = e2 + 1;
                        else break;
                    }
                    g_wins[i].tb_nrects = nr;
                }
                break;
            }
        }
        return;
    }
    if (strcmp(s, "__lpost_zoom") == 0) {
        if (win_obj) {
            send_obj(win_obj, "performZoom:", NULL);
            adjust_traffic_lights(win_obj);
        }
        return;
    }
    push_native_ev("ipc", s, wid);
}

static void bridge_window_layout_sync(id self, SEL _cmd, id notif) {
    (void)self; (void)_cmd;
    if (!notif) return;
    id w = send_id(notif, "object");
    if (w) adjust_traffic_lights(w);
}

static void bridge_window_will_close(id self, SEL _cmd, id notif) {
    (void)self; (void)_cmd;
    if (!notif) return;
    id w = send_id(notif, "object");
    for (int i = 0; i < MAX_WINS; i++) {
        if (g_wins[i].used && g_wins[i].win == w) {
            g_wins[i].open = 0;
            push_native_ev("window_close", "", g_wins[i].id);
            break;
        }
    }
}

static void bridge_app_open_files(id self, SEL _cmd, id app, id filenames) {
    (void)self; (void)_cmd;
    if (filenames) {
        unsigned long n = get_ulong(filenames, "count");
        for (unsigned long i = 0; i < n; i++) {
            id fn = SEND(id(*)(id, SEL, unsigned long))(filenames, sel("objectAtIndex:"), i);
            const char *s = utf8_of(fn);
            if (s && s[0]) push_native_ev("open_path", s, 0);
        }
    }
    if (app) SEND(void (*)(id, SEL, long))(app, sel("replyToOpenOrPrint:"), 0);
}

static signed char bridge_app_open_file(id self, SEL _cmd, id app, id filename) {
    (void)self; (void)_cmd; (void)app;
    const char *s = utf8_of(filename);
    if (s && s[0]) {
        push_native_ev("open_path", s, 0);
        return 1;
    }
    return 0;
}

static int ensure_cocoa(void) {
    if (g_cocoa_ready) return g_cocoa_ready > 0;
    if (!pthread_main_np()) return 0;

    void *objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY | RTLD_GLOBAL);
    void *appkit = dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY | RTLD_GLOBAL);
    void *webkit = dlopen("/System/Library/Frameworks/WebKit.framework/WebKit", RTLD_LAZY | RTLD_GLOBAL);
    void *found = dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_LAZY | RTLD_GLOBAL);
    if (!objc || !appkit || !webkit || !found) {
        g_cocoa_ready = -1;
        return 0;
    }
    void *p_push = dlsym(objc, "objc_autoreleasePoolPush");
    void *p_pop = dlsym(objc, "objc_autoreleasePoolPop");
    memcpy(&ar_push, &p_push, sizeof(ar_push));
    memcpy(&ar_pop, &p_pop, sizeof(ar_pop));
    ns_default_loop_mode = (id *)dlsym(found, "NSDefaultRunLoopMode");
    if (!ar_push || !ar_pop || !ns_default_loop_mode) {
        g_cocoa_ready = -1;
        return 0;
    }

    void *pool = ar_push();
    g_app = send_id(cls("NSApplication"), "sharedApplication");
    SEND(void (*)(id, SEL, long))(g_app, sel("setActivationPolicy:"), 0);
    send_bool(cls("NSWindow"), "setAllowsAutomaticWindowTabbing:", 0);

    Class wvcls = objc_getClass("LPostWebView");
    if (!wvcls && objc_getClass("WKWebView")) {
        wvcls = objc_allocateClassPair(objc_getClass("WKWebView"), "LPostWebView", 0);
        if (wvcls) {
            class_addMethod(wvcls, sel("acceptsFirstMouse:"), (IMP)lpost_webview_accepts_first_mouse, "B@:@");
            class_addMethod(wvcls, sel("mouseDownCanMoveWindow"), (IMP)lpost_webview_mouse_down_can_move_window, "B@:");
            class_addMethod(wvcls, sel("mouseDown:"), (IMP)lpost_webview_mouse_down, "v@:@");
            objc_registerClassPair(wvcls);
        }
    }

    Class bcls = objc_getClass("LPostNativeBridge");
    if (!bcls) {
        bcls = objc_allocateClassPair(objc_getClass("NSObject"), "LPostNativeBridge", 0);
        class_addMethod(bcls, sel("onMenuItem:"), (IMP)bridge_on_menu, "v@:@");
        class_addMethod(bcls, sel("userContentController:didReceiveScriptMessage:"), (IMP)bridge_on_script_msg, "v@:@@");
        class_addMethod(bcls, sel("windowWillClose:"), (IMP)bridge_window_will_close, "v@:@");
        class_addMethod(bcls, sel("windowDidResize:"), (IMP)bridge_window_layout_sync, "v@:@");
        class_addMethod(bcls, sel("windowDidBecomeKey:"), (IMP)bridge_window_layout_sync, "v@:@");
        class_addMethod(bcls, sel("windowDidExitFullScreen:"), (IMP)bridge_window_layout_sync, "v@:@");
        class_addMethod(bcls, sel("application:openFiles:"), (IMP)bridge_app_open_files, "v@:@@");
        class_addMethod(bcls, sel("application:openFile:"), (IMP)bridge_app_open_file, "B@:@@");
        objc_registerClassPair(bcls);
    }
    g_bridge = send_id(send_id((id)bcls, "alloc"), "init");
    send_obj(g_app, "setDelegate:", g_bridge);
    send_void(g_app, "finishLaunching");

    {
        const char *env_app = getenv("LPOST_HOME_APP");
        char env_icns[1024];
        env_icns[0] = '\0';
        if (env_app && env_app[0]) snprintf(env_icns, sizeof(env_icns), "%s/resources/LubePost.icns", env_app);
        id bundle = send_id(cls("NSBundle"), "mainBundle");
        id b_icns = bundle ? SEND(id(*)(id, SEL, id, id))(bundle, sel("pathForResource:ofType:"), ns_str("LubePost"), ns_str("icns")) : NULL;
        const char *b_path = b_icns ? utf8_of(b_icns) : "";

        const char *candidates[6];
        int nc = 0;
        if (b_path && b_path[0]) candidates[nc++] = b_path;
        if (env_icns[0]) candidates[nc++] = env_icns;
        candidates[nc++] = "resources/LubePost.icns";
        candidates[nc++] = "/Volumes/1tb_External/dev/lube-post/resources/LubePost.icns";
        candidates[nc++] = "/Applications/Lube Post.app/Contents/Resources/LubePost.icns";

        for (int ci = 0; ci < nc; ci++) {
            if (access(candidates[ci], R_OK) == 0) {
                id img = SEND(id(*)(id, SEL, id))(send_id(cls("NSImage"), "alloc"), sel("initWithContentsOfFile:"), ns_str(candidates[ci]));
                if (img) {
                    SEND(void (*)(id, SEL, id))(g_app, sel("setApplicationIconImage:"), img);
                    break;
                }
            }
        }
    }
    ar_pop(pool);
    g_cocoa_ready = 1;
    return 1;
}

static MacWin *find_win(int wid) {
    if (wid == 0 && g_app) {
        id key_w = send_id(g_app, "keyWindow");
        if (key_w) {
            for (int i = 0; i < MAX_WINS; i++) {
                if (g_wins[i].used && g_wins[i].open && g_wins[i].win == key_w) return &g_wins[i];
            }
        }
    }
    for (int i = 0; i < MAX_WINS; i++) {
        if (g_wins[i].used && g_wins[i].open && (wid == 0 || g_wins[i].id == wid)) return &g_wins[i];
    }
    return NULL;
}

static void key_equiv_to_utf8(const char *k, char out[8]) {
    out[0] = '\0';
    if (!k || !k[0]) return;
    if (strlen(k) == 1) {
        out[0] = (char)tolower((unsigned char)k[0]);
        out[1] = '\0';
        return;
    }
    if (strcasecmp(k, "enter") == 0 || strcasecmp(k, "return") == 0) { strcpy(out, "\r"); return; }
    if (strcasecmp(k, "backspace") == 0) { strcpy(out, "\x08"); return; }
    if (strcasecmp(k, "tab") == 0) { strcpy(out, "\t"); return; }
    if (strcasecmp(k, "escape") == 0) { strcpy(out, "\x1b"); return; }
}

static id build_nsmenu(LubeVM *vm, const char *title, LubeValue items_list) {
    id menu = SEND(id(*)(id, SEL, id))(send_id(cls("NSMenu"), "alloc"), sel("initWithTitle:"), ns_str(title));
    send_bool(menu, "setAutoenablesItems:", 0);
    size_t n = lube->kind(items_list) == LUBE_LIST ? lube->list_len(items_list) : 0;
    for (size_t i = 0; i < n; i++) {
        LubeValue it = lube->list_get(items_list, i);
        if (lube->kind(it) != LUBE_OBJECT) continue;
        LubeValue sep_v;
        if (lube->object_get(vm, it, "separator", &sep_v) && lube->truthy(sep_v)) {
            send_obj(menu, "addItem:", send_id(cls("NSMenuItem"), "separatorItem"));
            continue;
        }
        LubeValue lbl_v;
        const char *label = "";
        if (lube->object_get(vm, it, "label", &lbl_v)) label = lube->str(lbl_v, NULL);
        if (!label) label = "";

        LubeValue sub_v;
        if (lube->object_get(vm, it, "submenu", &sub_v) && lube->kind(sub_v) == LUBE_LIST) {
            id mitem = SEND(id(*)(id, SEL, id, SEL, id))(
                send_id(cls("NSMenuItem"), "alloc"),
                sel("initWithTitle:action:keyEquivalent:"), ns_str(label), NULL, ns_str(""));
            id child = build_nsmenu(vm, label, sub_v);
            send_obj(mitem, "setSubmenu:", child);
            send_obj(menu, "addItem:", mitem);
            continue;
        }

        const char *selector_str = NULL;
        LubeValue sel_v;
        if (lube->object_get(vm, it, "selector", &sel_v)) selector_str = lube->str(sel_v, NULL);

        const char *command_str = NULL;
        LubeValue cmd_v;
        if (lube->object_get(vm, it, "command", &cmd_v)) command_str = lube->str(cmd_v, NULL);

        char keq[8] = {0};
        LubeValue key_v;
        if (lube->object_get(vm, it, "key", &key_v)) {
            const char *ks = lube->str(key_v, NULL);
            if (ks) key_equiv_to_utf8(ks, keq);
        }

        unsigned long mask = 0;
        LubeValue mods_v;
        if (lube->object_get(vm, it, "mods", &mods_v) && lube->kind(mods_v) == LUBE_LIST) {
            size_t mn = lube->list_len(mods_v);
            for (size_t k = 0; k < mn; k++) {
                const char *ms = lube->str(lube->list_get(mods_v, k), NULL);
                if (!ms) continue;
                if (strcasecmp(ms, "shift") == 0) mask |= (1UL << 17);
                else if (strcasecmp(ms, "ctrl") == 0 || strcasecmp(ms, "control") == 0) mask |= (1UL << 18);
                else if (strcasecmp(ms, "alt") == 0 || strcasecmp(ms, "opt") == 0 || strcasecmp(ms, "option") == 0) mask |= (1UL << 19);
                else if (strcasecmp(ms, "cmd") == 0 || strcasecmp(ms, "meta") == 0) mask |= (1UL << 20);
            }
        }

        SEL act = NULL;
        id target = NULL;
        if (selector_str && selector_str[0]) {
            act = sel(selector_str);
        } else if (command_str && command_str[0]) {
            act = sel("onMenuItem:");
            target = g_bridge;
        }

        id mitem = SEND(id(*)(id, SEL, id, SEL, id))(
            send_id(cls("NSMenuItem"), "alloc"),
            sel("initWithTitle:action:keyEquivalent:"), ns_str(label), act, ns_str(keq));
        SEND(void (*)(id, SEL, unsigned long))(mitem, sel("setKeyEquivalentModifierMask:"), mask);
        if (target) send_obj(mitem, "setTarget:", target);
        if (command_str && command_str[0]) send_obj(mitem, "setRepresentedObject:", ns_str(command_str));

        LubeValue en_v;
        if (lube->object_get(vm, it, "enabled", &en_v)) send_bool(mitem, "setEnabled:", lube->truthy(en_v));
        else send_bool(mitem, "setEnabled:", 1);

        LubeValue chk_v;
        if (lube->object_get(vm, it, "checked", &chk_v) && lube->truthy(chk_v)) {
            SEND(void (*)(id, SEL, long))(mitem, sel("setState:"), 1);
        }
        send_obj(menu, "addItem:", mitem);
    }
    return menu;
}
#endif /* __APPLE__ */

static LubeValue fn_window_open(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    const char *url = lube->str(argv[0], NULL);
    const char *title = (argc >= 2 && lube->kind(argv[1]) == LUBE_STR) ? lube->str(argv[1], NULL) : "Lube Post";
    double w = (argc >= 3 && lube->kind(argv[2]) == LUBE_NUMBER) ? lube->number(argv[2]) : 1440.0;
    double h = (argc >= 4 && lube->kind(argv[3]) == LUBE_NUMBER) ? lube->number(argv[3]) : 810.0;
    if (!url) return lube->error(vm, "window_open() needs a URL str");
    if (!ensure_cocoa()) return lube->error(vm, "window_open() cannot initialize macOS AppKit/WebKit");

    int slot = -1;
    for (int i = 0; i < MAX_WINS; i++) {
        if (!g_wins[i].used || !g_wins[i].open) { slot = i; break; }
    }
    if (slot < 0) return lube->error(vm, "too many windows open");

    void *pool = ar_push();
    CRect rect = {{0, 0}, {w, h}};
    unsigned long style = 1UL | 2UL | 4UL | 8UL | (1UL << 15);
    id win = SEND(id(*)(id, SEL, CRect, unsigned long, unsigned long, signed char))(
        send_id(cls("NSWindow"), "alloc"),
        sel("initWithContentRect:styleMask:backing:defer:"), rect, style, 2UL, 0);
    send_bool(win, "setReleasedWhenClosed:", 0);
    send_bool(win, "setTitlebarAppearsTransparent:", 1);
    SEND(void (*)(id, SEL, long))(win, sel("setTitleVisibility:"), 1);
    SEND(void (*)(id, SEL, unsigned long))(win, sel("setCollectionBehavior:"), 1UL << 7);
    send_obj(win, "setTitle:", ns_str(title));
    send_obj(win, "setDelegate:", g_bridge);

    id dark_app = SEND(id(*)(id, SEL, id))(cls("NSAppearance"), sel("appearanceNamed:"), ns_str("NSAppearanceNameDarkAqua"));
    if (dark_app) send_obj(win, "setAppearance:", dark_app);
    id bg = SEND(id(*)(id, SEL, double, double, double, double))(
        cls("NSColor"), sel("colorWithSRGBRed:green:blue:alpha:"), 0.110, 0.110, 0.110, 1.0);
    send_obj(win, "setBackgroundColor:", bg);

    id cfg = send_id(send_id(cls("WKWebViewConfiguration"), "alloc"), "init");
    id prefs = send_id(cfg, "preferences");
    id yes_num = SEND(id(*)(id, SEL, signed char))(cls("NSNumber"), sel("numberWithBool:"), 1);
    id no_num = SEND(id(*)(id, SEL, signed char))(cls("NSNumber"), sel("numberWithBool:"), 0);
    if (prefs) SEND(void (*)(id, SEL, id, id))(prefs, sel("setValue:forKey:"), yes_num, ns_str("developerExtrasEnabled"));

    id ucc = send_id(cfg, "userContentController");
    SEND(void (*)(id, SEL, id, id))(ucc, sel("addScriptMessageHandler:name:"), g_bridge, ns_str("lpost"));

    id wv_class = cls("LPostWebView");
    if (!wv_class) wv_class = cls("WKWebView");
    id wv = SEND(id(*)(id, SEL, CRect, id))(
        send_id(wv_class, "alloc"), sel("initWithFrame:configuration:"), rect, cfg);
    SEND(void (*)(id, SEL, unsigned long))(wv, sel("setAutoresizingMask:"), 2UL | 16UL);
    SEND(void (*)(id, SEL, id, id))(wv, sel("setValue:forKey:"), no_num, ns_str("drawsBackground"));

    send_obj(win, "setContentView:", wv);
    send_void(win, "center");

    id nsurl = SEND(id(*)(id, SEL, id))(cls("NSURL"), sel("URLWithString:"), ns_str(url));
    id req = SEND(id(*)(id, SEL, id))(cls("NSURLRequest"), sel("requestWithURL:"), nsurl);
    SEND(id(*)(id, SEL, id))(wv, sel("loadRequest:"), req);

    send_obj(win, "makeKeyAndOrderFront:", NULL);
    adjust_traffic_lights(win);
    send_bool(g_app, "activateIgnoringOtherApps:", 1);
    send_obj(win, "makeFirstResponder:", wv);

    int wid = g_next_win_id++;
    g_wins[slot].used = 1;
    g_wins[slot].open = 1;
    g_wins[slot].id = wid;
    g_wins[slot].win = win;
    g_wins[slot].webview = wv;
    g_wins[slot].tb_active = 0;
    g_wins[slot].tb_blocked = 0;
    g_wins[slot].tb_height = 36.0;
    g_wins[slot].tb_nrects = 0;
    ar_pop(pool);
    return lube->number_value((double)wid);
#else
    (void)vm;
    const char *url = (argc >= 1) ? lube->str(argv[0], NULL) : NULL;
    if (url && url[0] && !getenv("LUBE_HEADLESS")) {
        char cmd[1024];
#ifdef _WIN32
        snprintf(cmd, sizeof(cmd), "start \"\" msedge --app=\"%s\" 2>NUL || start \"\" \"%s\"", url, url);
#else
        if (getenv("DISPLAY") || getenv("WAYLAND_DISPLAY")) {
            snprintf(cmd, sizeof(cmd), "(chromium --app=\"%s\" || google-chrome --app=\"%s\" || xdg-open \"%s\") >/dev/null 2>&1 &", url, url, url);
            (void)system(cmd);
        }
        cmd[0] = '\0';
#endif
        if (cmd[0]) (void)system(cmd);
    }
    return lube->number_value(1.0);
#endif
}

static LubeValue fn_window_pump(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    double timeout_ms = (argc >= 1 && lube->kind(argv[0]) == LUBE_NUMBER) ? lube->number(argv[0]) : 0.0;
    if (g_cocoa_ready > 0) {
        void *pool = ar_push();
        id until = timeout_ms > 0
                       ? SEND(id(*)(id, SEL, double))(cls("NSDate"), sel("dateWithTimeIntervalSinceNow:"), timeout_ms / 1000.0)
                       : send_id(cls("NSDate"), "distantPast");
        id past = send_id(cls("NSDate"), "distantPast");
        for (int first = 1;; first = 0) {
            id ev = SEND(id(*)(id, SEL, unsigned long long, id, id, signed char))(
                g_app, sel("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0ULL, first ? until : past,
                *ns_default_loop_mode, 1);
            if (!ev) break;
            send_obj(g_app, "sendEvent:", ev);
        }
        send_void(g_app, "updateWindows");
        ar_pop(pool);
    }
#else
    (void)argc; (void)argv;
#endif
    LubeValue list = lube->new_list(vm);
    lube->lock_acquire(ev_lock);
    for (int i = 0; i < ev_count; i++) {
        LubeValue o = lube->new_object(vm);
        lube->object_set(vm, o, "kind", lube->new_str(vm, ev_queue[i].kind, strlen(ev_queue[i].kind)));
        lube->object_set(vm, o, "data", lube->new_str(vm, ev_queue[i].data, strlen(ev_queue[i].data)));
        lube->object_set(vm, o, "winId", lube->number_value((double)ev_queue[i].win_id));
        lube->list_push(list, o);
        free(ev_queue[i].kind);
        free(ev_queue[i].data);
    }
    ev_count = 0;
    lube->lock_release(ev_lock);
    return list;
}

static LubeValue fn_window_eval(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    (void)argc;
    int wid = (int)lube->number(argv[0]);
    const char *js = lube->str(argv[1], NULL);
    if (!js) return lube->error(vm, "window_eval() expects JS str");
    MacWin *mw = find_win(wid);
    if (!mw || !mw->open) return lube->boolean(0);
    void *pool = ar_push();
    SEND(void (*)(id, SEL, id, id))(mw->webview, sel("evaluateJavaScript:completionHandler:"), ns_str(js), NULL);
    ar_pop(pool);
    return lube->boolean(1);
#else
    (void)vm; (void)argc; (void)argv;
    return lube->boolean(0);
#endif
}

static LubeValue fn_window_set_title(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    (void)vm; (void)argc;
    int wid = (int)lube->number(argv[0]);
    const char *title = lube->str(argv[1], NULL);
    MacWin *mw = find_win(wid);
    if (!mw || !mw->open || !title) return lube->boolean(0);
    void *pool = ar_push();
    send_obj(mw->win, "setTitle:", ns_str(title));
    adjust_traffic_lights(mw->win);
    ar_pop(pool);
    return lube->boolean(1);
#else
    (void)vm; (void)argc; (void)argv;
    return lube->boolean(0);
#endif
}

static LubeValue fn_window_set_appearance(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    (void)vm;
    int wid = (int)lube->number(argv[0]);
    int is_dark = lube->truthy(argv[1]);
    double r = argc >= 3 ? lube->number(argv[2]) : (is_dark ? 0.110 : 0.98);
    double g = argc >= 4 ? lube->number(argv[3]) : (is_dark ? 0.110 : 0.98);
    double b = argc >= 5 ? lube->number(argv[4]) : (is_dark ? 0.110 : 0.98);
    MacWin *mw = find_win(wid);
    if (!mw || !mw->open) return lube->boolean(0);
    void *pool = ar_push();
    const char *aname = is_dark ? "NSAppearanceNameDarkAqua" : "NSAppearanceNameAqua";
    id app = SEND(id(*)(id, SEL, id))(cls("NSAppearance"), sel("appearanceNamed:"), ns_str(aname));
    if (app) send_obj(mw->win, "setAppearance:", app);
    id bg = SEND(id(*)(id, SEL, double, double, double, double))(
        cls("NSColor"), sel("colorWithSRGBRed:green:blue:alpha:"), r, g, b, 1.0);
    send_obj(mw->win, "setBackgroundColor:", bg);
    ar_pop(pool);
    return lube->boolean(1);
#else
    (void)vm; (void)argc; (void)argv;
    return lube->boolean(0);
#endif
}

static LubeValue fn_window_action(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    (void)vm; (void)argc;
    int wid = (int)lube->number(argv[0]);
    const char *act = lube->str(argv[1], NULL);
    if (!act) return lube->boolean(0);
    if (strcmp(act, "front") == 0) {
        if (!g_app) return lube->boolean(0);
        void *pool = ar_push();
        send_obj(g_app, "arrangeInFront:", NULL);
        send_bool(g_app, "activateIgnoringOtherApps:", 1);
        ar_pop(pool);
        return lube->boolean(1);
    }
    MacWin *mw = find_win(wid);
    if (!mw || !mw->open) return lube->boolean(0);
    void *pool = ar_push();
    if (strcmp(act, "minimize") == 0) send_obj(mw->win, "performMiniaturize:", NULL);
    else if (strcmp(act, "zoom") == 0) send_obj(mw->win, "performZoom:", NULL);
    else if (strcmp(act, "fullscreen") == 0) send_obj(mw->win, "toggleFullScreen:", NULL);
    else if (strcmp(act, "center") == 0) send_void(mw->win, "center");
    else if (strcmp(act, "focus") == 0) {
        send_obj(mw->win, "makeKeyAndOrderFront:", NULL);
        send_bool(g_app, "activateIgnoringOtherApps:", 1);
    } else if (strcmp(act, "close") == 0) {
        mw->open = 0;
        send_void(mw->win, "close");
    } else if (strcmp(act, "reload") == 0) {
        SEND(id(*)(id, SEL))(mw->webview, sel("reload"));
    }
    ar_pop(pool);
    return lube->boolean(1);
#else
    (void)vm; (void)argc; (void)argv;
    return lube->boolean(0);
#endif
}

static LubeValue fn_window_count(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)vm; (void)argc; (void)argv;
    int cnt = 0;
#if defined(__APPLE__)
    for (int i = 0; i < MAX_WINS; i++) if (g_wins[i].used && g_wins[i].open) cnt++;
#endif
    return lube->number_value((double)cnt);
}

static LubeValue fn_window_snapshot(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    int wid = (int)lube->number(argv[0]);
    const char *out_path = lube->str(argv[1], NULL);
    double win_w = 1440.0;
    double win_h = 810.0;
    long out_px_w = (argc >= 3 && lube->kind(argv[2]) == LUBE_NUMBER) ? (long)lube->number(argv[2]) : 1920L;
    long out_px_h = (out_px_w * 9L) / 16L;
    if (!out_path || !out_path[0]) return lube->error(vm, "window_snapshot() expects an output PNG path");
    MacWin *mw = find_win(wid);
    if (!mw || !mw->open) return lube->boolean(0);

    void *pool = ar_push();
    unsigned long smask = get_ulong(mw->win, "styleMask");
    CRect bounds = SEND(CRect(*)(id, SEL))(mw->webview, sel("bounds"));
    CSize orig_sz = bounds.size;
    int did_resize_for_snap = 0;
    if (!(smask & (1UL << 14)) && (fabs(bounds.size.w - win_w) > 0.5 || fabs(bounds.size.h - win_h) > 0.5)) {
        did_resize_for_snap = 1;
        CSize target_sz = {win_w, win_h};
        SEND(void (*)(id, SEL, CSize))(mw->win, sel("setContentSize:"), target_sz);
        id until0 = SEND(id(*)(id, SEL, double))(cls("NSDate"), sel("dateWithTimeIntervalSinceNow:"), 0.06);
        for (;;) {
            id ev = SEND(id(*)(id, SEL, unsigned long long, id, id, signed char))(
                g_app, sel("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0ULL,
                until0, *ns_default_loop_mode, 1);
            until0 = send_id(cls("NSDate"), "distantPast");
            if (!ev) break;
            send_obj(g_app, "sendEvent:", ev);
        }
        send_void(g_app, "updateWindows");
        bounds = SEND(CRect(*)(id, SEL))(mw->webview, sel("bounds"));
    }

    id scfg = send_id(send_id(cls("WKSnapshotConfiguration"), "alloc"), "init");
    CRect snap_rect = {{0, 0}, {win_w, win_h}};
    if (bounds.size.w > 10 && bounds.size.h > 10) snap_rect = bounds;
    SEND(void (*)(id, SEL, CRect))(scfg, sel("setRect:"), snap_rect);
    id num_w = SEND(id(*)(id, SEL, double))(cls("NSNumber"), sel("numberWithDouble:"), (double)out_px_w);
    if (num_w) send_obj(scfg, "setSnapshotWidth:", num_w);

    __block int done = 0;
    __block int saved = 0;
    id ns_out = ns_str(out_path);
    void (^handler)(id, id) = ^(id image, id err) {
        if (image && !err) {
            id target_rep = SEND(id(*)(id, SEL, unsigned char **, long, long, long, long, signed char, signed char, id, long, long))(
                send_id(cls("NSBitmapImageRep"), "alloc"),
                sel("initWithBitmapDataPlanes:pixelsWide:pixelsHigh:bitsPerSample:samplesPerPixel:hasAlpha:isPlanar:colorSpaceName:bytesPerRow:bitsPerPixel:"),
                NULL, out_px_w, out_px_h, 8L, 4L, 1, 0, ns_str("NSCalibratedRGBColorSpace"), 0L, 0L);
            if (target_rep) {
                CSize pt_sz = {(double)out_px_w, (double)out_px_h};
                SEND(void (*)(id, SEL, CSize))(target_rep, sel("setSize:"), pt_sz);
                send_void(cls("NSGraphicsContext"), "saveGraphicsState");
                id gctx = SEND(id(*)(id, SEL, id))(cls("NSGraphicsContext"), sel("graphicsContextWithBitmapImageRep:"), target_rep);
                if (gctx) {
                    send_obj(cls("NSGraphicsContext"), "setCurrentContext:", gctx);
                    SEND(void (*)(id, SEL, unsigned long))(gctx, sel("setImageInterpolation:"), 3UL);
                    CRect dst_r = {{0, 0}, {(double)out_px_w, (double)out_px_h}};
                    CRect zero_r = {{0, 0}, {0, 0}};
                    SEND(void (*)(id, SEL, CRect, CRect, unsigned long, double))(
                        image, sel("drawInRect:fromRect:operation:fraction:"), dst_r, zero_r, 1UL, 1.0);
                    send_void(gctx, "flushGraphics");
                }
                send_void(cls("NSGraphicsContext"), "restoreGraphicsState");

                id empty_dict = send_id(cls("NSDictionary"), "dictionary");
                id png = SEND(id(*)(id, SEL, unsigned long, id))(
                    target_rep, sel("representationUsingType:properties:"), 4UL, empty_dict);
                if (png) {
                    saved = SEND(signed char (*)(id, SEL, id, signed char))(
                                png, sel("writeToFile:atomically:"), ns_out, 1) != 0;
                }
            }
        }
        done = 1;
    };

    SEND(void (*)(id, SEL, id, void (^)(id, id)))(
        mw->webview, sel("takeSnapshotWithConfiguration:completionHandler:"), scfg, handler);

    double deadline = lube->now() + 2.5;
    while (!done && lube->now() < deadline) {
        id until = SEND(id(*)(id, SEL, double))(cls("NSDate"), sel("dateWithTimeIntervalSinceNow:"), 0.015);
        for (;;) {
            id ev = SEND(id(*)(id, SEL, unsigned long long, id, id, signed char))(
                g_app, sel("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0ULL,
                until, *ns_default_loop_mode, 1);
            until = send_id(cls("NSDate"), "distantPast");
            if (!ev) break;
            send_obj(g_app, "sendEvent:", ev);
        }
        send_void(g_app, "updateWindows");
    }
    if (did_resize_for_snap && orig_sz.w > 100 && orig_sz.h > 100) {
        SEND(void (*)(id, SEL, CSize))(mw->win, sel("setContentSize:"), orig_sz);
        adjust_traffic_lights(mw->win);
    }
    ar_pop(pool);
    return lube->boolean(saved);
#else
    (void)vm; (void)argc; (void)argv;
    return lube->boolean(0);
#endif
}

static LubeValue fn_menu_set(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    (void)argc;
    if (lube->kind(argv[0]) != LUBE_LIST) return lube->error(vm, "menu_set() expects a List");
    if (!ensure_cocoa()) return lube->boolean(0);
    void *pool = ar_push();
    id menubar = send_id(send_id(cls("NSMenu"), "alloc"), "init");
    size_t n = lube->list_len(argv[0]);
    for (size_t i = 0; i < n; i++) {
        LubeValue m = lube->list_get(argv[0], i);
        if (lube->kind(m) != LUBE_OBJECT) continue;
        LubeValue tv, iv;
        const char *title = "";
        if (lube->object_get(vm, m, "title", &tv)) title = lube->str(tv, NULL);
        if (!title) title = "";
        if (!lube->object_get(vm, m, "items", &iv)) continue;

        id top_item = SEND(id(*)(id, SEL, id, SEL, id))(
            send_id(cls("NSMenuItem"), "alloc"),
            sel("initWithTitle:action:keyEquivalent:"), ns_str(title), NULL, ns_str(""));
        id sub = build_nsmenu(vm, title, iv);
        send_obj(top_item, "setSubmenu:", sub);
        send_obj(menubar, "addItem:", top_item);
        if (strcmp(title, "Window") == 0) send_obj(g_app, "setWindowsMenu:", sub);
        else if (strcmp(title, "Help") == 0) send_obj(g_app, "setHelpMenu:", sub);
    }
    send_obj(g_app, "setMainMenu:", menubar);
    ar_pop(pool);
    return lube->boolean(1);
#else
    (void)vm; (void)argc; (void)argv;
    return lube->boolean(0);
#endif
}

static LubeValue fn_clipboard_get(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc; (void)argv;
#if defined(__APPLE__)
    if (!ensure_cocoa()) return lube->new_str(vm, "", 0);
    void *pool = ar_push();
    id pb = send_id(cls("NSPasteboard"), "generalPasteboard");
    id s = SEND(id(*)(id, SEL, id))(pb, sel("stringForType:"), ns_str("public.utf8-plain-text"));
    const char *u = utf8_of(s);
    LubeValue res = lube->new_str(vm, u, strlen(u));
    ar_pop(pool);
    return res;
#else
    return lube->new_str(vm, "", 0);
#endif
}

static LubeValue fn_clipboard_set(LubeVM *vm, int argc, const LubeValue *argv) {
    (void)argc;
    const char *s = lube->str(argv[0], NULL);
    if (!s) return lube->error(vm, "clipboard_set() expects a str");
#if defined(__APPLE__)
    if (!ensure_cocoa()) return lube->boolean(0);
    void *pool = ar_push();
    id pb = send_id(cls("NSPasteboard"), "generalPasteboard");
    send_void(pb, "clearContents");
    int ok = SEND(signed char (*)(id, SEL, id, id))(pb, sel("setString:forType:"), ns_str(s), ns_str("public.utf8-plain-text")) != 0;
    ar_pop(pool);
    return lube->boolean(ok);
#else
    return lube->boolean(0);
#endif
}

static LubeValue fn_dialog_open(LubeVM *vm, int argc, const LubeValue *argv) {
    LubeValue out = lube->new_list(vm);
#if defined(__APPLE__)
    if (!ensure_cocoa()) return out;
    int choose_files = 1, choose_dirs = 0, multiple = 0;
    const char *title = "Open";
    const char *def_path = NULL;
    if (argc >= 1 && lube->kind(argv[0]) == LUBE_OBJECT) {
        LubeValue v;
        if (lube->object_get(vm, argv[0], "files", &v)) choose_files = lube->truthy(v);
        if (lube->object_get(vm, argv[0], "folders", &v)) choose_dirs = lube->truthy(v);
        if (lube->object_get(vm, argv[0], "multiple", &v)) multiple = lube->truthy(v);
        if (lube->object_get(vm, argv[0], "title", &v)) title = lube->str(v, NULL);
        if (lube->object_get(vm, argv[0], "defaultPath", &v)) def_path = lube->str(v, NULL);
    }
    void *pool = ar_push();
    SEND(void (*)(id, SEL, signed char))(g_app, sel("activateIgnoringOtherApps:"), 1);
    id panel = send_id(cls("NSOpenPanel"), "openPanel");
    if (title) send_obj(panel, "setTitle:", ns_str(title));
    send_bool(panel, "setCanChooseFiles:", choose_files);
    send_bool(panel, "setCanChooseDirectories:", choose_dirs);
    send_bool(panel, "setAllowsMultipleSelection:", multiple);
    send_bool(panel, "setResolvesAliases:", 1);
    send_bool(panel, "setCanCreateDirectories:", 1);
    if (def_path && def_path[0]) {
        id u = SEND(id(*)(id, SEL, id))(cls("NSURL"), sel("fileURLWithPath:"), ns_str(def_path));
        if (u) send_obj(panel, "setDirectoryURL:", u);
    }
    long resp = SEND(long (*)(id, SEL))(panel, sel("runModal"));
    if (resp == 1) {
        id urls = send_id(panel, "URLs");
        unsigned long n = urls ? get_ulong(urls, "count") : 0;
        for (unsigned long i = 0; i < n; i++) {
            id u = SEND(id(*)(id, SEL, unsigned long))(urls, sel("objectAtIndex:"), i);
            const char *ps = utf8_of(send_id(u, "path"));
            if (ps && ps[0]) lube->list_push(out, lube->new_str(vm, ps, strlen(ps)));
        }
    }
    ar_pop(pool);
#else
    (void)argc; (void)argv;
#endif
    return out;
}

static LubeValue fn_dialog_save(LubeVM *vm, int argc, const LubeValue *argv) {
#if defined(__APPLE__)
    if (!ensure_cocoa()) return lube->new_str(vm, "", 0);
    const char *title = "Save As";
    const char *def_name = "collection.json";
    const char *def_path = NULL;
    if (argc >= 1 && lube->kind(argv[0]) == LUBE_OBJECT) {
        LubeValue v;
        if (lube->object_get(vm, argv[0], "title", &v)) title = lube->str(v, NULL);
        if (lube->object_get(vm, argv[0], "defaultName", &v)) def_name = lube->str(v, NULL);
        if (lube->object_get(vm, argv[0], "defaultPath", &v)) def_path = lube->str(v, NULL);
    }
    void *pool = ar_push();
    id panel = send_id(cls("NSSavePanel"), "savePanel");
    if (title) send_obj(panel, "setTitle:", ns_str(title));
    if (def_name) send_obj(panel, "setNameFieldStringValue:", ns_str(def_name));
    send_bool(panel, "setCanCreateDirectories:", 1);
    if (def_path && def_path[0]) {
        id u = SEND(id(*)(id, SEL, id))(cls("NSURL"), sel("fileURLWithPath:"), ns_str(def_path));
        if (u) send_obj(panel, "setDirectoryURL:", u);
    }
    LubeValue res = lube->new_str(vm, "", 0);
    long resp = SEND(long (*)(id, SEL))(panel, sel("runModal"));
    if (resp == 1) {
        id u = send_id(panel, "URL");
        const char *ps = u ? utf8_of(send_id(u, "path")) : "";
        if (ps && ps[0]) {
            lube->release(res);
            res = lube->new_str(vm, ps, strlen(ps));
        }
    }
    ar_pop(pool);
    return res;
#else
    (void)argc; (void)argv;
    return lube->new_str(vm, "", 0);
#endif
}

static void enrich_macos_gui_path(void) {
    const char *cur = getenv("PATH");
    if (!cur) cur = "/usr/bin:/bin:/usr/sbin:/sbin";
    const char *home = getenv("HOME");
    char extra[2048];
    if (home && home[0]) {
        snprintf(extra, sizeof(extra),
                 "/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:/usr/local/sbin:"
                 "%s/.local/bin:%s/.lube/bin:/Applications/Lube Post.app/Contents/Resources/app/bin:%s",
                 home, home, cur);
    } else {
        snprintf(extra, sizeof(extra),
                 "/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:/usr/local/sbin:"
                 "/Applications/Lube Post.app/Contents/Resources/app/bin:%s",
                 cur);
    }
    setenv("PATH", extra, 1);

#if defined(__APPLE__)
    char exe_raw[2048];
    uint32_t exe_sz = (uint32_t)sizeof(exe_raw);
    if (_NSGetExecutablePath(exe_raw, &exe_sz) == 0) {
        char exe_real[PATH_MAX];
        if (realpath(exe_raw, exe_real)) {
            char *slash = strrchr(exe_real, '/');
            if (slash) {
                *slash = '\0';
                char cand[PATH_MAX], cand_real[PATH_MAX], check[PATH_MAX];
                snprintf(cand, sizeof(cand), "%s/../Resources/app", exe_real);
                if (realpath(cand, cand_real)) {
                    snprintf(check, sizeof(check), "%s/ui/app.js", cand_real);
                    if (access(check, R_OK) == 0) setenv("LPOST_BUNDLE_APP", cand_real, 0);
                }
                snprintf(check, sizeof(check), "%s/ui/app.js", exe_real);
                if (access(check, R_OK) == 0) setenv("LPOST_BUNDLE_APP", exe_real, 0);
            }
        }
    }
#endif
}

LUBE_PLUGIN(lpost_os) {
    lube = api;
    if (api->version < 2) return -1;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    enrich_macos_gui_path();
    ev_lock = lube->lock_new();

    jnull_type = lube->type(plugin, "JsonNull", 1, NULL, jnull_describe);
    lube->function(plugin, "json_null", fn_json_null, 0, 0);
    lube->function(plugin, "json_parse", fn_json_parse, 1, 2);
    lube->function(plugin, "json_stringify", fn_json_stringify, 1, 2);

    lube->function(plugin, "base64_encode", fn_base64_encode, 1, 1);
    lube->function(plugin, "base64_decode", fn_base64_decode, 1, 1);
    lube->function(plugin, "base64_decode_str", fn_base64_decode_str, 1, 1);
    lube->function(plugin, "md5_hex", fn_md5_hex, 1, 1);
    lube->function(plugin, "sha1_hex", fn_sha1_hex, 1, 1);
    lube->function(plugin, "sha256_hex", fn_sha256_hex, 1, 1);
    lube->function(plugin, "hmac_sha1_base64", fn_hmac_sha1_base64, 2, 2);
    lube->function(plugin, "hmac_sha256_hex", fn_hmac_sha256_hex, 2, 2);
    lube->function(plugin, "hmac_sha256_base64", fn_hmac_sha256_base64, 2, 2);
    lube->function(plugin, "hmac_sha256_bytes", fn_hmac_sha256_bytes, 2, 2);

    lube->function(plugin, "ws_accept_key", fn_ws_accept_key, 1, 1);
    lube->function(plugin, "ws_encode", fn_ws_encode, 1, 2);
    lube->function(plugin, "ws_decode", fn_ws_decode, 1, 1);
    lube->function(plugin, "mtime_ms", fn_mtime_ms, 1, 1);

    lube->function(plugin, "http_request", fn_http_request, 1, 1);
    lube->function(plugin, "http_request_async", fn_http_request_async, 2, 2);
    lube->function(plugin, "http_poll", fn_http_poll, 0, 0);
    lube->function(plugin, "http_cancel", fn_http_cancel, 1, 1);

    lube->function(plugin, "sse_connect", fn_sse_connect, 1, 5);
    lube->function(plugin, "sse_poll", fn_sse_poll, 0, 0);
    lube->function(plugin, "sse_close", fn_sse_close, 1, 1);

    lube->function(plugin, "ws_client_connect", fn_ws_client_connect, 1, 2);
    lube->function(plugin, "ws_client_send", fn_ws_client_send, 2, 3);
    lube->function(plugin, "ws_client_poll", fn_ws_client_poll, 0, 0);
    lube->function(plugin, "ws_client_close", fn_ws_client_close, 1, 2);
    lube->function(plugin, "pm_run_script", fn_pm_run_script, 2, 2);

    lube->function(plugin, "window_open", fn_window_open, 1, 4);
    lube->function(plugin, "window_pump", fn_window_pump, 0, 1);
    lube->function(plugin, "window_eval", fn_window_eval, 2, 2);
    lube->function(plugin, "window_set_title", fn_window_set_title, 2, 2);
    lube->function(plugin, "window_set_appearance", fn_window_set_appearance, 2, 5);
    lube->function(plugin, "window_action", fn_window_action, 2, 2);
    lube->function(plugin, "window_count", fn_window_count, 0, 0);
    lube->function(plugin, "window_snapshot", fn_window_snapshot, 2, 3);
    lube->function(plugin, "menu_set", fn_menu_set, 1, 1);
    lube->function(plugin, "clipboard_get", fn_clipboard_get, 0, 0);
    lube->function(plugin, "clipboard_set", fn_clipboard_set, 1, 1);
    lube->function(plugin, "dialog_open", fn_dialog_open, 0, 1);
    lube->function(plugin, "dialog_save", fn_dialog_save, 0, 1);

    return LUBE_PLUGIN_API;
}
