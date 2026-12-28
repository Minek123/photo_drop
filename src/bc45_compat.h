/* What photo_drop needs and Borland C++ 4.5 (1995) doesn't have. Compile as C++. */
#ifndef BC45_COMPAT_H
#define BC45_COMPAT_H

#include <windows.h>
#include <winsock.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <io.h>
#include <fcntl.h>
#include <math.h>
#include <time.h>
#include <locale.h>
typedef double ULONGLONG;
static LONG InterlockedIncrement(volatile LONG *p) { return InterlockedIncrement((LONG *)p); }
static LONG InterlockedDecrement(volatile LONG *p) { return InterlockedDecrement((LONG *)p); }

/* old C++: a variable declared in for(...) lives on after the loop */
#define for if (0) ; else for

#ifndef CP_UTF8
#define CP_UTF8 65001
#endif
#ifndef MB_ERR_INVALID_CHARS
#define MB_ERR_INVALID_CHARS 0
#endif
#ifndef FILE_APPEND_DATA
#define FILE_APPEND_DATA 4
#endif
#ifndef MOVEFILE_WRITE_THROUGH
#define MOVEFILE_WRITE_THROUGH 8
#endif
#undef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFul

typedef unsigned int UINT_PTR;
#define _stricmp stricmp

/* ---- no 64-bit integers: a double is exact up to 2^53 ---- */
typedef double i64;
#define _atoi64 atof
#define TWO32 4294967296.0

struct bc_large { double QuadPart; };
#define LARGE_INTEGER  bc_large
#define ULARGE_INTEGER bc_large

static BOOL GetFileSizeEx(HANDLE h, bc_large *out)
{
    DWORD hi = 0, lo = GetFileSize(h, &hi);
    out->QuadPart = hi * TWO32 + lo;
    return TRUE;
}
/* only ever used to go back to the start */
static BOOL SetFilePointerEx(HANDLE h, bc_large, void *, DWORD how)
{
    return SetFilePointer(h, 0, NULL, how) != 0xFFFFFFFFul;
}
static BOOL bc_disk_free(const wchar_t *dir, bc_large *out)
{
    typedef BOOL (WINAPI *fn)(const wchar_t *, void *, void *, void *);
    fn f = (fn)GetProcAddress(GetModuleHandle("kernel32.dll"), "GetDiskFreeSpaceExW");
    DWORD v[2];
    if (!f || !f(dir, v, NULL, NULL)) return FALSE;
    out->QuadPart = v[1] * TWO32 + v[0];
    return TRUE;
}
#define GetDiskFreeSpaceExW(dir, avail, a, b) bc_disk_free(dir, avail)

static FILETIME unix_to_filetime(double t)
{
    FILETIME f;
    double v = (t + 11644473600.0) * 10000000.0, hi = floor(v / TWO32);
    f.dwHighDateTime = (DWORD)hi;
    f.dwLowDateTime = (DWORD)(v - hi * TWO32);
    return f;
}

typedef double ULONGLONG_MS;
static double GetTickCount64(void)
{
    static DWORD last;
    static double base;
    DWORD now = GetTickCount();
    if (now < last) base += TWO32;
    last = now;
    return base + now;
}

/* ---- wide strings ---- */
static size_t wcslen(const wchar_t *s) { size_t n = 0; while (s[n]) n++; return n; }
static wchar_t *wcscpy(wchar_t *d, const wchar_t *s)
{
    wchar_t *r = d;
    while ((*d++ = *s++) != 0) {}
    return r;
}
static wchar_t *wcsncpy(wchar_t *d, const wchar_t *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
static int wcscmp(const wchar_t *a, const wchar_t *b)
{
    while (*a && *a == *b) a++, b++;
    return (int)*a - (int)*b;
}
static wchar_t *wcschr(const wchar_t *s, wchar_t c)
{
    for (; *s; s++) if (*s == c) return (wchar_t *)s;
    return NULL;
}
static wchar_t *wcsrchr(const wchar_t *s, wchar_t c)
{
    wchar_t *r = NULL;
    for (; *s; s++) if (*s == c) r = (wchar_t *)s;
    return r;
}
static int _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y || !x) return x - y;
    }
    return 0;
}

static FILE *_wfopen(const wchar_t *path, const wchar_t *)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    return fdopen(_open_osfhandle((long)h, O_RDONLY | O_BINARY), (char *)"rb");
}

/* ---- snprintf / vsnprintf with %ls (as UTF-8) and %lld (a double) ---- */
static int vsnprintf(char *out, size_t max, const char *fmt, va_list ap)
{
    char buf[10240], spec[16], *o = buf;
    while (*fmt) {
        if (*fmt != '%') { *o++ = *fmt++; continue; }
        if (!strncmp(fmt, "%ls", 3)) {
            const wchar_t *w = va_arg(ap, const wchar_t *);
            int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, o, (int)(buf + sizeof buf - o), NULL, NULL);
            if (n > 0) o += n - 1;
            fmt += 3;
        } else if (!strncmp(fmt, "%lld", 4)) {
            o += sprintf(o, "%.0f", va_arg(ap, double));
            fmt += 4;
        } else {
            int k = 0, is_long = 0;
            char c;
            spec[k++] = *fmt++;
            while (*fmt && strchr("0123456789l", *fmt)) {
                if (*fmt == 'l') is_long = 1;
                spec[k++] = *fmt++;
            }
            c = spec[k++] = *fmt++;
            spec[k] = 0;
            if (c == '%') *o++ = '%';
            else if (c == 's') o += sprintf(o, spec, va_arg(ap, char *));
            else if (is_long) o += sprintf(o, spec, va_arg(ap, long));
            else o += sprintf(o, spec, va_arg(ap, int));
        }
    }
    *o = 0;
    if (max) {
        strncpy(out, buf, max - 1);
        out[max - 1] = 0;
    }
    return (int)(o - buf);
}
static int snprintf(char *out, size_t max, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(out, max, fmt, ap);
    va_end(ap);
    return n;
}

/* ---- swprintf: %ls %hs %d %04d %02d %.*ls ---- */
static int swprintf(wchar_t *out, size_t max, const wchar_t *fmt, ...)
{
    wchar_t *o = out, *end = out + max - 1;
    va_list ap;
    va_start(ap, fmt);
    while (*fmt && o < end) {
        if (*fmt != '%') { *o++ = *fmt++; continue; }
        fmt++;
        int width = 0, limit = -1;
        if (fmt[0] == '.' && fmt[1] == '*') { limit = va_arg(ap, int); fmt += 2; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == 'l') {
            const wchar_t *s = va_arg(ap, const wchar_t *);
            for (; *s && limit != 0 && o < end; limit--) *o++ = *s++;
            fmt += 2;
        } else if (*fmt == 'h') {
            const char *s = va_arg(ap, const char *);
            for (; *s && o < end;) *o++ = (unsigned char)*s++;
            fmt += 2;
        } else {
            char num[24], *s = num;
            sprintf(num, "%0*d", width, va_arg(ap, int));
            for (; *s && o < end;) *o++ = *s++;
            fmt++;
        }
    }
    *o = 0;
    va_end(ap);
    return (int)(o - out);
}

/* ---- bcrypt.dll, loaded at runtime ---- */
typedef void *BCRYPT_ALG_HANDLE;
typedef void *BCRYPT_HASH_HANDLE;
#define BCRYPT_SHA256_ALGORITHM L"SHA256"
#define BCRYPT_ALG_HANDLE_HMAC_FLAG 8
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 2

static FARPROC bc_fn(const char *name)
{
    static HINSTANCE dll;
    if (!dll) dll = LoadLibrary("bcrypt.dll");
    return GetProcAddress(dll, name);
}
static LONG BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *a, const wchar_t *id, const wchar_t *impl, ULONG fl)
{
    typedef LONG (WINAPI *fn)(void **, const wchar_t *, const wchar_t *, ULONG);
    return ((fn)bc_fn("BCryptOpenAlgorithmProvider"))(a, id, impl, fl);
}
static LONG BCryptCreateHash(void *alg, void **h, void *obj, ULONG objlen, unsigned char *key, ULONG keylen, ULONG fl)
{
    typedef LONG (WINAPI *fn)(void *, void **, void *, ULONG, void *, ULONG, ULONG);
    return ((fn)bc_fn("BCryptCreateHash"))(alg, h, obj, objlen, key, keylen, fl);
}
static LONG BCryptHashData(void *h, unsigned char *d, ULONG n, ULONG fl)
{
    typedef LONG (WINAPI *fn)(void *, void *, ULONG, ULONG);
    return ((fn)bc_fn("BCryptHashData"))(h, d, n, fl);
}
static LONG BCryptFinishHash(void *h, unsigned char *out, ULONG n, ULONG fl)
{
    typedef LONG (WINAPI *fn)(void *, void *, ULONG, ULONG);
    return ((fn)bc_fn("BCryptFinishHash"))(h, out, n, fl);
}
static LONG BCryptDestroyHash(void *h)
{
    typedef LONG (WINAPI *fn)(void *);
    return ((fn)bc_fn("BCryptDestroyHash"))(h);
}
static LONG BCryptGenRandom(void *alg, unsigned char *out, ULONG n, ULONG fl)
{
    typedef LONG (WINAPI *fn)(void *, void *, ULONG, ULONG);
    return ((fn)bc_fn("BCryptGenRandom"))(alg, out, n, fl);
}

/* ---- Winsock 2 bits, on top of Winsock 1.1 ---- */
#define SO_EXCLUSIVEADDRUSE (~SO_REUSEADDR)
#ifndef SD_SEND
#define SD_SEND 1
#endif
static int inet_pton(int, const char *ip, void *out)
{
    unsigned long a = inet_addr(ip);
    if (a == INADDR_NONE) return 0;
    memcpy(out, &a, 4);
    return 1;
}
static const char *inet_ntop(int, const void *in, char *out, int max)
{
    struct in_addr a;
    memcpy(&a, in, 4);
    strncpy(out, inet_ntoa(a), max - 1);
    out[max - 1] = 0;
    return out;
}

/* ---- wmain ---- */
int wmain(int argc, wchar_t **argv);
int main(void)
{
    typedef wchar_t **(WINAPI *fn)(const wchar_t *, int *);
    int argc = 0;
    fn split = (fn)GetProcAddress(LoadLibrary("shell32.dll"), "CommandLineToArgvW");
    wchar_t **argv = split((const wchar_t *)GetCommandLineW(), &argc);
    return wmain(argc, argv);
}

#endif
