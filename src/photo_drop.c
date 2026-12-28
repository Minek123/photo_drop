/*
 * photo_drop: receives photos and videos from the "Photos to PC" Android app.
 *
 *   photo_drop.exe                 run as the Windows service "photo_drop"
 *   photo_drop.exe console [cfg]   run in this window (for testing)
 *
 * The log and the state\ folder are next to the cfg file.
 *
 * Protocol (TCP, text lines):
 *   C: HELLO id cnonce                 S: NONCE snonce
 *   C: AUTH hmac(key,"client|id|sn|cn") S: OK hmac(key,"server|id|sn|cn")
 *   sk = hmac(key,"session|id|sn|cn")
 *   C: FILE seq size mtime namehex hmac(sk,"file|seq|size|mtime|namehex")
 *   S: HAVE hmac(sk,"have|seq")   or   SEND offset
 *   C: bytes from offset, then hmac(sk,"data|seq|size|mtime|namehex|" + whole file)
 *   S: SAVED hmac(sk,"saved|seq")  or  ERR text
 *   "HAS" instead of "FILE" only asks: the answer is HAVE ... or MISSING.
 *   C: BYE
 * "GET " as the first bytes of a connection downloads photos_to_pc.apk.
 *
 * UDP on the same port: "PHOTO_DROP?" is answered with "PHOTO_DROP!".
 */
#ifdef __BORLANDC__
#include "bc45_compat.h"
#else
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <wchar.h>
#include <time.h>
#include <locale.h>

#endif

#define MAXPHONES 32
#define PATHLEN 1024
#ifndef __BORLANDC__
typedef long long i64;
#endif

struct phone { char name[64], id[64], key[128]; };
struct config {
    char listen_ip[64];
    int port, split_month, nphones;
    wchar_t folder[512];
    struct phone phones[MAXPHONES];
};

static wchar_t exedir[PATHLEN], basedir[PATHLEN], cfgpath[PATHLEN];
static CRITICAL_SECTION loglock, savelock;
static volatile LONG clients;
static volatile int stopping;
static BCRYPT_ALG_HANDLE alg_hmac;

static void logmsg(const char *fmt, ...)
{
    char msg[1500];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    wchar_t p[PATHLEN];
    swprintf(p, PATHLEN, L"%ls\\photo_drop.log", basedir);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1600];
    int n = snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d  %s\r\n",
                     t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, msg);
    if (n >= (int)sizeof line) n = sizeof line - 1;
    EnterCriticalSection(&loglock);
    HANDLE h = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(h, line, n, &w, NULL);
        CloseHandle(h);
    }
    LeaveCriticalSection(&loglock);
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && strchr(" \t\r\n", e[-1])) *--e = 0;
    return s;
}

static int load_config(struct config *c)
{
    memset(c, 0, sizeof *c);
    strcpy(c->listen_ip, "0.0.0.0");
    c->port = 8737;
    FILE *f = _wfopen(cfgpath, L"rb");
    if (!f) return 0;
    char buf[1024];
    struct phone *ph = NULL;
    while (fgets(buf, sizeof buf, f)) {
        char *s = buf;
        if (!memcmp(s, "\xef\xbb\xbf", 3)) s += 3;
        char *sc = strchr(s, ';');
        if (sc) *sc = 0;
        s = trim(s);
        if (!*s) continue;
        if (*s == '[') {
            char name[64];
            ph = NULL;
            if (sscanf(s, "[phone %63[a-zA-Z0-9_-]]", name) == 1 && c->nphones < MAXPHONES) {
                ph = &c->phones[c->nphones++];
                strcpy(ph->name, name);
            } else
                logmsg("cfg: ignored section %s (use letters, digits, _ and - in the name)", s);
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        if (ph) {
            if (!strcmp(k, "id")) snprintf(ph->id, sizeof ph->id, "%s", v);
            else if (!strcmp(k, "key")) snprintf(ph->key, sizeof ph->key, "%s", v);
        } else if (!strcmp(k, "listen_ip")) snprintf(c->listen_ip, sizeof c->listen_ip, "%s", v);
        else if (!strcmp(k, "port")) c->port = atoi(v);
        else if (!strcmp(k, "split_month")) c->split_month = !_stricmp(v, "yes");
        else if (!strcmp(k, "folder")) {
            MultiByteToWideChar(CP_UTF8, 0, v, -1, c->folder, 512);
            size_t n = wcslen(c->folder);
            while (n > 3 && (c->folder[n - 1] == L'\\' || c->folder[n - 1] == L'/')) c->folder[--n] = 0;
        }
    }
    fclose(f);
    return 1;
}

/* ---- HMAC-SHA256 ---- */
static void tohex(const unsigned char *in, int n, char *out)
{
    for (int i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", in[i]);
}

static void mac_hex(const void *key, int keylen, const char *msg, char out[65])
{
    BCRYPT_HASH_HANDLE h;
    unsigned char d[32];
    BCryptCreateHash(alg_hmac, &h, NULL, 0, (PUCHAR)key, keylen, 0);
    BCryptHashData(h, (PUCHAR)msg, (ULONG)strlen(msg), 0);
    BCryptFinishHash(h, d, 32, 0);
    BCryptDestroyHash(h);
    tohex(d, 32, out);
}

static int same_mac(const char *a, const char *b)
{
    if (strlen(a) != 64 || strlen(b) != 64) return 0;
    int x = 0;
    for (int i = 0; i < 64; i++) x |= a[i] ^ b[i];
    return !x;
}

/* ---- socket helpers ---- */
static int send_all(SOCKET s, const char *p, int n)
{
    while (n > 0) {
        int r = send(s, p, n, 0);
        if (r <= 0) return 0;
        p += r; n -= r;
    }
    return 1;
}

static int say(SOCKET s, const char *fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return send_all(s, b, n);
}

static int read_line(SOCKET s, char *out, int max)
{
    int n = 0;
    for (;;) {
        char ch;
        if (recv(s, &ch, 1, 0) != 1) return 0;
        if (ch == '\n') { out[n] = 0; return 1; }
        if (n >= max - 1) return 0;
        if (ch != '\r') out[n++] = ch;
    }
}

/* ---- names and paths ---- */
static int decode_name(const char *hex, wchar_t *out, int max)
{
    char u8[768];
    size_t L = strlen(hex);
    if (!L || L % 2 || L / 2 >= sizeof u8) return 0;
    for (size_t i = 0; i < L / 2; i++) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1 || !v) return 0;
        u8[i] = (char)v;
    }
    u8[L / 2] = 0;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, u8, -1, out, max);
    if (n <= 1) return 0;
    /* a plain file name only: nothing that could leave the folder */
    for (wchar_t *p = out; *p; p++)
        if (*p < 32 || wcschr(L"\\/:*?\"<>|", *p)) *p = L'_';
    if (out[0] == L'.') out[0] = L'_';
    for (n = (int)wcslen(out); n > 0 && (out[n - 1] == L'.' || out[n - 1] == L' '); n--)
        out[n - 1] = L'_';
    static const wchar_t *bad[] = { L"CON", L"PRN", L"AUX", L"NUL", L"COM", L"LPT" };
    for (int i = 0; i < 6; i++)
        if (!_wcsnicmp(out, bad[i], 3)) {
            const wchar_t *q = out + 3;
            if (i >= 4) { if (*q >= L'0' && *q <= L'9') q++; else continue; }
            if (!*q || *q == L'.' || *q == L' ') { out[0] = L'_'; break; }
        }
    return 1;
}

static void make_dirs(const wchar_t *path)
{
    wchar_t p[PATHLEN];
    wcsncpy(p, path, PATHLEN - 1);
    p[PATHLEN - 1] = 0;
    for (wchar_t *q = p + 3; *q; q++)
        if (*q == L'\\' || *q == L'/') {
            wchar_t c = *q;
            *q = 0;
            CreateDirectoryW(p, NULL);
            *q = c;
        }
    CreateDirectoryW(p, NULL);
}

static int same_content(const wchar_t *a, const wchar_t *b)
{
    FILE *x = _wfopen(a, L"rb"), *y = _wfopen(b, L"rb");
    int same = x && y;
    char *p = (char *)malloc(65536), *q = (char *)malloc(65536);
    while (same) {
        size_t n = fread(p, 1, 65536, x), m = fread(q, 1, 65536, y);
        if (n != m || memcmp(p, q, n)) same = 0;
        else if (!n) { same = !ferror(x) && !ferror(y); break; }
    }
    free(p); free(q);
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}

/* moves the finished file to its name, or "name (2).ext"...; never overwrites */
static int place_file(const wchar_t *part, const wchar_t *dir, const wchar_t *name, wchar_t *final)
{
    const wchar_t *dot = wcsrchr(name, L'.');
    int stem = dot ? (int)(dot - name) : (int)wcslen(name);
    int ok = 0;
    EnterCriticalSection(&savelock);
    for (int i = 1; i < 10000; i++) {
        if (i == 1) swprintf(final, PATHLEN, L"%ls\\%ls", dir, name);
        else swprintf(final, PATHLEN, L"%ls\\%.*ls (%d)%ls", dir, stem, name, i, dot ? dot : L"");
        if (GetFileAttributesW(final) == INVALID_FILE_ATTRIBUTES) {
            ok = MoveFileExW(part, final, MOVEFILE_WRITE_THROUGH);
            break;
        }
        if (same_content(part, final)) { DeleteFileW(part); ok = 1; break; }
    }
    LeaveCriticalSection(&savelock);
    return ok;
}

/* ---- list of files already received from a phone ---- */
struct ledger { char *text; wchar_t path[PATHLEN]; };

static void ledger_load(struct ledger *l, const char *phone)
{
    swprintf(l->path, PATHLEN, L"%ls\\state\\%hs.txt", basedir, phone);
    FILE *f = _wfopen(l->path, L"rb");
    long n = 0;
    if (f) { fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); }
    l->text = (char *)malloc(n + 2);
    l->text[0] = '\n';
    if (f) { n = (long)fread(l->text + 1, 1, n, f); fclose(f); }
    l->text[n + 1] = 0;
}

static int ledger_has(struct ledger *l, const char *entry)
{
    char k[1700];
    snprintf(k, sizeof k, "\n%s\n", entry);
    return strstr(l->text, k) != NULL;
}

static int ledger_add(struct ledger *l, const char *entry)
{
    char k[1700];
    int n = snprintf(k, sizeof k, "%s\n", entry);
    HANDLE h = CreateFileW(l->path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    DWORD w = 0;
    WriteFile(h, k, n, &w, NULL);
    CloseHandle(h);
    size_t old = strlen(l->text);
    l->text = (char *)realloc(l->text, old + n + 1);
    memcpy(l->text + old, k, n + 1);
    return w == (DWORD)n;
}

/* returns 1 to keep the connection, 0 to close it */
static int receive_file(SOCKET s, const struct config *cfg, const struct phone *ph,
                        const unsigned char *sk, struct ledger *led, char *line)
{
    char seq[24], sizes[24], mtimes[24], namehex[1540], mac[80], msg[1800], want[65];
    int only_asking = !strncmp(line, "HAS ", 4);
    if (sscanf(strchr(line, ' '), " %20[0-9] %18[0-9] %18[0-9] %1536[0-9a-f] %64s",
               seq, sizes, mtimes, namehex, mac) != 5) return 0;
    snprintf(msg, sizeof msg, "file|%s|%s|%s|%s", seq, sizes, mtimes, namehex);
    mac_hex(sk, 32, msg, want);
    if (!same_mac(mac, want)) { logmsg("%s: bad signature, connection closed", ph->name); return 0; }

    i64 size = _atoi64(sizes), mtime = _atoi64(mtimes);
    wchar_t name[800];
    if (!decode_name(namehex, name, 800)) return say(s, "ERR bad file name\n");

    char entry[1600];
    snprintf(entry, sizeof entry, "%s %s %s", sizes, mtimes, namehex);
    if (ledger_has(led, entry)) {
        snprintf(msg, sizeof msg, "have|%s", seq);
        mac_hex(sk, 32, msg, want);
        return say(s, "HAVE %s\n", want);
    }
    if (only_asking) return say(s, "MISSING\n");
    if (!cfg->folder[0]) return say(s, "ERR no folder set in photo_drop.cfg\n");

    wchar_t dir[PATHLEN], partdir[PATHLEN], part[PATHLEN];
    swprintf(dir, PATHLEN, L"%ls\\%hs", cfg->folder, ph->name);
    swprintf(partdir, PATHLEN, L"%ls\\.partial", dir);
    make_dirs(partdir);
    if (cfg->split_month) {
        time_t tt = (time_t)mtime;
        struct tm *tm = localtime(&tt);
        if (tm) {
            size_t n = wcslen(dir);
            swprintf(dir + n, PATHLEN - n, L"\\%04d_%02d", tm->tm_year + 1900, tm->tm_mon + 1);
            make_dirs(dir);
        }
    }
    char id[65];
    mac_hex("partial", 7, entry, id);
    id[32] = 0;
    swprintf(part, PATHLEN, L"%ls\\%hs", partdir, id);

    HANDLE h = CreateFileW(part, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        logmsg("%s: cannot write in %ls (Windows error %lu)", ph->name, partdir, e);
        return say(s, e == ERROR_SHARING_VIOLATION ? "ERR this file is already being received\n"
                                                   : "ERR the PC cannot write to the folder\n");
    }
    LARGE_INTEGER have, zero = {0};
    GetFileSizeEx(h, &have);
    if (have.QuadPart > size) { have.QuadPart = 0; SetFilePointerEx(h, zero, NULL, FILE_BEGIN); SetEndOfFile(h); }

    ULARGE_INTEGER avail;
    if (GetDiskFreeSpaceExW(partdir, &avail, NULL, NULL) &&
        (i64)avail.QuadPart < size - have.QuadPart + (200 << 20)) {
        CloseHandle(h);
        return say(s, "ERR not enough space on the PC disk\n");
    }

    BCRYPT_HASH_HANDLE hh;
    BCryptCreateHash(alg_hmac, &hh, NULL, 0, (PUCHAR)sk, 32, 0);
    snprintf(msg, sizeof msg, "data|%s|%s|%s|%s|", seq, sizes, mtimes, namehex);
    BCryptHashData(hh, (PUCHAR)msg, (ULONG)strlen(msg), 0);

    char *buf = (char *)malloc(262144);
    DWORD n, w;
    i64 done = 0;
    int ok = 1;
    SetFilePointerEx(h, zero, NULL, FILE_BEGIN);
    while (ok && done < have.QuadPart) {
        DWORD ask = (DWORD)(have.QuadPart - done < 262144 ? have.QuadPart - done : 262144);
        if (!ReadFile(h, buf, ask, &n, NULL) || !n) { ok = 0; break; }
        BCryptHashData(hh, (PUCHAR)buf, n, 0);
        done += n;
    }
    ok = ok && say(s, "SEND %lld\n", done);
    while (ok && done < size) {
        int r = recv(s, buf, (int)(size - done < 262144 ? size - done : 262144), 0);
        if (r <= 0) { ok = 0; break; }
        if (!WriteFile(h, buf, r, &w, NULL) || w != (DWORD)r) {
            logmsg("%s: write failed (Windows error %lu)", ph->name, GetLastError());
            ok = 0; break;
        }
        BCryptHashData(hh, (PUCHAR)buf, r, 0);
        done += r;
    }
    free(buf);
    char trailer[128];
    ok = ok && read_line(s, trailer, sizeof trailer);
    unsigned char d[32];
    BCryptFinishHash(hh, d, 32, 0);
    BCryptDestroyHash(hh);
    if (!ok) {
        CloseHandle(h);
        logmsg("%s: %ls interrupted at %lld of %lld bytes, will continue next time", ph->name, name, done, size);
        return 0;
    }
    tohex(d, 32, want);
    if (!same_mac(trailer, want)) {
        CloseHandle(h);
        DeleteFileW(part);
        logmsg("%s: %ls arrived damaged or changed while sending, discarded", ph->name, name);
        return say(s, "ERR file check failed, tap again\n");
    }
#ifdef __BORLANDC__
    FILETIME t = unix_to_filetime(mtime);
#else
    ULONGLONG ft = (ULONGLONG)mtime * 10000000ULL + 116444736000000000ULL;
    FILETIME t = { (DWORD)ft, (DWORD)(ft >> 32) };
#endif
    if (mtime > 0) SetFileTime(h, NULL, NULL, &t);
    FlushFileBuffers(h);
    CloseHandle(h);

    wchar_t final[PATHLEN];
    if (!place_file(part, dir, name, final)) {
        logmsg("%s: could not save %ls (Windows error %lu)", ph->name, name, GetLastError());
        return say(s, "ERR the PC could not save the file\n");
    }
    if (!ledger_add(led, entry)) logmsg("%s: could not update the received list", ph->name);
    logmsg("%s: saved %ls (%lld bytes)", ph->name, final, size);
    snprintf(msg, sizeof msg, "saved|%s", seq);
    mac_hex(sk, 32, msg, want);
    return say(s, "SAVED %s\n", want);
}

static void serve_apk(SOCKET s)
{
    char req[2048];
    read_line(s, req, sizeof req);
    char hdr[2048];
    while (read_line(s, hdr, sizeof hdr) && *hdr) {}
    wchar_t p[PATHLEN];
    swprintf(p, PATHLEN, L"%ls\\photos_to_pc.apk", exedir);
    FILE *f = _wfopen(p, L"rb");
    if (!f) { say(s, "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n"); return; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    say(s, "HTTP/1.0 200 OK\r\nContent-Type: application/vnd.android.package-archive\r\n"
           "Content-Disposition: attachment; filename=\"photos_to_pc.apk\"\r\n"
           "Content-Length: %ld\r\nConnection: close\r\n\r\n", n);
    char b[16384];
    size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0 && send_all(s, b, (int)r)) {}
    fclose(f);
}

static DWORD WINAPI client_thread(void *arg)
{
    SOCKET s = (SOCKET)(UINT_PTR)arg;
    DWORD tmo = 60000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&tmo, sizeof tmo);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char *)&tmo, sizeof tmo);
    char ip[64] = "?";
    struct sockaddr_in sa;
    int sl = sizeof sa;
    if (!getpeername(s, (struct sockaddr *)&sa, &sl)) inet_ntop(AF_INET, &sa.sin_addr, ip, sizeof ip);

    struct config *cfg;
    const struct phone *ph;
    int kl, i;
    char first[4];
    int got = recv(s, first, 4, MSG_PEEK);
    if (got > 0 && first[0] == 'G') { serve_apk(s); goto out; }

    char line[2048], id[64], cn[40], sn[33], msg[256], want[65], mac[80];
    if (!read_line(s, line, sizeof line) || sscanf(line, "HELLO %63[0-9a-z] %32[0-9a-f]", id, cn) != 2) goto out;
    unsigned char rnd[16];
    if (BCryptGenRandom(NULL, rnd, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) goto out;
    tohex(rnd, 16, sn);
    if (!say(s, "NONCE %s\n", sn)) goto out;
    if (!read_line(s, line, sizeof line) || sscanf(line, "AUTH %64s", mac) != 1) goto out;

    cfg = (struct config *)malloc(sizeof *cfg);
    load_config(cfg);
    ph = NULL;
    for (i = 0; i < cfg->nphones; i++)
        if (!strcmp(cfg->phones[i].id, id) && cfg->phones[i].key[0]) ph = &cfg->phones[i];
    if (!ph) {
        logmsg("refused %s: phone id %s is not in photo_drop.cfg", ip, id);
        say(s, "NO this phone is not in photo_drop.cfg on the PC\n");
        goto done;
    }
    kl = (int)strlen(ph->key);
    snprintf(msg, sizeof msg, "client|%s|%s|%s", id, sn, cn);
    mac_hex(ph->key, kl, msg, want);
    if (!same_mac(mac, want)) {
        logmsg("refused %s: wrong key for %s (id %s)", ip, ph->name, id);
        say(s, "NO wrong key for this phone in photo_drop.cfg\n");
        goto done;
    }
    snprintf(msg, sizeof msg, "server|%s|%s|%s", id, sn, cn);
    mac_hex(ph->key, kl, msg, want);
    if (!say(s, "OK %s\n", want)) goto done;
    logmsg("%s connected from %s", ph->name, ip);

    unsigned char sk[32];
    snprintf(msg, sizeof msg, "session|%s|%s|%s", id, sn, cn);
    BCRYPT_HASH_HANDLE hh;
    BCryptCreateHash(alg_hmac, &hh, NULL, 0, (PUCHAR)ph->key, kl, 0);
    BCryptHashData(hh, (PUCHAR)msg, (ULONG)strlen(msg), 0);
    BCryptFinishHash(hh, sk, 32, 0);
    BCryptDestroyHash(hh);

    struct ledger led;
    ledger_load(&led, ph->name);
    while (read_line(s, line, sizeof line)) {
        if ((strncmp(line, "FILE ", 5) && strncmp(line, "HAS ", 4)) || !receive_file(s, cfg, ph, sk, &led, line)) break;
    }
    free(led.text);
done:
    free(cfg);
out:
    shutdown(s, SD_SEND);
    closesocket(s);
    InterlockedDecrement(&clients);
    return 0;
}

static SOCKET open_socket(int type, const char *ip, int port)
{
    SOCKET s = socket(AF_INET, type, 0);
    if (s == INVALID_SOCKET) return s;
    BOOL on = 1;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char *)&on, sizeof on);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1 ||
        bind(s, (struct sockaddr *)&a, sizeof a) || (type == SOCK_STREAM && listen(s, 8))) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static void run(void)
{
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    InitializeCriticalSection(&savelock);
    BCryptOpenAlgorithmProvider(&alg_hmac, BCRYPT_SHA256_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    wchar_t st[PATHLEN];
    swprintf(st, PATHLEN, L"%ls\\state", basedir);
    CreateDirectoryW(st, NULL);

    static struct config cfg;
    SOCKET tcp = INVALID_SOCKET, udp = INVALID_SOCKET;
    char cur_ip[64] = "";
    int cur_port = 0, complained = 0;
    ULONGLONG checked = 0;
    while (!stopping) {
        if (tcp == INVALID_SOCKET || GetTickCount64() - checked > 3000) {
            checked = GetTickCount64();
            if (load_config(&cfg) && (tcp == INVALID_SOCKET || strcmp(cur_ip, cfg.listen_ip) || cur_port != cfg.port)) {
                if (tcp != INVALID_SOCKET) closesocket(tcp);
                if (udp != INVALID_SOCKET) closesocket(udp);
                tcp = open_socket(SOCK_STREAM, cfg.listen_ip, cfg.port);
                udp = open_socket(SOCK_DGRAM, "0.0.0.0", cfg.port);
                if (tcp == INVALID_SOCKET) {
                    if (!complained++) logmsg("cannot listen on %s:%d, will keep trying", cfg.listen_ip, cfg.port);
                } else {
                    strcpy(cur_ip, cfg.listen_ip);
                    cur_port = cfg.port;
                    complained = 0;
                    logmsg("listening on %s:%d, folder %ls, %d phone(s) in cfg", cur_ip, cur_port, cfg.folder, cfg.nphones);
                }
            }
        }
        if (tcp == INVALID_SOCKET) { Sleep(2000); continue; }
        fd_set r;
        FD_ZERO(&r);
        FD_SET(tcp, &r);
        if (udp != INVALID_SOCKET) FD_SET(udp, &r);
        struct timeval tv = { 1, 0 };
        if (select(0, &r, NULL, NULL, &tv) <= 0) continue;
        if (udp != INVALID_SOCKET && FD_ISSET(udp, &r)) {
            char b[64];
            struct sockaddr_in from;
            int fl = sizeof from;
            int n = recvfrom(udp, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
            if (n == 11 && !memcmp(b, "PHOTO_DROP?", 11))
                sendto(udp, "PHOTO_DROP!", 11, 0, (struct sockaddr *)&from, fl);
        }
        if (FD_ISSET(tcp, &r)) {
            SOCKET c = accept(tcp, NULL, NULL);
            if (c == INVALID_SOCKET) continue;
            if (InterlockedIncrement(&clients) > 16) {
                InterlockedDecrement(&clients);
                closesocket(c);
                continue;
            }
            HANDLE t = CreateThread(NULL, 0, client_thread, (void *)(UINT_PTR)c, 0, NULL);
            if (t) CloseHandle(t);
            else { closesocket(c); InterlockedDecrement(&clients); }
        }
    }
}

static SERVICE_STATUS_HANDLE svc;
static void svc_state(DWORD state)
{
    SERVICE_STATUS ss = {0};
    ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    ss.dwCurrentState = state;
    ss.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    SetServiceStatus(svc, &ss);
}
static void WINAPI svc_ctrl(DWORD c)
{
    if (c == SERVICE_CONTROL_STOP || c == SERVICE_CONTROL_SHUTDOWN) {
        stopping = 1;
        svc_state(SERVICE_STOP_PENDING);
    }
}
static void WINAPI svc_main(DWORD argc, LPWSTR *argv)
{
    (void)argc; (void)argv;
    svc = RegisterServiceCtrlHandlerW(L"photo_drop", svc_ctrl);
    svc_state(SERVICE_RUNNING);
    run();
    svc_state(SERVICE_STOPPED);
}

int wmain(int argc, wchar_t **argv)
{
    setlocale(LC_ALL, ".UTF8");
    InitializeCriticalSection(&loglock);
    GetModuleFileNameW(NULL, exedir, PATHLEN);
    *wcsrchr(exedir, L'\\') = 0;
    if (argc > 2) GetFullPathNameW(argv[2], PATHLEN, cfgpath, NULL);
    else swprintf(cfgpath, PATHLEN, L"%ls\\photo_drop.cfg", exedir);
    wcscpy(basedir, cfgpath);
    *wcsrchr(basedir, L'\\') = 0;
    if (argc > 1 && !wcscmp(argv[1], L"console")) {
        printf("photo_drop running, Ctrl+C to stop\n");
        fflush(stdout);
        run();
        return 0;
    }
    SERVICE_TABLE_ENTRYW t[] = { { L"photo_drop", svc_main }, { NULL, NULL } };
    if (!StartServiceCtrlDispatcherW(t)) {
        printf("This is a Windows service. To test it in a window: photo_drop.exe console\n");
        return 1;
    }
    return 0;
}
