/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The Windows functions GoodixEngineAdapter.dll imports, implemented on
 * Linux with the Windows x64 calling convention. Everything the engine does
 * with files is confined to a data directory (GOODIX_ENGINE_ROOT, default
 * /var/lib/fprint/goodix-engine); the registry, COM, ETW, power
 * notifications and crash dumps are answered as "not available". */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "peloader.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef uint16_t WCHAR;
typedef uint32_t DWORD;
typedef int32_t BOOL;
typedef void* HANDLE;
#define INVALID_HANDLE_VALUE ((HANDLE) (intptr_t) -1)
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_NOT_SUPPORTED 50
#define S_OK 0
#define E_NOTIMPL ((int32_t) 0x80004001)

static __thread DWORD last_error;

/* ---- helpers ------------------------------------------------------------ */

static size_t wlen(const WCHAR* s)
{
    size_t n = 0;
    while (s && s[n])
        n++;
    return n;
}

/* UTF-16 (ASCII range is all the engine uses) -> malloc'd UTF-8. */
static char* w2a(const WCHAR* s)
{
    size_t n = wlen(s);
    char* o = malloc(n + 1);
    for (size_t i = 0; i < n; i++)
        o[i] = s[i] < 128 ? (char) s[i] : '?';
    o[n] = 0;
    return o;
}

static const char* engine_root(void)
{
    const char* r = getenv("GOODIX_ENGINE_ROOT");
    return r ? r : "/var/lib/fprint/goodix-engine";
}

/* "C:\ProgramData\Goodix\x.dat" -> "<root>/ProgramData/Goodix/x.dat". */
static char* map_path(const char* win)
{
    const char* p = win;
    if (isalpha((unsigned char) p[0]) && p[1] == ':')
        p += 2;
    while (*p == '\\' || *p == '/')
        p++;
    char* o;
    if (asprintf(&o, "%s/%s", engine_root(), p) < 0)
        return NULL;
    for (char* c = o; *c; c++)
        if (*c == '\\')
            *c = '/';
    return o;
}

static void mkdirs_for(const char* path)
{
    char* d = strdup(path);
    for (char* c = d + 1; *c; c++)
        if (*c == '/') {
            *c = 0;
            mkdir(d, 0700);
            *c = '/';
        }
    free(d);
}

/* ---- printf with a Windows va_list -------------------------------------- */

/* Formats like the MSVC CRT for the conversions the engine uses. Wide
 * output is produced by formatting narrow and widening. */
static int ms_vformat(char* out, size_t cap, const char* fmt, __builtin_ms_va_list ap, int wide_fmt)
{
    size_t o = 0;
#define PUT(ch) do { char c_ = (ch); if (o + 1 < cap) out[o] = c_; o++; } while (0)
    for (const char* p = fmt; *p;) {
        if (*p != '%') {
            PUT(*p++);
            continue;
        }
        p++;
        if (*p == '%') {
            PUT('%');
            p++;
            continue;
        }
        char spec[32] = "%";
        size_t sl = 1;
        while (*p && strchr("-+ #0", *p) && sl < 20)
            spec[sl++] = *p++;
        if (*p == '*') {
            sl += snprintf(spec + sl, sizeof spec - sl, "%d", __builtin_va_arg(ap, int));
            p++;
        }
        while (isdigit((unsigned char) *p) && sl < 24)
            spec[sl++] = *p++;
        if (*p == '.') {
            spec[sl++] = *p++;
            if (*p == '*') {
                sl += snprintf(spec + sl, sizeof spec - sl, "%d", __builtin_va_arg(ap, int));
                p++;
            }
            while (isdigit((unsigned char) *p) && sl < 28)
                spec[sl++] = *p++;
        }
        int lng = 0, wide_arg = 0;
        for (;;) {
            if (*p == 'l') { lng++; p++; wide_arg = lng == 1; }
            else if (*p == 'h') { p++; }
            else if (*p == 'z' || *p == 'j' || *p == 't') { lng = 2; p++; }
            else if (p[0] == 'I' && p[1] == '6' && p[2] == '4') { lng = 2; p += 3; }
            else if (p[0] == 'I' && p[1] == '3' && p[2] == '2') { lng = 0; p += 3; }
            else if (*p == 'I') { lng = 2; p++; }
            else break;
        }
        char conv = *p ? *p++ : 0;
        char buf[512];
        int n = 0;
        switch (conv) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
            spec[sl++] = 'l'; spec[sl++] = 'l'; spec[sl++] = conv; spec[sl] = 0;
            long long v;
            if (lng >= 2) v = __builtin_va_arg(ap, long long);
            else if (conv == 'd' || conv == 'i') v = __builtin_va_arg(ap, int);
            else v = __builtin_va_arg(ap, unsigned int);
            n = snprintf(buf, sizeof buf, spec, v);
            break;
        }
        case 'p':
            n = snprintf(buf, sizeof buf, "%016llX", (unsigned long long) __builtin_va_arg(ap, void*));
            break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
            spec[sl++] = conv; spec[sl] = 0;
            n = snprintf(buf, sizeof buf, spec, __builtin_va_arg(ap, double));
            break;
        case 'c': case 'C': {
            int c = __builtin_va_arg(ap, int);
            buf[0] = (char) c; n = 1;
            break;
        }
        case 's': case 'S': {
            /* In a wide format %s is wide; %S flips it. %ls/%hs explicit. */
            int is_wide = (wide_fmt ? conv == 's' : conv == 'S') || wide_arg;
            void* s = __builtin_va_arg(ap, void*);
            char* tmp = NULL;
            const char* str = !s ? "(null)" : is_wide ? (tmp = w2a(s)) : (const char*) s;
            spec[sl++] = 's'; spec[sl] = 0;
            n = snprintf(buf, sizeof buf, spec, str);
            free(tmp);
            break;
        }
        default:
            n = snprintf(buf, sizeof buf, "%%%c", conv);
        }
        for (int i = 0; i < n && i < (int) sizeof buf - 1; i++)
            PUT(buf[i]);
    }
    if (cap)
        out[o < cap ? o : cap - 1] = 0;
#undef PUT
    return (int) o;
}

/* Wide format strings: narrow the format, format, widen the result. */
static int ms_vformat_w(WCHAR* out, size_t cap, const WCHAR* wfmt, __builtin_ms_va_list ap)
{
    char* fmt = w2a(wfmt);
    char tmp[4096];
    int n = ms_vformat(tmp, sizeof tmp, fmt, ap, 1);
    free(fmt);
    size_t i = 0;
    for (; out && i + 1 < cap && tmp[i]; i++)
        out[i] = (unsigned char) tmp[i];
    if (out && cap)
        out[i] = 0;
    return n;
}

/* ---- CRT: stdio --------------------------------------------------------- */

/* The engine's FILE* values are real glibc FILE*s, except the three
 * standard streams from __acrt_iob_func. */
static FILE* fix_stream(void* f)
{
    if ((uintptr_t) f == 1) return stdin;
    if ((uintptr_t) f == 2) return stdout;
    if ((uintptr_t) f == 3) return stderr;
    return f;
}

static WINAPI void* w___acrt_iob_func(unsigned i) { return (void*) (uintptr_t) (i + 1); }

static WINAPI int w___stdio_common_vsprintf(uint64_t opt, char* buf, size_t n, const char* fmt, void* loc, __builtin_ms_va_list ap)
{
    (void) opt; (void) loc;
    int r = ms_vformat(buf, buf ? n : 0, fmt, ap, 0);
    static int calls;
    if (win_debug && calls++ < 20)
        win_log("vsprintf(opt=%llx, buf=%p, n=%zu, \"%.80s\") = %d", (unsigned long long) opt, buf, n, fmt, r);
    return (buf && (size_t) r >= n) ? -1 : r;
}
static WINAPI int w___stdio_common_vsprintf_s(uint64_t opt, char* buf, size_t n, const char* fmt, void* loc, __builtin_ms_va_list ap)
{
    return w___stdio_common_vsprintf(opt, buf, n, fmt, loc, ap);
}
static WINAPI int w___stdio_common_vsnprintf_s(uint64_t opt, char* buf, size_t n, size_t max, const char* fmt, void* loc, __builtin_ms_va_list ap)
{
    (void) opt; (void) loc;
    size_t cap = max < n ? max + 1 : n;
    int r = ms_vformat(buf, cap, fmt, ap, 0);
    return (size_t) r >= cap ? -1 : r;
}
static WINAPI int w___stdio_common_vswprintf(uint64_t opt, WCHAR* buf, size_t n, const WCHAR* fmt, void* loc, __builtin_ms_va_list ap)
{
    (void) opt; (void) loc;
    return ms_vformat_w(buf, n, fmt, ap);
}
static WINAPI int w___stdio_common_vswprintf_s(uint64_t opt, WCHAR* buf, size_t n, const WCHAR* fmt, void* loc, __builtin_ms_va_list ap)
{
    return w___stdio_common_vswprintf(opt, buf, n, fmt, loc, ap);
}
static WINAPI int w___stdio_common_vfprintf(uint64_t opt, void* f, const char* fmt, void* loc, __builtin_ms_va_list ap)
{
    (void) opt; (void) loc;
    char tmp[4096];
    int n = ms_vformat(tmp, sizeof tmp, fmt, ap, 0);
    FILE* s = fix_stream(f);
    if (s == stdout || s == stderr) {
        if (win_debug) fputs(tmp, stderr);
    } else {
        fputs(tmp, s);
    }
    return n;
}
static WINAPI int w___stdio_common_vfwprintf(uint64_t opt, void* f, const WCHAR* fmt, void* loc, __builtin_ms_va_list ap)
{
    (void) opt; (void) loc;
    WCHAR tmp[4096];
    int n = ms_vformat_w(tmp, 4096, fmt, ap);
    char* a = w2a(tmp);
    FILE* s = fix_stream(f);
    if (s == stdout || s == stderr) {
        if (win_debug) fputs(a, stderr);
    } else {
        fputs(a, s);
    }
    free(a);
    return n;
}

static FILE* open_mapped(const char* winpath, const char* mode)
{
    char* p = map_path(winpath);
    char m[8] = {0};
    for (size_t i = 0, j = 0; mode[i] && j < 6; i++)
        if (strchr("rwab+", mode[i]))
            m[j++] = mode[i];
    if (strchr(m, 'w') || strchr(m, 'a'))
        mkdirs_for(p);
    FILE* f = fopen(p, m);
    win_log("fopen(%s, %s) -> %s%s", winpath, mode, p, f ? "" : " (failed)");
    free(p);
    return f;
}
static WINAPI void* w__wfopen(const WCHAR* path, const WCHAR* mode)
{
    char *p = w2a(path), *m = w2a(mode);
    FILE* f = open_mapped(p, m);
    free(p); free(m);
    return f;
}
static WINAPI int w__wfopen_s(void** out, const WCHAR* path, const WCHAR* mode)
{
    *out = w__wfopen(path, mode);
    return *out ? 0 : ENOENT;
}
static WINAPI void* w__wfsopen(const WCHAR* path, const WCHAR* mode, int sh)
{
    (void) sh;
    return w__wfopen(path, mode);
}
static WINAPI int w_fopen_s(void** out, const char* path, const char* mode)
{
    *out = open_mapped(path, mode);
    return *out ? 0 : ENOENT;
}
static WINAPI int w_fclose(void* f) { FILE* s = fix_stream(f); return (s == stdout || s == stderr || s == stdin) ? 0 : fclose(s); }
static WINAPI int w_fflush(void* f) { return f ? fflush(fix_stream(f)) : fflush(NULL); }
static WINAPI size_t w_fread(void* b, size_t s, size_t n, void* f) { return fread(b, s, n, fix_stream(f)); }
static WINAPI size_t w_fread_s(void* b, size_t bs, size_t s, size_t n, void* f)
{
    if (s && n > bs / s) n = bs / s;
    return fread(b, s, n, fix_stream(f));
}
static WINAPI size_t w_fwrite(const void* b, size_t s, size_t n, void* f)
{
    FILE* st = fix_stream(f);
    if (st == stdout || st == stderr) {
        if (win_debug) fwrite(b, s, n, stderr);
        return n;
    }
    return fwrite(b, s, n, st);
}
static WINAPI int w_fputs(const char* s, void* f) { return w_fwrite(s, 1, strlen(s), f) ? 0 : -1; }
static WINAPI int w_putchar(int c) { if (win_debug) fputc(c, stderr); return c; }
static WINAPI int w_getchar(void) { return -1; }
static WINAPI long w_ftell(void* f) { return ftell(fix_stream(f)); }
static WINAPI int64_t w__ftelli64(void* f) { return ftello(fix_stream(f)); }
static WINAPI int w_fseek(void* f, long o, int w) { return fseek(fix_stream(f), o, w); }

/* ---- CRT: filesystem ---------------------------------------------------- */

static WINAPI int w__waccess(const WCHAR* path, int mode)
{
    char *a = w2a(path), *p = map_path(a);
    int r = access(p, mode & 6);
    win_log("access(%s) = %d", a, r);
    free(a); free(p);
    return r;
}
static WINAPI int w__waccess_s(const WCHAR* path, int mode) { return w__waccess(path, mode) ? ENOENT : 0; }
static WINAPI int w__access_s(const char* path, int mode)
{
    char* p = map_path(path);
    int r = access(p, mode & 6);
    free(p);
    return r ? ENOENT : 0;
}
static WINAPI int w__wmkdir(const WCHAR* path)
{
    char *a = w2a(path), *p = map_path(a);
    mkdirs_for(p);
    int r = mkdir(p, 0700);
    free(a); free(p);
    return r && errno != EEXIST ? -1 : 0;
}
static WINAPI int w__wremove(const WCHAR* path)
{
    char *a = w2a(path), *p = map_path(a);
    int r = remove(p);
    free(a); free(p);
    return r;
}
static WINAPI int w__wrename(const WCHAR* from, const WCHAR* to)
{
    char *a = w2a(from), *b = w2a(to), *p = map_path(a), *q = map_path(b);
    int r = rename(p, q);
    free(a); free(b); free(p); free(q);
    return r;
}

/* ---- CRT: strings, memory, math, time, misc ----------------------------- */

static WINAPI void* w_malloc(size_t n) { return malloc(n); }
static WINAPI void* w_calloc(size_t a, size_t b) { return calloc(a, b); }
static WINAPI void* w_realloc(void* p, size_t n) { return realloc(p, n); }
static WINAPI void w_free(void* p) { free(p); }
static WINAPI void* w_memset(void* p, int c, size_t n) { return memset(p, c, n); }
static WINAPI size_t w_strlen(const char* s) { return strlen(s); }
static WINAPI int w_strcmp(const char* a, const char* b) { return strcmp(a, b); }
static WINAPI int w_strncmp(const char* a, const char* b, size_t n) { return strncmp(a, b, n); }
static WINAPI int w__stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
static WINAPI int w_strcpy_s(char* d, size_t n, const char* s)
{
    size_t l = strlen(s);
    if (!d || l >= n) { if (d && n) d[0] = 0; return ERANGE; }
    memcpy(d, s, l + 1);
    return 0;
}
static WINAPI char* w_strtok_s(char* s, const char* delim, char** ctx) { return strtok_r(s, delim, ctx); }
static WINAPI long w_atol(const char* s) { return atol(s); }
static WINAPI int w_abs(int x) { return abs(x); }
static WINAPI double w_fabs(double x) { return fabs(x); }
static WINAPI int w__isnan(double x) { return isnan(x); }
static WINAPI int w__finite(double x) { return isfinite(x); }

static WINAPI size_t w_wcslen(const WCHAR* s) { return wlen(s); }
static WINAPI WCHAR* w_wcscpy(WCHAR* d, const WCHAR* s) { memmove(d, s, (wlen(s) + 1) * 2); return d; }
static WINAPI int w_wcscpy_s(WCHAR* d, size_t n, const WCHAR* s)
{
    size_t l = wlen(s);
    if (!d || l >= n) { if (d && n) d[0] = 0; return ERANGE; }
    memmove(d, s, (l + 1) * 2);
    return 0;
}
static WINAPI int w_wcsncpy_s(WCHAR* d, size_t n, const WCHAR* s, size_t cnt)
{
    size_t l = wlen(s);
    if (cnt != (size_t) -1 && l > cnt) l = cnt;
    if (!d || l >= n) { if (d && n) d[0] = 0; return ERANGE; }
    memmove(d, s, l * 2);
    d[l] = 0;
    return 0;
}
static WINAPI int w_wmemcpy_s(WCHAR* d, size_t n, const WCHAR* s, size_t cnt)
{
    if (cnt > n) return ERANGE;
    memmove(d, s, cnt * 2);
    return 0;
}
static WINAPI int w__wcsicmp(const WCHAR* a, const WCHAR* b)
{
    for (;; a++, b++) {
        int x = *a < 128 ? tolower(*a) : *a, y = *b < 128 ? tolower(*b) : *b;
        if (x != y || !x) return x - y;
    }
}

typedef int WINAPI (*ms_cmp)(const void*, const void*);
static WINAPI void w_qsort(void* base, size_t n, size_t sz, ms_cmp cmp)
{
    /* insertion sort for small n, heap-free shell sort otherwise */
    char* b = base;
    char* tmp = malloc(sz);
    for (size_t gap = n / 2; gap > 0; gap /= 2)
        for (size_t i = gap; i < n; i++) {
            memcpy(tmp, b + i * sz, sz);
            size_t j = i;
            while (j >= gap && cmp(b + (j - gap) * sz, tmp) > 0) {
                memcpy(b + j * sz, b + (j - gap) * sz, sz);
                j -= gap;
            }
            memcpy(b + j * sz, tmp, sz);
        }
    free(tmp);
}

static WINAPI int64_t w__time64(int64_t* t) { int64_t v = time(NULL); if (t) *t = v; return v; }
static WINAPI long w_clock(void) { return (long) (clock() * 1000 / CLOCKS_PER_SEC); }
static WINAPI int w__localtime64_s(struct tm* out, const int64_t* t)
{
    /* MSVC struct tm is 9 ints, same as the first 9 of glibc's. */
    time_t v = *t;
    struct tm tmp;
    localtime_r(&v, &tmp);
    memcpy(out, &tmp, 9 * sizeof(int));
    return 0;
}
static WINAPI size_t w_strftime(char* s, size_t n, const char* f, const struct tm* t)
{
    struct tm full = {0};
    memcpy(&full, t, 9 * sizeof(int));
    return strftime(s, n, f, &full);
}

static __thread int crt_errno;
static WINAPI int* w__errno(void) { return &crt_errno; }
static WINAPI void w__invalid_parameter_noinfo(void) { win_log("CRT invalid parameter"); }
static WINAPI void w__invalid_parameter_noinfo_noreturn(void) { fprintf(stderr, "goodix-engine: CRT invalid parameter (fatal)\n"); abort(); }
static WINAPI void w_abort(void) { fprintf(stderr, "goodix-engine: abort()\n"); abort(); }
static WINAPI void w_terminate(void) { fprintf(stderr, "goodix-engine: terminate()\n"); abort(); }

/* CRT startup for a DLL. */
typedef void WINAPI (*ms_pv)(void);
typedef int WINAPI (*ms_pi)(void);
static WINAPI void w__initterm(ms_pv* a, ms_pv* b) { for (; a < b; a++) if (*a) (*a)(); }
static WINAPI int w__initterm_e(ms_pi* a, ms_pi* b)
{
    for (; a < b; a++)
        if (*a) { int r = (*a)(); if (r) return r; }
    return 0;
}
typedef struct { ms_pv* first; ms_pv* last; ms_pv* end; } onexit_table;
static WINAPI int w__initialize_onexit_table(onexit_table* t) { if (t) t->first = t->last = t->end = NULL; return 0; }
static WINAPI int w__register_onexit_function(onexit_table* t, ms_pv fn) { (void) t; (void) fn; return 0; }
static WINAPI int w__execute_onexit_table(onexit_table* t) { (void) t; return 0; }
static WINAPI int w__crt_atexit(ms_pv fn) { (void) fn; return 0; }
static WINAPI int w__crt_at_quick_exit(ms_pv fn) { (void) fn; return 0; }
static WINAPI void w__cexit(void) {}
static WINAPI int w__seh_filter_dll(DWORD code, void* ep) { (void) code; (void) ep; return 0; }
static WINAPI int w__configure_narrow_argv(int mode) { (void) mode; return 0; }
static WINAPI int w__initialize_narrow_environment(void) { return 0; }

/* ---- threads ------------------------------------------------------------ */

typedef DWORD WINAPI (*ms_thread_fn)(void*);
typedef unsigned WINAPI (*ms_beginthread_fn)(void*);
struct thread_start { ms_thread_fn fn; void* arg; };
static void* thread_tramp(void* p)
{
    struct thread_start s = *(struct thread_start*) p;
    free(p);
    win_thread_init();
    return (void*) (uintptr_t) s.fn(s.arg);
}
/* Handles are small heap objects tagged by type. */
enum { H_THREAD = 1, H_EVENT, H_FILE };
typedef struct {
    int type;
    pthread_t thread;
    pthread_mutex_t m;
    pthread_cond_t c;
    int signaled, manual;
    FILE* file;
} handle;

static WINAPI HANDLE w_CreateThread(void* sa, size_t stack, ms_thread_fn fn, void* arg, DWORD flags, DWORD* tid)
{
    (void) sa; (void) stack; (void) flags;
    handle* h = calloc(1, sizeof *h);
    h->type = H_THREAD;
    struct thread_start* s = malloc(sizeof *s);
    s->fn = fn; s->arg = arg;
    if (pthread_create(&h->thread, NULL, thread_tramp, s)) { free(h); free(s); return NULL; }
    if (tid) *tid = 1;
    win_log("CreateThread");
    return h;
}
static WINAPI uintptr_t w__beginthreadex(void* sec, unsigned stack, ms_beginthread_fn fn, void* arg, unsigned flags, unsigned* tid)
{
    return (uintptr_t) w_CreateThread(sec, stack, (ms_thread_fn) fn, arg, flags, (DWORD*) tid);
}
static WINAPI BOOL w_TerminateThread(HANDLE h, DWORD code)
{
    (void) code;
    handle* x = h;
    if (x && x->type == H_THREAD) pthread_cancel(x->thread);
    return 1;
}

static WINAPI HANDLE w_CreateEventW(void* sa, BOOL manual, BOOL initial, const WCHAR* name)
{
    (void) sa; (void) name;
    handle* h = calloc(1, sizeof *h);
    h->type = H_EVENT;
    pthread_mutex_init(&h->m, NULL);
    pthread_cond_init(&h->c, NULL);
    h->manual = manual;
    h->signaled = initial;
    return h;
}
static WINAPI BOOL w_SetEvent(HANDLE hh)
{
    handle* h = hh;
    if (!h || h->type != H_EVENT) return 0;
    pthread_mutex_lock(&h->m);
    h->signaled = 1;
    pthread_cond_broadcast(&h->c);
    pthread_mutex_unlock(&h->m);
    return 1;
}
static WINAPI BOOL w_ResetEvent(HANDLE hh)
{
    handle* h = hh;
    if (!h || h->type != H_EVENT) return 0;
    pthread_mutex_lock(&h->m);
    h->signaled = 0;
    pthread_mutex_unlock(&h->m);
    return 1;
}
static void deadline(struct timespec* ts, DWORD ms)
{
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += ms / 1000;
    ts->tv_nsec += (long) (ms % 1000) * 1000000;
    if (ts->tv_nsec >= 1000000000) { ts->tv_sec++; ts->tv_nsec -= 1000000000; }
}
static WINAPI DWORD w_WaitForSingleObject(HANDLE hh, DWORD ms)
{
    handle* h = hh;
    if (!h) return 0xFFFFFFFF;
    if (h->type == H_THREAD) {
        if (ms == 0xFFFFFFFF) { pthread_join(h->thread, NULL); return 0; }
        struct timespec ts;
        deadline(&ts, ms);
        return pthread_timedjoin_np(h->thread, NULL, &ts) ? 0x102 : 0;
    }
    if (h->type != H_EVENT) return 0;
    struct timespec ts;
    deadline(&ts, ms);
    int r = 0;
    pthread_mutex_lock(&h->m);
    while (!h->signaled && r == 0)
        r = ms == 0xFFFFFFFF ? pthread_cond_wait(&h->c, &h->m) : pthread_cond_timedwait(&h->c, &h->m, &ts);
    int got = h->signaled;
    if (got && !h->manual) h->signaled = 0;
    pthread_mutex_unlock(&h->m);
    return got ? 0 : 0x102 /* WAIT_TIMEOUT */;
}
static WINAPI DWORD w_WaitForMultipleObjects(DWORD n, HANDLE* hs, BOOL all, DWORD ms)
{
    /* Poll: the engine uses this only for its worker threads. */
    for (DWORD waited = 0;; waited += 5) {
        int ready = 0, first = -1;
        for (DWORD i = 0; i < n; i++)
            if (w_WaitForSingleObject(hs[i], 0) == 0) { ready++; if (first < 0) first = (int) i; }
        if ((all && ready == (int) n) || (!all && first >= 0)) return all ? 0 : (DWORD) first;
        if (ms != 0xFFFFFFFF && waited >= ms) return 0x102;
        usleep(5000);
    }
}
static WINAPI BOOL w_CloseHandle(HANDLE hh)
{
    handle* h = hh;
    if (!h || h == INVALID_HANDLE_VALUE) return 0;
    if (h->type == H_FILE && h->file) fclose(h->file);
    if (h->type == H_EVENT || h->type == H_FILE) free(h);
    return 1; /* thread handles leak; few are created */
}
static WINAPI void w_Sleep(DWORD ms) { usleep((useconds_t) ms * 1000); }

/* Critical sections: the 40-byte CRITICAL_SECTION holds a pointer to a
 * recursive mutex. */
static pthread_mutex_t cs_init_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t* cs_get(void* cs)
{
    pthread_mutex_t** slot = cs;
    if (!*slot) {
        pthread_mutex_lock(&cs_init_lock);
        if (!*slot) {
            pthread_mutexattr_t a;
            pthread_mutexattr_init(&a);
            pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
            pthread_mutex_t* m = malloc(sizeof *m);
            pthread_mutex_init(m, &a);
            *slot = m;
        }
        pthread_mutex_unlock(&cs_init_lock);
    }
    return *slot;
}
static WINAPI void w_InitializeCriticalSection(void* cs) { memset(cs, 0, 40); cs_get(cs); }
static WINAPI BOOL w_InitializeCriticalSectionEx(void* cs, DWORD spin, DWORD flags) { (void) spin; (void) flags; w_InitializeCriticalSection(cs); return 1; }
static WINAPI void w_EnterCriticalSection(void* cs) { pthread_mutex_lock(cs_get(cs)); }
static WINAPI void w_LeaveCriticalSection(void* cs) { pthread_mutex_unlock(cs_get(cs)); }
static WINAPI void w_DeleteCriticalSection(void* cs) { (void) cs; }

/* Condition variables: the 8-byte CONDITION_VARIABLE holds a pointer. */
static pthread_cond_t* cv_get(void* cv)
{
    pthread_cond_t** slot = cv;
    if (!*slot) {
        pthread_mutex_lock(&cs_init_lock);
        if (!*slot) { pthread_cond_t* c = malloc(sizeof *c); pthread_cond_init(c, NULL); *slot = c; }
        pthread_mutex_unlock(&cs_init_lock);
    }
    return *slot;
}
static WINAPI void w_InitializeConditionVariable(void* cv) { *(void**) cv = NULL; cv_get(cv); }
static WINAPI void w_WakeAllConditionVariable(void* cv) { pthread_cond_broadcast(cv_get(cv)); }
static WINAPI BOOL w_SleepConditionVariableCS(void* cv, void* cs, DWORD ms)
{
    if (ms == 0xFFFFFFFF) return !pthread_cond_wait(cv_get(cv), cs_get(cs));
    struct timespec ts;
    deadline(&ts, ms);
    return !pthread_cond_timedwait(cv_get(cv), cs_get(cs), &ts);
}

/* Interlocked singly-linked lists (used by the CRT). */
static pthread_mutex_t slist_lock = PTHREAD_MUTEX_INITIALIZER;
static WINAPI void w_InitializeSListHead(void* h) { memset(h, 0, 16); }
static WINAPI void* w_InterlockedPushEntrySList(void* head, void* entry)
{
    pthread_mutex_lock(&slist_lock);
    void** h = head;
    void* old = h[0];
    *(void**) entry = old;
    h[0] = entry;
    pthread_mutex_unlock(&slist_lock);
    return old;
}
static WINAPI void* w_InterlockedFlushSList(void* head)
{
    pthread_mutex_lock(&slist_lock);
    void** h = head;
    void* old = h[0];
    h[0] = NULL;
    pthread_mutex_unlock(&slist_lock);
    return old;
}

/* Fiber-local storage: per-thread slots. */
#define NFLS 128
static __thread void* fls[NFLS];
static int fls_next = 1;
static WINAPI DWORD w_FlsAlloc(void* cb) { (void) cb; return fls_next < NFLS ? (DWORD) fls_next++ : 0xFFFFFFFF; }
static WINAPI void* w_FlsGetValue(DWORD i) { return i < NFLS ? fls[i] : NULL; }
static WINAPI BOOL w_FlsSetValue(DWORD i, void* v) { if (i >= NFLS) return 0; fls[i] = v; return 1; }
static WINAPI BOOL w_FlsFree(DWORD i) { (void) i; return 1; }

/* ---- process, time, errors ---------------------------------------------- */

static WINAPI DWORD w_GetLastError(void) { return last_error; }
static WINAPI void w_SetLastError(DWORD e) { last_error = e; }
static WINAPI DWORD w_GetCurrentProcessId(void) { return (DWORD) getpid(); }
static WINAPI DWORD w_GetCurrentThreadId(void) { return (DWORD) gettid(); }
static WINAPI HANDLE w_GetCurrentProcess(void) { return INVALID_HANDLE_VALUE; }
static WINAPI BOOL w_TerminateProcess(HANDLE h, unsigned code) { (void) h; fprintf(stderr, "goodix-engine: TerminateProcess(%u)\n", code); _exit((int) code); }
static WINAPI BOOL w_IsDebuggerPresent(void) { return 0; }
static WINAPI BOOL w_IsProcessorFeaturePresent(DWORD f)
{
    /* SSE/SSE2/SSE3 and friends yes; never claim __fastfail (23). */
    return f == 6 || f == 7 || f == 10 || f == 13 || f == 17;
}
static WINAPI void w_GetStartupInfoW(void* si) { memset(si, 0, 104); *(DWORD*) si = 104; }
static WINAPI void* w_GetModuleHandleW(const WCHAR* name)
{
    if (!name) return win_main_image ? win_main_image->base : NULL;
    char* a = w2a(name);
    void* r = strcasestr(a, "GoodixEngineAdapter") && win_main_image ? win_main_image->base : NULL;
    win_log("GetModuleHandleW(%s) = %p", a, r);
    free(a);
    return r;
}
static WINAPI void* w_EncodePointer(void* p) { return p; }
static WINAPI void* w_LocalFree(void* p) { free(p); return NULL; }
static WINAPI void* w_GetProcessHeap(void) { return (void*) 1; }
static WINAPI void* w_HeapAlloc(void* h, DWORD flags, size_t n) { (void) h; return flags & 8 ? calloc(1, n) : malloc(n); }
static WINAPI BOOL w_HeapFree(void* h, DWORD flags, void* p) { (void) h; (void) flags; free(p); return 1; }

static WINAPI BOOL w_QueryPerformanceCounter(int64_t* c)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    *c = ts.tv_sec * 10000000LL + ts.tv_nsec / 100;
    return 1;
}
static WINAPI void w_GetSystemTimeAsFileTime(uint64_t* ft)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    *ft = (uint64_t) ts.tv_sec * 10000000ULL + ts.tv_nsec / 100 + 116444736000000000ULL;
}
static WINAPI void w_GetLocalTime(uint16_t* st)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm t;
    localtime_r(&ts.tv_sec, &t);
    st[0] = t.tm_year + 1900; st[1] = t.tm_mon + 1; st[2] = t.tm_wday; st[3] = t.tm_mday;
    st[4] = t.tm_hour; st[5] = t.tm_min; st[6] = t.tm_sec; st[7] = ts.tv_nsec / 1000000;
}
static WINAPI DWORD w_timeGetTime(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD) (ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
static WINAPI void w_OutputDebugStringW(const WCHAR* s)
{
    if (!win_debug) return;
    char* a = w2a(s);
    fprintf(stderr, "[engine dbg] %s", a);
    free(a);
}
static WINAPI int w_MultiByteToWideChar(unsigned cp, DWORD fl, const char* s, int n, WCHAR* d, int dn)
{
    (void) cp; (void) fl;
    if (n < 0) n = (int) strlen(s) + 1;
    if (!dn) return n;
    int i = 0;
    for (; i < n && i < dn; i++) d[i] = (unsigned char) s[i];
    return i;
}
static WINAPI int w_WideCharToMultiByte(unsigned cp, DWORD fl, const WCHAR* s, int n, char* d, int dn, const char* def, BOOL* used)
{
    (void) cp; (void) fl; (void) def;
    if (used) *used = 0;
    if (n < 0) n = (int) wlen(s) + 1;
    if (!dn) return n;
    int i = 0;
    for (; i < n && i < dn; i++) d[i] = s[i] < 128 ? (char) s[i] : '?';
    return i;
}
static WINAPI DWORD w_GetSystemDirectoryW(WCHAR* buf, DWORD n)
{
    const char* s = "C:\\Windows\\System32";
    DWORD l = (DWORD) strlen(s);
    if (n <= l) return l + 1;
    for (DWORD i = 0; i <= l; i++) buf[i] = (unsigned char) s[i];
    return l;
}

/* ---- files via HANDLEs -------------------------------------------------- */

static WINAPI HANDLE w_CreateFileW(const WCHAR* path, DWORD access, DWORD share, void* sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    (void) share; (void) sa; (void) flags; (void) tmpl;
    char* a = w2a(path);
    if (!strncmp(a, "\\\\.\\", 4)) { /* device paths (SGX driver etc.) */
        win_log("CreateFileW(%s): device, refused", a);
        free(a);
        last_error = ERROR_FILE_NOT_FOUND;
        return INVALID_HANDLE_VALUE;
    }
    const char* mode;
    int wr = access & 0x40000000; /* GENERIC_WRITE */
    if (disp == 2 /* CREATE_ALWAYS */ || disp == 1 /* CREATE_NEW */) mode = "w+b";
    else if (disp == 4 /* OPEN_ALWAYS */) mode = "a+b";
    else mode = wr ? "r+b" : "rb";
    FILE* f = open_mapped(a, mode);
    if (f && disp == 4) fseek(f, 0, SEEK_SET);
    free(a);
    if (!f) { last_error = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    handle* h = calloc(1, sizeof *h);
    h->type = H_FILE;
    h->file = f;
    return h;
}
static WINAPI BOOL w_ReadFile(HANDLE hh, void* b, DWORD n, DWORD* got, void* ov)
{
    (void) ov;
    handle* h = hh;
    if (!h || h == INVALID_HANDLE_VALUE || h->type != H_FILE) return 0;
    size_t r = fread(b, 1, n, h->file);
    if (got) *got = (DWORD) r;
    return 1;
}
static WINAPI BOOL w_WriteFile(HANDLE hh, const void* b, DWORD n, DWORD* put, void* ov)
{
    (void) ov;
    handle* h = hh;
    if (!h || h == INVALID_HANDLE_VALUE || h->type != H_FILE) return 0;
    size_t r = fwrite(b, 1, n, h->file);
    if (put) *put = (DWORD) r;
    return 1;
}
static WINAPI DWORD w_SetFilePointer(HANDLE hh, int32_t lo, int32_t* hi, DWORD how)
{
    handle* h = hh;
    if (!h || h->type != H_FILE) return 0xFFFFFFFF;
    int64_t off = hi ? ((int64_t) *hi << 32) | (uint32_t) lo : lo;
    fseeko(h->file, off, (int) how);
    int64_t pos = ftello(h->file);
    if (hi) *hi = (int32_t) (pos >> 32);
    return (DWORD) pos;
}
static WINAPI DWORD w_GetFileSize(HANDLE hh, DWORD* hi)
{
    handle* h = hh;
    if (!h || h->type != H_FILE) return 0xFFFFFFFF;
    struct stat st;
    fstat(fileno(h->file), &st);
    if (hi) *hi = (DWORD) (st.st_size >> 32);
    return (DWORD) st.st_size;
}
static WINAPI BOOL w_DeleteFileW(const WCHAR* path) { return w__wremove(path) == 0; }
static WINAPI BOOL w_CopyFileW(const WCHAR* from, const WCHAR* to, BOOL fail_if_exists)
{
    (void) fail_if_exists;
    char *a = w2a(from), *b = w2a(to);
    FILE *i = open_mapped(a, "rb"), *o = i ? open_mapped(b, "wb") : NULL;
    char buf[8192];
    size_t n;
    while (i && o && (n = fread(buf, 1, sizeof buf, i)) > 0) fwrite(buf, 1, n, o);
    if (i) fclose(i);
    if (o) fclose(o);
    free(a); free(b);
    return i && o;
}
static WINAPI BOOL w_CreateDirectoryA(const char* path, void* sa)
{
    (void) sa;
    char* p = map_path(path);
    mkdirs_for(p);
    int r = mkdir(p, 0700);
    free(p);
    return !r || errno == EEXIST;
}
static WINAPI HANDLE w_FindFirstFileW(const WCHAR* pat, void* data) { (void) pat; (void) data; last_error = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
static WINAPI BOOL w_GetDiskFreeSpaceExW(const WCHAR* d, uint64_t* a, uint64_t* t, uint64_t* f)
{
    (void) d;
    if (a) *a = 1ULL << 34;
    if (t) *t = 1ULL << 36;
    if (f) *f = 1ULL << 34;
    return 1;
}
static WINAPI BOOL w_DeviceIoControl(HANDLE h, DWORD code, void* in, DWORD inn, void* out, DWORD outn, DWORD* ret, void* ov)
{
    (void) h; (void) in; (void) inn; (void) out; (void) outn; (void) ov;
    win_log("DeviceIoControl(0x%x) refused", code);
    if (ret) *ret = 0;
    last_error = ERROR_NOT_SUPPORTED;
    return 0;
}
static WINAPI BOOL w_GetOverlappedResult(HANDLE h, void* ov, DWORD* n, BOOL wait) { (void) h; (void) ov; (void) wait; if (n) *n = 0; return 0; }

/* ---- exceptions: none expected; report if they happen ------------------- */

static WINAPI void w_RaiseException(DWORD code, DWORD flags, DWORD n, const uintptr_t* args)
{
    (void) flags; (void) n; (void) args;
    fprintf(stderr, "goodix-engine: the DLL raised exception 0x%08x\n", code);
    abort();
}
static WINAPI void w_RtlUnwindEx(void) { fprintf(stderr, "goodix-engine: RtlUnwindEx\n"); abort(); }
static WINAPI void w_RtlCaptureContext(void* ctx) { memset(ctx, 0, 1232); }
static WINAPI void* w_RtlLookupFunctionEntry(uint64_t pc, uint64_t* base, void* h) { (void) pc; (void) h; if (base) *base = 0; return NULL; }
static WINAPI void* w_RtlVirtualUnwind(void) { return NULL; }
static WINAPI int w___C_specific_handler(void) { return 1; /* ExceptionContinueSearch */ }
static WINAPI long w_UnhandledExceptionFilter(void* ep) { (void) ep; return 0; }
static WINAPI void* w_SetUnhandledExceptionFilter(void* f) { (void) f; return NULL; }
static WINAPI void* w_RtlPcToFileHeader(void* pc, void** base)
{
    pe_image* img = win_main_image;
    void* b = img && (uint8_t*) pc >= img->base && (uint8_t*) pc < img->base + img->size ? img->base : NULL;
    if (base) *base = b;
    return b;
}

/* ---- registry, ETW, COM, power, dumps: "not available" ------------------ */

static WINAPI int32_t w_RegOpenKeyExW(void* k, const WCHAR* sub, DWORD o, DWORD s, void** out)
{
    (void) k; (void) o; (void) s;
    if (win_debug) { char* a = w2a(sub); win_log("RegOpenKeyExW(%s)", a); free(a); }
    if (out) *out = NULL;
    return ERROR_FILE_NOT_FOUND;
}
static WINAPI int32_t w_RegCreateKeyExW(void* k, const WCHAR* sub, DWORD r, WCHAR* cls, DWORD o, DWORD s, void* sa, void** out, DWORD* disp)
{
    (void) k; (void) sub; (void) r; (void) cls; (void) o; (void) s; (void) sa; (void) disp;
    if (out) *out = NULL;
    return ERROR_FILE_NOT_FOUND;
}
static WINAPI int32_t w_RegQueryValueExW(void* k, const WCHAR* n, DWORD* r, DWORD* t, void* d, DWORD* l)
{
    (void) k; (void) r; (void) t; (void) d; (void) l;
    if (win_debug) { char* a = w2a(n); win_log("RegQueryValueExW(%s)", a); free(a); }
    return ERROR_FILE_NOT_FOUND;
}
static WINAPI int32_t w_RegSetValueExW(void* k, const WCHAR* n, DWORD r, DWORD t, const void* d, DWORD l) { (void) k; (void) n; (void) r; (void) t; (void) d; (void) l; return 0; }
static WINAPI int32_t w_RegCloseKey(void* k) { (void) k; return 0; }
static WINAPI int32_t w_RegOpenCurrentUser(DWORD a, void** out) { (void) a; if (out) *out = NULL; return ERROR_FILE_NOT_FOUND; }
static WINAPI BOOL w_LookupAccountNameW(void) { last_error = ERROR_NOT_SUPPORTED; return 0; }
static WINAPI DWORD w_EventRegister(const void* g, void* cb, void* ctx, uint64_t* h) { (void) g; (void) cb; (void) ctx; if (h) *h = 0; return 0; }
static WINAPI DWORD w_EventUnregister(uint64_t h) { (void) h; return 0; }
static WINAPI DWORD w_EventSetInformation(void) { return 0; }
static WINAPI int32_t w_CoInitializeEx(void* r, DWORD m) { (void) r; (void) m; return S_OK; }
static WINAPI void w_CoUninitialize(void) {}
static WINAPI int32_t w_CoInitializeSecurity(void) { return S_OK; }
static WINAPI int32_t w_CoSetProxyBlanket(void) { return E_NOTIMPL; }
static WINAPI int32_t w_CoCreateInstance(const void* c, void* o, DWORD ctx, const void* iid, void** out) { (void) c; (void) o; (void) ctx; (void) iid; if (out) *out = NULL; return E_NOTIMPL; }
static WINAPI int32_t w_CoCreateGuid(void* g) { getrandom(g, 16, 0); return S_OK; }
static WINAPI DWORD w_PowerSettingRegisterNotification(const void* g, DWORD f, void* r, void** h) { (void) g; (void) f; (void) r; if (h) *h = NULL; return 0; }
static WINAPI DWORD w_PowerSettingUnregisterNotification(void* h) { (void) h; return 0; }
static WINAPI BOOL w_MiniDumpWriteDump(void) { return 0; }

/* ---- the table ---------------------------------------------------------- */

#define E(n) { NULL, #n, (void*) w_##n }
pe_export winapi_table[] = {
    /* KERNEL32 */
    E(RaiseException), E(RtlUnwindEx), E(InterlockedPushEntrySList), E(InterlockedFlushSList),
    E(FlsAlloc), E(FlsGetValue), E(FlsSetValue), E(FlsFree),
    E(InitializeCriticalSection), E(InitializeCriticalSectionEx), E(EnterCriticalSection),
    E(LeaveCriticalSection), E(DeleteCriticalSection), E(GetModuleHandleW), E(GetStartupInfoW),
    E(Sleep), E(GetProcessHeap), E(HeapFree), E(HeapAlloc), E(GetLastError), E(SetLastError),
    E(WaitForMultipleObjects), E(WaitForSingleObject), E(DeleteFileW), E(OutputDebugStringW),
    E(CloseHandle), E(SetEvent), E(ResetEvent), E(CreateEventW), E(GetCurrentProcessId),
    E(CreateThread), E(GetCurrentThreadId), E(GetLocalTime), E(CopyFileW),
    E(MultiByteToWideChar), E(WideCharToMultiByte), E(GetDiskFreeSpaceExW), E(IsDebuggerPresent),
    E(RtlPcToFileHeader), E(GetSystemDirectoryW), E(TerminateThread), E(InitializeSListHead),
    E(GetOverlappedResult), E(CreateDirectoryA), E(CreateFileW), E(ReadFile), E(SetFilePointer),
    E(GetFileSize), E(WriteFile), E(SetUnhandledExceptionFilter), E(GetCurrentProcess),
    E(EncodePointer), E(QueryPerformanceCounter), E(DeviceIoControl), E(FindFirstFileW),
    E(GetSystemTimeAsFileTime), E(LocalFree), E(__C_specific_handler), E(RtlCaptureContext),
    E(RtlLookupFunctionEntry), E(RtlVirtualUnwind), E(UnhandledExceptionFilter),
    E(TerminateProcess), E(IsProcessorFeaturePresent), E(InitializeConditionVariable),
    E(WakeAllConditionVariable), E(SleepConditionVariableCS),
    /* ADVAPI32 */
    E(RegOpenCurrentUser), E(EventUnregister), E(EventRegister), E(RegSetValueExW),
    E(RegQueryValueExW), E(RegOpenKeyExW), E(RegCreateKeyExW), E(LookupAccountNameW),
    E(EventSetInformation), E(RegCloseKey),
    /* OLE32, dbghelp, WINMM, power */
    E(CoUninitialize), E(CoInitializeEx), E(CoInitializeSecurity), E(CoSetProxyBlanket),
    E(CoCreateInstance), E(CoCreateGuid), E(MiniDumpWriteDump), E(timeGetTime),
    E(PowerSettingRegisterNotification), E(PowerSettingUnregisterNotification),
    /* UCRT */
    E(qsort), E(abs), E(__stdio_common_vfwprintf), E(fflush), E(__stdio_common_vswprintf),
    E(__stdio_common_vsprintf), E(__stdio_common_vfprintf), E(_wfopen), E(__stdio_common_vswprintf_s),
    E(__stdio_common_vsprintf_s), E(_wfopen_s), E(__acrt_iob_func), E(ftell), E(fwrite),
    E(_ftelli64), E(fseek), E(fread), E(fclose), E(_wfsopen), E(__stdio_common_vsnprintf_s),
    E(fputs), E(putchar), E(getchar), E(fopen_s), E(fread_s),
    E(_wremove), E(_wrename), E(_waccess), E(_waccess_s), E(_access_s), E(_wmkdir),
    E(_isnan), E(fabs), E(_finite), E(strftime), E(clock), E(_localtime64_s), E(_time64),
    E(wcscpy), E(memset), E(wcsncpy_s), E(strcpy_s), E(strncmp), E(wcscpy_s), E(wcslen),
    E(_wcsicmp), E(wmemcpy_s), E(strtok_s), E(_stricmp), E(strcmp), E(strlen),
    E(_beginthreadex), E(terminate), E(_cexit), E(_crt_at_quick_exit), E(_errno),
    E(_invalid_parameter_noinfo), E(_crt_atexit), E(_initterm_e), E(_execute_onexit_table),
    E(_invalid_parameter_noinfo_noreturn), E(_register_onexit_function),
    E(_initialize_onexit_table), E(abort), E(_initialize_narrow_environment),
    E(_seh_filter_dll), E(_configure_narrow_argv), E(_initterm),
    E(realloc), E(free), E(malloc), E(calloc), E(atol),
    { NULL, NULL, NULL },
};