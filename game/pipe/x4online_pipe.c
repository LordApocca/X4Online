#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "advapi32.lib")

#define XO_API __declspec(dllexport)
#define XO_SLOTS 8
#define XO_MAX_MSG (16 * 1024 * 1024)
#define XO_VERSION 31

static HANDLE g_pipe[XO_SLOTS];
static DWORD g_error;

static HANDLE slot_handle(int slot)
{
    if (slot < 0 || slot >= XO_SLOTS) {
        g_error = ERROR_INVALID_HANDLE;
        return NULL;
    }
    if (!g_pipe[slot]) g_error = ERROR_INVALID_HANDLE;
    return g_pipe[slot];
}

#define XO_REPLAY_HANDLE ((HANDLE)(LONG_PTR)-2)

static FILE *g_rec;
static ULONGLONG g_rec_t0;
static int g_rec_tried;
static char *g_rep;
static size_t g_rep_len, g_rep_pos;
static ULONGLONG g_rep_t0;
static int g_replay = -1;

static void rec_open(void)
{
    char path[MAX_PATH];
    if (g_rec_tried) return;
    g_rec_tried = 1;
    if (GetEnvironmentVariableA("X4O_RECORD", path, sizeof path) > 0) fopen_s(&g_rec, path, "ab");
    g_rec_t0 = GetTickCount64();
}

static void rec_msg(char dir, int slot, const char *data, int len)
{
    if (!g_rec || len < 0) return;
    fprintf(g_rec, "%llu %c %d %d\n", GetTickCount64() - g_rec_t0, dir, slot, len);
    fwrite(data, 1, (size_t)len, g_rec);
    fputc('\n', g_rec);
    fflush(g_rec);
}

static int replay_on(void)
{
    if (g_replay < 0) {
        char path[MAX_PATH];
        g_replay = 0;
        if (GetEnvironmentVariableA("X4O_REPLAY", path, sizeof path) > 0) {
            FILE *f = NULL;
            if (fopen_s(&f, path, "rb") == 0 && f) {
                long n;
                fseek(f, 0, SEEK_END);
                n = ftell(f);
                fseek(f, 0, SEEK_SET);
                g_rep = (char *)malloc((size_t)n + 1);
                if (g_rep && n >= 0) {
                    g_rep_len = fread(g_rep, 1, (size_t)n, f);
                    g_rep[g_rep_len] = 0;
                    g_replay = 1;
                }
                fclose(f);
            }
        }
    }
    return g_replay == 1;
}

static int replay_next(size_t *start, int *len)
{
    while (g_rep_pos < g_rep_len) {
        unsigned long long t;
        char dir;
        int slot, n, used = 0;
        if (sscanf_s(g_rep + g_rep_pos, "%llu %c %d %d\n%n", &t, &dir, 1, &slot, &n, &used) < 4 || used <= 0 || n < 0) {
            g_rep_pos = g_rep_len;
            return 0;
        }
        if (g_rep_pos + (size_t)used + (size_t)n > g_rep_len) {
            g_rep_pos = g_rep_len;
            return 0;
        }
        if (dir != 'I') {
            g_rep_pos += (size_t)used + (size_t)n + 1;
            continue;
        }
        if (GetTickCount64() - g_rep_t0 < t) return 0;
        *start = g_rep_pos + (size_t)used;
        *len = n;
        return 1;
    }
    return 0;
}

XO_API int xo_version(void) { return XO_VERSION; }

XO_API unsigned int xo_error(void) { return g_error; }

XO_API const char *xo_command_line(void) { return GetCommandLineA(); }

static PSID token_user(HANDLE process, BYTE *buf, DWORD size)
{
    HANDLE tok;
    DWORD len = 0;
    BOOL ok;
    if (!OpenProcessToken(process, TOKEN_QUERY, &tok)) return NULL;
    ok = GetTokenInformation(tok, TokenUser, buf, size, &len);
    CloseHandle(tok);
    return ok ? ((TOKEN_USER *)buf)->User.Sid : NULL;
}

static BOOL server_is_same_user(HANDLE h)
{
    ULONG pid = 0;
    HANDLE proc;
    BYTE mine[256], theirs[256];
    PSID a, b;
    BOOL same;
    if (!GetNamedPipeServerProcessId(h, &pid) || pid == 0) return FALSE;
    proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return FALSE;
    a = token_user(GetCurrentProcess(), mine, sizeof mine);
    b = token_user(proc, theirs, sizeof theirs);
    same = a && b && EqualSid(a, b);
    CloseHandle(proc);
    return same;
}

static int out_init(int s);

XO_API int xo_open(const char *name)
{
    char path[512];
    int slot;
    HANDLE h;
    DWORD mode = PIPE_READMODE_MESSAGE;

    if (!name || !*name) {
        g_error = ERROR_INVALID_NAME;
        return -1;
    }
    rec_open();
    if (replay_on()) {
        if (g_pipe[0]) {
            g_error = ERROR_TOO_MANY_OPEN_FILES;
            return -1;
        }
        g_pipe[0] = XO_REPLAY_HANDLE;
        g_rep_t0 = GetTickCount64();
        return 0;
    }
    for (slot = 0; slot < XO_SLOTS && g_pipe[slot]; slot++) {}
    if (slot == XO_SLOTS) {
        g_error = ERROR_TOO_MANY_OPEN_FILES;
        return -1;
    }
    if (name[0] == '\\') {
        if (strncmp(name, "\\\\.\\pipe\\", 9) != 0 || !name[9]) {
            g_error = ERROR_INVALID_NAME;
            return -1;
        }
        strncpy_s(path, sizeof path, name, _TRUNCATE);
    } else {
        strcpy_s(path, sizeof path, "\\\\.\\pipe\\");
        strncat_s(path, sizeof path, name, _TRUNCATE);
    }
    h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                    SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION | FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        g_error = GetLastError();
        return -1;
    }
    if (!server_is_same_user(h)) {
        CloseHandle(h);
        g_error = ERROR_ACCESS_DENIED;
        return -1;
    }
    if (!SetNamedPipeHandleState(h, &mode, NULL, NULL)) {
        g_error = GetLastError();
        CloseHandle(h);
        return -1;
    }
    if (!out_init(slot)) {
        g_error = GetLastError();
        CloseHandle(h);
        return -1;
    }
    g_pipe[slot] = h;
    return slot;
}

#define XO_WRITE_LIMIT_MS 30000
#define XO_QUEUE_MAX ((size_t)64 * 1024 * 1024)
#define XO_READ_WAIT_MS 2000
#define XO_CLOSE_FLUSH_MS 200

typedef struct xo_out {
    struct xo_out *next;
    int len;
    char data[1];
} xo_out;

static struct {
    OVERLAPPED ov;
    HANDLE rd_evt;
    xo_out *busy;
    xo_out *head, *tail;
    size_t queued;
    ULONGLONG since;
} g_out[XO_SLOTS];

static DWORD g_write_limit = XO_WRITE_LIMIT_MS;

static int out_init(int s)
{
    memset(&g_out[s], 0, sizeof g_out[s]);
    g_out[s].ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    g_out[s].rd_evt = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (g_out[s].ov.hEvent && g_out[s].rd_evt) return 1;
    if (g_out[s].ov.hEvent) CloseHandle(g_out[s].ov.hEvent);
    if (g_out[s].rd_evt) CloseHandle(g_out[s].rd_evt);
    memset(&g_out[s], 0, sizeof g_out[s]);
    return 0;
}

XO_API int xo_write_limit(int ms)
{
    if (ms >= 0) g_write_limit = ms > 0 ? (DWORD)ms : XO_WRITE_LIMIT_MS;
    return (int)g_write_limit;
}

static int out_pump(int s)
{
    HANDLE h = g_pipe[s];
    for (;;) {
        if (g_out[s].busy) {
            DWORD done = 0, err;
            if (!GetOverlappedResult(h, &g_out[s].ov, &done, FALSE)) {
                err = GetLastError();
                if (err == ERROR_IO_INCOMPLETE) {
                    if (GetTickCount64() - g_out[s].since < g_write_limit) return 0;
                    err = ERROR_TIMEOUT;
                }
                g_error = err;
                return -1;
            }
            g_out[s].queued -= (size_t)g_out[s].busy->len;
            free(g_out[s].busy);
            g_out[s].busy = NULL;
        }
        if (!g_out[s].head) return 0;
        {
            xo_out *m = g_out[s].head;
            HANDLE ev = g_out[s].ov.hEvent;
            DWORD err;
            g_out[s].head = m->next;
            if (!g_out[s].head) g_out[s].tail = NULL;
            memset(&g_out[s].ov, 0, sizeof g_out[s].ov);
            g_out[s].ov.hEvent = ev;
            ResetEvent(ev);
            g_out[s].busy = m;
            g_out[s].since = GetTickCount64();
            if (!WriteFile(h, m->data, (DWORD)m->len, NULL, &g_out[s].ov)) {
                err = GetLastError();
                if (err != ERROR_IO_PENDING) {
                    g_out[s].queued -= (size_t)m->len;
                    free(m);
                    g_out[s].busy = NULL;
                    g_error = err;
                    return -1;
                }
            }
        }
    }
}

XO_API int xo_pending(int slot)
{
    HANDLE h = slot_handle(slot);
    DWORD avail = 0, left = 0;
    if (!h) return -1;
    if (h == XO_REPLAY_HANDLE) {
        size_t st;
        int n;
        return replay_next(&st, &n) ? (n > 0 ? n : 1) : 0;
    }
    if (out_pump(slot) < 0) return -1;
    if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, &left)) {
        g_error = GetLastError();
        return -1;
    }
    if (avail == 0) return 0;
    return (int)(left ? left : avail);
}

static int read_part(int s, char *buf, DWORD cap, DWORD *got)
{
    HANDLE h = g_pipe[s];
    OVERLAPPED ov;
    DWORD err;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = g_out[s].rd_evt;
    ResetEvent(ov.hEvent);
    *got = 0;
    if (!ReadFile(h, buf, cap, NULL, &ov)) {
        err = GetLastError();
        if (err == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ov.hEvent, XO_READ_WAIT_MS) != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                GetOverlappedResult(h, &ov, got, TRUE);
                g_error = ERROR_TIMEOUT;
                return -1;
            }
        } else if (err != ERROR_MORE_DATA) {
            g_error = err;
            return -1;
        }
    }
    if (GetOverlappedResult(h, &ov, got, FALSE)) return 0;
    err = GetLastError();
    if (err == ERROR_MORE_DATA) return 1;
    g_error = err;
    return -1;
}

static int drain_message(int s)
{
    static char scratch[1 << 16];
    for (;;) {
        DWORD got = 0;
        int r = read_part(s, scratch, sizeof scratch, &got);
        if (r <= 0) return r;
    }
}

XO_API int xo_read_alloc(int slot, char **out)
{
    HANDLE h = slot_handle(slot);
    int pending;
    size_t cap, total = 0;
    char *buf;

    *out = NULL;
    if (!h) return -1;
    if (h == XO_REPLAY_HANDLE) {
        size_t st;
        int n;
        if (!replay_next(&st, &n)) return 0;
        buf = (char *)malloc((size_t)n + 1);
        if (!buf) {
            g_error = ERROR_NOT_ENOUGH_MEMORY;
            return -1;
        }
        memcpy(buf, g_rep + st, (size_t)n);
        g_rep_pos = st + (size_t)n + 1;
        rec_msg('I', slot, buf, n);
        *out = buf;
        return n;
    }
    pending = xo_pending(slot);
    if (pending <= 0) return pending;
    if (pending > XO_MAX_MSG) return drain_message(slot);
    cap = (size_t)pending < 4096 ? 4096 : (size_t)pending;
    buf = (char *)malloc(cap);
    if (!buf) {
        g_error = ERROR_NOT_ENOUGH_MEMORY;
        return -1;
    }
    for (;;) {
        DWORD got = 0;
        int r = read_part(slot, buf + total, (DWORD)(cap - total), &got);
        total += got;
        if (r == 0) break;
        if (r < 0) {
            free(buf);
            return -1;
        }
        {
            DWORD avail = 0, left = 0;
            size_t want;
            char *grown;
            PeekNamedPipe(h, NULL, 0, NULL, &avail, &left);
            if (total + left > XO_MAX_MSG) {
                free(buf);
                return drain_message(slot);
            }
            want = total + (left > cap ? left : cap);
            if (want > XO_MAX_MSG) want = XO_MAX_MSG;
            grown = (char *)realloc(buf, want);
            if (!grown) {
                free(buf);
                g_error = ERROR_NOT_ENOUGH_MEMORY;
                return -1;
            }
            buf = grown;
            cap = want;
        }
    }
    if (total > 0x7fffffff) {
        free(buf);
        g_error = ERROR_BUFFER_OVERFLOW;
        return -1;
    }
    rec_msg('I', slot, buf, (int)total);
    *out = buf;
    return (int)total;
}

XO_API void xo_free(char *p) { free(p); }

XO_API int xo_write(int slot, const char *data, int len)
{
    HANDLE h = slot_handle(slot);
    xo_out *m;
    if (!h) return -1;
    if (len < 0) {
        g_error = ERROR_INVALID_PARAMETER;
        return -1;
    }
    rec_msg('O', slot, data, len);
    if (h == XO_REPLAY_HANDLE) return len;
    if (out_pump(slot) < 0) return -1;
    if (g_out[slot].queued + (size_t)len > XO_QUEUE_MAX) {
        g_error = ERROR_NOT_ENOUGH_QUOTA;
        return -1;
    }
    m = (xo_out *)malloc(offsetof(xo_out, data) + (size_t)len + 1);
    if (!m) {
        g_error = ERROR_NOT_ENOUGH_MEMORY;
        return -1;
    }
    m->next = NULL;
    m->len = len;
    memcpy(m->data, data, (size_t)len);
    if (g_out[slot].tail) g_out[slot].tail->next = m;
    else g_out[slot].head = m;
    g_out[slot].tail = m;
    g_out[slot].queued += (size_t)len;
    if (out_pump(slot) < 0) return -1;
    return len;
}

XO_API int xo_queued(int slot)
{
    if (slot < 0 || slot >= XO_SLOTS || !g_pipe[slot] || g_pipe[slot] == XO_REPLAY_HANDLE) return 0;
    out_pump(slot);
    return g_out[slot].queued > 0x7fffffff ? 0x7fffffff : (int)g_out[slot].queued;
}

XO_API void xo_close(int slot)
{
    if (slot >= 0 && slot < XO_SLOTS && g_pipe[slot]) {
        if (g_pipe[slot] != XO_REPLAY_HANDLE) {
            HANDLE h = g_pipe[slot];
            ULONGLONG until = GetTickCount64() + XO_CLOSE_FLUSH_MS;
            xo_out *m;
            while (g_out[slot].busy && out_pump(slot) == 0 && g_out[slot].busy) {
                ULONGLONG t = GetTickCount64();
                if (t >= until) break;
                WaitForSingleObject(g_out[slot].ov.hEvent, (DWORD)(until - t));
            }
            if (g_out[slot].busy) {
                DWORD done = 0;
                CancelIoEx(h, &g_out[slot].ov);
                GetOverlappedResult(h, &g_out[slot].ov, &done, TRUE);
                free(g_out[slot].busy);
            }
            for (m = g_out[slot].head; m;) {
                xo_out *next = m->next;
                free(m);
                m = next;
            }
            CloseHandle(h);
            if (g_out[slot].ov.hEvent) CloseHandle(g_out[slot].ov.hEvent);
            if (g_out[slot].rd_evt) CloseHandle(g_out[slot].rd_evt);
            memset(&g_out[slot], 0, sizeof g_out[slot]);
        }
        g_pipe[slot] = NULL;
    }
}

#define XO_OWNER_SCAN 200

typedef void *(*xo_lookup_t)(void *registry, unsigned long long id, int kind);
typedef void *(*xo_getowner_t)(void *obj);
typedef char (*xo_isclass_t)(void *obj, int classid);

static struct {
    int tried, ready, swapped;
    char why[200];
    unsigned char *registry;
    xo_lookup_t lookup;
    int owneroff, classoff;
    int container, controllable;
    unsigned char *player;
    void *saved;
} g_own;

typedef struct {
    unsigned char *registry, *player;
    unsigned char *lookup;
    int owneroff, classoff, classid;
} xo_shape;

static int rd32(const unsigned char *p) { int v; memcpy(&v, p, 4); return v; }

static int pat_parse(const char *s, short *pat, int max)
{
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') s++;
        if (!s[0] || !s[1]) break;
        pat[n++] = s[0] == '?' ? -1 : (short)strtol(s, NULL, 16);
        s += 2;
    }
    return n;
}

static const unsigned char *pat_find(const unsigned char *base, const char *text, int *count)
{
    short pat[200];
    int n = pat_parse(text, pat, 200), s, c = 0;
    const unsigned char *hit = NULL;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        const unsigned char *p, *e;
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE) || sec[s].Misc.VirtualSize < (DWORD)n) continue;
        p = base + sec[s].VirtualAddress;
        e = p + sec[s].Misc.VirtualSize - n;
        for (; p <= e; p++) {
            int i;
            if (*p != (unsigned char)pat[0]) continue;
            for (i = 1; i < n && (pat[i] < 0 || p[i] == (unsigned char)pat[i]); i++) {
            }
            if (i == n && !c++) hit = p;
        }
    }
    if (count) *count = c;
    return c == 1 ? hit : NULL;
}

static const unsigned char *rip_at(const unsigned char *p) { return p + 4 + rd32(p); }

static int owner_shape(const unsigned char *f, xo_shape *s)
{
    int i, ok = 0;
    memset(s, 0, sizeof *s);
    __try {
        for (i = 0; i + 7 < XO_OWNER_SCAN; i++) {
            const unsigned char *p = f + i;
            if (!s->registry && p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x0D) {
                s->registry = (unsigned char *)(p + 7 + rd32(p + 3));
                i += 6;
            } else if (s->registry && !s->lookup && p[0] == 0xE8) {
                s->lookup = (unsigned char *)(p + 5 + rd32(p + 1));
                i += 4;
            } else if (s->lookup && !s->classoff && p[0] == 0xBA && p[1] != 0 && p[2] == 0 && p[3] == 0
                       && p[4] == 0) {
                int j;
                for (j = 5; j < 16; j++) {
                    if (p[j] == 0xFF && p[j + 1] == 0x90) {
                        s->classid = rd32(p + 1);
                        s->classoff = rd32(p + j + 2);
                        break;
                    }
                }
            } else if (s->classoff && p[0] == 0xFF && p[1] == 0x90 && rd32(p + 2) != s->classoff
                       && p[6] == 0x48 && p[7] == 0x3B && (p[8] & 0xC7) == 0x05) {
                s->owneroff = rd32(p + 2);
                s->player = (unsigned char *)(p + 13 + rd32(p + 9));
                ok = 1;
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    return ok && s->registry && s->lookup && s->classoff > 0 && s->owneroff > 0 && s->player
        && (s->owneroff % 8) == 0 && (s->classoff % 8) == 0;
}

static void owner_init(void)
{
    static const char *names[3] = { "SetContainerGlobalPriceFactor", "SetContainerBuildPriceFactor", "RemovePerson" };
    xo_shape s[3];
    HMODULE exe = GetModuleHandleA(NULL);
    int i;
    if (g_own.tried) return;
    g_own.tried = 1;
    for (i = 0; i < 3; i++) {
        const unsigned char *f = exe ? (const unsigned char *)GetProcAddress(exe, names[i]) : NULL;
        if (!f) {
            _snprintf_s(g_own.why, sizeof g_own.why, _TRUNCATE, "export %s not found", names[i]);
            return;
        }
        if (!owner_shape(f, &s[i])) {
            _snprintf_s(g_own.why, sizeof g_own.why, _TRUNCATE, "export %s doesn't have the expected owner check", names[i]);
            return;
        }
    }
    for (i = 1; i < 3; i++) {
        if (s[i].registry != s[0].registry || s[i].lookup != s[0].lookup || s[i].owneroff != s[0].owneroff
            || s[i].classoff != s[0].classoff || s[i].player != s[0].player) {
            _snprintf_s(g_own.why, sizeof g_own.why, _TRUNCATE, "exports disagree (%s and %s)", names[0], names[i]);
            return;
        }
    }
    g_own.registry = s[0].registry;
    g_own.lookup = (xo_lookup_t)s[0].lookup;
    g_own.owneroff = s[0].owneroff;
    g_own.classoff = s[0].classoff;
    g_own.container = s[0].classid;
    g_own.controllable = s[2].classid;
    g_own.player = s[0].player;
    g_own.ready = 1;
    _snprintf_s(g_own.why, sizeof g_own.why, _TRUNCATE, "ready (owner +0x%x, class +0x%x, container %d, controllable %d)",
                g_own.owneroff, g_own.classoff, g_own.container, g_own.controllable);
}

XO_API int xo_owner_test(const char *exepath, char *out, int outlen)
{
    static const char *names[3] = { "SetContainerGlobalPriceFactor", "SetContainerBuildPriceFactor", "RemovePerson" };
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    xo_shape s[3];
    int i, ok = 1;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    for (i = 0; i < 3 && ok; i++) {
        const unsigned char *f = (const unsigned char *)GetProcAddress(m, names[i]);
        ok = f && owner_shape(f, &s[i]);
    }
    if (ok) {
        unsigned char *b = (unsigned char *)m;
        _snprintf_s(out, outlen, _TRUNCATE,
                    "registry +0x%llx lookup +0x%llx owner +0x%x class +0x%x container %d controllable %d player +0x%llx;"
                    " agree %d %d",
                    (unsigned long long)(s[0].registry - b), (unsigned long long)(s[0].lookup - b), s[0].owneroff,
                    s[0].classoff, s[0].classid, s[2].classid, (unsigned long long)(s[0].player - b),
                    s[1].registry == s[0].registry && s[1].lookup == s[0].lookup && s[1].owneroff == s[0].owneroff
                        && s[1].player == s[0].player,
                    s[2].registry == s[0].registry && s[2].lookup == s[0].lookup && s[2].owneroff == s[0].owneroff
                        && s[2].player == s[0].player);
    } else {
        _snprintf_s(out, outlen, _TRUNCATE, "shape not found in %s", names[i - 1]);
    }
    FreeLibrary(m);
    return ok;
}

XO_API int xo_owner_status(const char **why)
{
    owner_init();
    if (why) *why = g_own.why;
    return g_own.ready;
}

XO_API int xo_owner_end(void)
{
    if (!g_own.swapped) return 0;
    *(void **)g_own.player = g_own.saved;
    g_own.swapped = 0;
    return 1;
}

XO_API int xo_owner_begin(unsigned long long id, int kind)
{
    void *obj = NULL, *owner = NULL;
    int ok = 0;
    owner_init();
    if (!g_own.ready) return 0;
    xo_owner_end();
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
        if (obj) {
            void **vt = *(void ***)obj;
            int cls = kind == 1 ? g_own.controllable : g_own.container;
            if (((xo_isclass_t)vt[g_own.classoff / 8])(obj, cls)) {
                owner = ((xo_getowner_t)vt[g_own.owneroff / 8])(obj);
                ok = owner != NULL;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    if (!ok) return 0;
    g_own.saved = *(void **)g_own.player;
    *(void **)g_own.player = owner;
    g_own.swapped = 1;
    return 1;
}

typedef void (*xo_append_t)(void *list, void *elem);

static struct {
    int tried, ready;
    char why[200];
    unsigned char *table;
    int head, root, key, left, right, ware;
    int list, cap, count;
    xo_append_t append;
} g_ill;

#define XO_ILLEGAL_SCAN 320

static void illegal_shape(const unsigned char *f)
{
    const unsigned char *b = NULL;
    int i, ok = 0;
    __try {
        int stage = 0;
        for (i = 0; i + 20 < XO_ILLEGAL_SCAN && stage < 4; i++) {
            const unsigned char *p = f + i;
            if (stage == 0 && (p[0] == 0x48 || p[0] == 0x4C) && p[1] == 0x8B && (p[2] & 0xC7) == 0x05
                && p[7] == 0x48 && p[8] == 0x83) {
                g_ill.table = (unsigned char *)(p + 7 + rd32(p + 3));
                g_ill.head = p[10];
                stage = 1;
                i += 10;
            } else if (stage == 1 && p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x42) {
                g_ill.root = p[3];
                stage = 2;
            } else if (stage == 2 && p[0] == 0x4C && p[1] == 0x39 && p[2] == 0x48 && p[4] == 0x72
                       && p[6] == 0x48 && p[7] == 0x8B && p[8] == 0xC8 && p[9] == 0x48 && p[10] == 0x8B
                       && p[11] == 0x40 && p[13] == 0xEB && p[15] == 0x48 && p[16] == 0x8B && p[17] == 0x40) {
                g_ill.key = p[3];
                g_ill.left = p[12];
                g_ill.right = p[18];
                stage = 3;
                i += 18;
            } else if (stage == 3 && p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x49) {
                g_ill.ware = p[3];
                stage = 4;
                for (i = i + 4; i + 5 < XO_ILLEGAL_SCAN; i++) {
                    if (f[i] == 0xE8) { b = f + i + 5 + rd32(f + i + 1); break; }
                }
            }
        }
        if (stage == 4 && b) {
            int calls = 0;
            for (i = 0; i + 8 < XO_ILLEGAL_SCAN; i++) {
                const unsigned char *p = b + i;
                if (!g_ill.list && p[0] == 0x48 && p[1] == 0x8D && p[2] == 0x81) {
                    g_ill.list = rd32(p + 3);
                    i += 6;
                } else if (g_ill.list && !g_ill.cap && p[0] == 0x48 && p[1] == 0x83 && p[2] == 0x78 && p[4] == 0x02) {
                    g_ill.cap = p[3];
                    i += 4;
                } else if (g_ill.cap && !g_ill.count && p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x40) {
                    g_ill.count = p[3];
                    i += 3;
                } else if (g_ill.count && p[0] == 0xE8) {
                    if (++calls == 2) {
                        g_ill.append = (xo_append_t)(p + 5 + rd32(p + 1));
                        ok = 1;
                        break;
                    }
                    i += 4;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    if (!ok || !g_ill.table || g_ill.list <= 0 || g_ill.list > 0x10000 || g_ill.cap <= 0 || g_ill.count <= g_ill.cap
        || g_ill.count > 0x40 || !g_ill.key || !g_ill.ware || g_ill.left == g_ill.right) {
        _snprintf_s(g_ill.why, sizeof g_ill.why, _TRUNCATE, "GetNumIllegalToFactions doesn't have the expected shape");
        return;
    }
    g_ill.ready = 1;
    _snprintf_s(g_ill.why, sizeof g_ill.why, _TRUNCATE, "ready (ware list +0x%x, capacity +0x%x, count +0x%x)",
                g_ill.list, g_ill.cap, g_ill.count);
}

static void illegal_init(void)
{
    HMODULE exe = GetModuleHandleA(NULL);
    const unsigned char *f;
    if (g_ill.tried) return;
    g_ill.tried = 1;
    f = exe ? (const unsigned char *)GetProcAddress(exe, "GetNumIllegalToFactions") : NULL;
    if (!f) {
        _snprintf_s(g_ill.why, sizeof g_ill.why, _TRUNCATE, "export GetNumIllegalToFactions not found");
        return;
    }
    illegal_shape(f);
}

XO_API int xo_illegal_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *f;
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    f = (const unsigned char *)GetProcAddress(m, "GetNumIllegalToFactions");
    memset(&g_ill, 0, sizeof g_ill);
    if (f) illegal_shape(f);
    ok = g_ill.ready;
    _snprintf_s(out, outlen, _TRUNCATE, "%s; table +0x%llx head +0x%x root +0x%x key +0x%x left +0x%x right +0x%x"
                " ware +0x%x append +0x%llx", g_ill.why,
                (unsigned long long)(g_ill.table ? g_ill.table - (unsigned char *)m : 0), g_ill.head, g_ill.root,
                g_ill.key, g_ill.left, g_ill.right, g_ill.ware,
                (unsigned long long)(g_ill.append ? (unsigned char *)g_ill.append - (unsigned char *)m : 0));
    memset(&g_ill, 0, sizeof g_ill);
    FreeLibrary(m);
    return ok;
}

static void *ware_of(const char *id)
{
    unsigned long long h = 0x811c9dc5ULL;
    unsigned char *base, *head, *node, *best;
    const char *c;
    for (c = id; *c; c++) h = h * 0x1000193ULL ^ (unsigned long long)(long long)(signed char)*c;
    base = *(unsigned char **)g_ill.table;
    if (!base) return NULL;
    head = base + g_ill.head;
    best = head;
    for (node = *(unsigned char **)(head + g_ill.root); node; ) {
        if (*(unsigned long long *)(node + g_ill.key) < h) {
            node = *(unsigned char **)(node + g_ill.right);
        } else {
            best = node;
            node = *(unsigned char **)(node + g_ill.left);
        }
    }
    if (best == head || *(unsigned long long *)(best + g_ill.key) != h) return NULL;
    return *(void **)(best + g_ill.ware);
}

XO_API int xo_faction_illegal(unsigned long long id, const char *wareid, int illegal)
{
    void *obj, *owner = NULL, *ware;
    int r = 0;
    owner_init();
    illegal_init();
    if (!g_own.ready || !g_ill.ready || !wareid || !*wareid) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
        if (obj && ((xo_isclass_t)(*(void ***)obj)[g_own.classoff / 8])(obj, g_own.container))
            owner = ((xo_getowner_t)(*(void ***)obj)[g_own.owneroff / 8])(obj);
        ware = owner ? ware_of(wareid) : NULL;
        if (ware) {
            unsigned char *list = (unsigned char *)ware + g_ill.list;
            unsigned long long cap = *(unsigned long long *)(list + g_ill.cap);
            unsigned long long n = *(unsigned long long *)(list + g_ill.count);
            void **data = cap == 2 ? (void **)list : *(void ***)list;
            unsigned long long k, at = n;
            for (k = 0; k < n; k++) if (data[k] == owner) { at = k; break; }
            if (illegal && at == n) {
                g_ill.append(list, &owner);
                r = 1;
            } else if (!illegal && at < n) {
                for (k = at; k + 1 < n; k++) data[k] = data[k + 1];
                *(unsigned long long *)(list + g_ill.count) = n - 1;
                r = 1;
            } else {
                r = 2;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_ill.ready = 0;
        _snprintf_s(g_ill.why, sizeof g_ill.why, _TRUNCATE, "switched off after a fault in a list change");
        r = 0;
    }
    return r;
}

XO_API int xo_illegal_status(const char **why)
{
    illegal_init();
    if (why) *why = g_ill.why;
    return g_ill.ready;
}

typedef struct { float x, y, z, yaw, pitch, roll; } xo_posrot;
typedef void (*xo_setpos_t)(unsigned long long object, unsigned long long sector, xo_posrot offset);
static xo_setpos_t g_setpos;
static int g_setpos_tried;
#define XO_SETPOS_FAULTS 3
static volatile LONG g_setpos_faults;
static volatile LONG g_setpos_off;

XO_API int xo_setpos_state(int *faults)
{
    if (faults) *faults = (int)g_setpos_faults;
    return g_setpos_off ? 1 : 0;
}

static int setpos_guarded(xo_setpos_t fn, unsigned long long id, unsigned long long sector, xo_posrot p)
{
    if (!fn || g_setpos_off) return 0;
    __try {
        fn(id, sector, p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (InterlockedIncrement(&g_setpos_faults) >= XO_SETPOS_FAULTS) InterlockedExchange(&g_setpos_off, 1);
        return 0;
    }
    return 1;
}

XO_API int xo_set_sector_pos(unsigned long long id, unsigned long long sector, float x, float y, float z, float yaw,
                             float pitch, float roll)
{
    xo_posrot p;
    if (!g_setpos_tried) {
        HMODULE exe = GetModuleHandleA(NULL);
        g_setpos_tried = 1;
        g_setpos = exe ? (xo_setpos_t)GetProcAddress(exe, "SetObjectSectorPos") : NULL;
    }
    if (!g_setpos || !id || !sector) return 0;
    p.x = x; p.y = y; p.z = z; p.yaw = yaw; p.pitch = pitch; p.roll = roll;
    return setpos_guarded(g_setpos, id, sector, p);
}

typedef BOOL(WINAPI *xo_mdwd_t)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
#pragma pack(push, 4)
typedef struct {
    DWORD ThreadId;
    EXCEPTION_POINTERS *ExceptionPointers;
    BOOL ClientPointers;
} xo_mdei;
#pragma pack(pop)

static void save_hook_install(void);
static xo_mdwd_t g_mdwd;
static char g_dumpdir[MAX_PATH];
static volatile LONG g_dumps, g_dump_busy;
static volatile LONGLONG g_beat;
static volatile ULONGLONG g_last_av;
static int g_dumps_ready;
static HMODULE g_self;

#define XO_DUMP_TYPE (0x40 | 0x20 | 0x100 | 0x1000)

static HANDLE g_req_evt, g_done_evt;
static EXCEPTION_POINTERS *volatile g_req_ep;
static volatile DWORD g_req_tid;
static const char *volatile g_req_kind;

static int write_dump_for(const char *kind, EXCEPTION_POINTERS *ep, DWORD tid);

static int write_dump(const char *kind, EXCEPTION_POINTERS *ep)
{
    if (ep && g_req_evt && g_done_evt) {
        g_req_ep = ep;
        g_req_tid = GetCurrentThreadId();
        g_req_kind = kind;
        ResetEvent(g_done_evt);
        SetEvent(g_req_evt);
        WaitForSingleObject(g_done_evt, 60000);
        return 1;
    }
    return write_dump_for(kind, ep, GetCurrentThreadId());
}

static int write_dump_for(const char *kind, EXCEPTION_POINTERS *ep, DWORD tid)
{
    char path[MAX_PATH], line[MAX_PATH + 64];
    SYSTEMTIME st;
    HANDLE f;
    BOOL ok;
    xo_mdei mei;
    if (!g_mdwd || InterlockedIncrement(&g_dumps) > 12) return 0;
    if (InterlockedExchange(&g_dump_busy, 1)) return 0;
    GetLocalTime(&st);
    _snprintf_s(path, sizeof path, _TRUNCATE, "%s\\x4_%lu_%02d%02d%02d_%s.dmp", g_dumpdir, GetCurrentProcessId(),
                st.wHour, st.wMinute, st.wSecond, kind);
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        InterlockedExchange(&g_dump_busy, 0);
        return 0;
    }
    mei.ThreadId = tid;
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;
    ok = g_mdwd(GetCurrentProcess(), GetCurrentProcessId(), f, XO_DUMP_TYPE, ep ? &mei : NULL, NULL, NULL);
    {
        DWORD err = ok ? 0 : GetLastError();
        CloseHandle(f);
        _snprintf_s(line, sizeof line, _TRUNCATE, "%s\\dumps.log", g_dumpdir);
        f = CreateFileA(line, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD w;
            int n = _snprintf_s(line, sizeof line, _TRUNCATE, "%04d-%02d-%02d %02d:%02d:%02d %s %s (error 0x%08lx) %s\r\n",
                                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, kind,
                                ok ? "written" : "failed", (unsigned long)err, path);
            if (n > 0) WriteFile(f, line, (DWORD)n, &w, NULL);
            CloseHandle(f);
        }
        InterlockedExchange(&g_dump_busy, 0);
        return ok ? 1 : 0;
    }
}

static LONG CALLBACK dump_veh(EXCEPTION_POINTERS *ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    ULONG_PTR at = (ULONG_PTR)ep->ExceptionRecord->ExceptionAddress;
    if (code == 0xC0000374  || code == EXCEPTION_STACK_OVERFLOW) {
        write_dump(code == EXCEPTION_STACK_OVERFLOW ? "stackoverflow" : "heap", ep);
    } else if (code == EXCEPTION_ACCESS_VIOLATION) {
        HMODULE m = NULL;
        ULONGLONG now = GetTickCount64();
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)at, &m) && m == g_self) return EXCEPTION_CONTINUE_SEARCH;
        if (now - g_last_av >= 60000) {
            g_last_av = now;
            write_dump("av", ep);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static DWORD WINAPI dump_watch(LPVOID unused)
{
    int dumped = 0;
    (void)unused;
    for (;;) {
        LONGLONG beat;
        if (WaitForSingleObject(g_req_evt, 5000) == WAIT_OBJECT_0) {
            write_dump_for(g_req_kind, g_req_ep, g_req_tid);
            SetEvent(g_done_evt);
            continue;
        }
        beat = g_beat;
        if (!beat) continue;
        if ((LONGLONG)GetTickCount64() - beat >= 180000) {
            if (!dumped) dumped = write_dump("stall", NULL);
            if (!dumped) dumped = 1;
        } else {
            dumped = 0;
        }
    }
}

static void dumps_install(void)
{
    char base[MAX_PATH];
    HMODULE dbg;
    if (g_dumps_ready) return;
    g_dumps_ready = 1;
    {
        HMODULE pin;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)dumps_install, &pin);
    }
    if (!GetEnvironmentVariableA("LOCALAPPDATA", base, sizeof base)) return;
    _snprintf_s(g_dumpdir, sizeof g_dumpdir, _TRUNCATE, "%s\\X4Online", base);
    CreateDirectoryA(g_dumpdir, NULL);
    strncat_s(g_dumpdir, sizeof g_dumpdir, "\\dumps", _TRUNCATE);
    CreateDirectoryA(g_dumpdir, NULL);
    dbg = LoadLibraryA("dbghelp.dll");
    g_mdwd = dbg ? (xo_mdwd_t)GetProcAddress(dbg, "MiniDumpWriteDump") : NULL;
    save_hook_install();
    if (!g_mdwd) return;
    g_req_evt = CreateEventA(NULL, FALSE, FALSE, NULL);
    g_done_evt = CreateEventA(NULL, TRUE, FALSE, NULL);
    AddVectoredExceptionHandler(1, dump_veh);
    {
        HANDLE t = CreateThread(NULL, 0, dump_watch, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
}

#define XO_SAVE_HEAD 17
#define XO_SAVE_NEXT 0x10
static const char XO_SAVE_PAT[] =
    "48 89 4c 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d ac 24 68 fc ff ff 48 81 ec 98 04 00 00 4c 8b f9 45 33 e4 "
    "8b 81 b4 00 00 00 90 48 81 c1 98 00 00 00 85 c0 74 ?? f0 41 ff 8f b0 00 00 00 e8 ?? ?? ?? ?? e9 ?? ?? ?? ?? "
    "48 8b 41 08";
static const char XO_SAVELIST_PAT[] =
    "48 8b 1d ?? ?? ?? ?? 41 bf 01 00 00 00 41 8b ff 48 85 db 74 ?? 44 8b 0b 44 2b 4b 04 45 85 c9 7e ?? 44 8b c7 "
    "48 8b d3 ff c7 b9 54 00 00 00 e8 ?? ?? ?? ?? 48 8b 5b 10 48 85 db 75 ??";
typedef void (*xo_save_t)(void *, void *, void *, void *);
static xo_save_t g_save_orig;
static unsigned char *g_save_list;
static volatile LONG g_saves, g_save_cycles;
static int g_save_state;

static int save_scan(const unsigned char *base, const unsigned char **at, const unsigned char **list, char *why, int whylen)
{
    int na = 0, nl = 0;
    const unsigned char *l;
    *at = pat_find(base, XO_SAVE_PAT, &na);
    l = pat_find(base, XO_SAVELIST_PAT, &nl);
    *list = l ? rip_at(l + 3) : NULL;
    if (!*at || !l) {
        _snprintf_s(why, whylen, _TRUNCATE, "save: %d matches, list: %d matches", na, nl);
        return 0;
    }
    return 1;
}

static void dump_log(const char *text)
{
    char path[MAX_PATH], line[512];
    SYSTEMTIME st;
    HANDLE f;
    if (!g_dumpdir[0]) return;
    GetLocalTime(&st);
    _snprintf_s(path, sizeof path, _TRUNCATE, "%s\\dumps.log", g_dumpdir);
    f = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD w;
        int n = _snprintf_s(line, sizeof line, _TRUNCATE, "%04d-%02d-%02d %02d:%02d:%02d pid %lu %s\r\n", st.wYear, st.wMonth,
                            st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId(), text);
        if (n > 0) WriteFile(f, line, (DWORD)n, &w, NULL);
        CloseHandle(f);
    }
}

static int list_has_cycle(void)
{
    unsigned char *slow, *fast;
    long long n = 0;
    if (!g_save_list) return 0;
    __try {
        slow = fast = *(unsigned char **)g_save_list;
        while (fast && *(unsigned char **)(fast + XO_SAVE_NEXT)) {
            slow = *(unsigned char **)(slow + XO_SAVE_NEXT);
            fast = *(unsigned char **)(*(unsigned char **)(fast + XO_SAVE_NEXT) + XO_SAVE_NEXT);
            if (fast && slow == fast) return 1;
            if (++n > 50000000) return 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

static void save_hook(void *a, void *b, void *c, void *d)
{
    char text[160];
    LONG n = InterlockedIncrement(&g_saves);
    int cyc = list_has_cycle();
    _snprintf_s(text, sizeof text, _TRUNCATE, "save %ld starts (thread %lu, list %s)", n, GetCurrentThreadId(),
                cyc ? "LOOPS" : "ends");
    dump_log(text);
    if (cyc) {
        InterlockedIncrement(&g_save_cycles);
        write_dump("savecycle", NULL);
    }
    g_save_orig(a, b, c, d);
}

static void save_hook_install(void)
{
    const unsigned char *exe = (const unsigned char *)GetModuleHandleA(NULL), *found, *list;
    unsigned char *at, *tr;
    DWORD old;
    char on[8] = "", why[120], line[200];
    if (g_save_state) return;
    g_save_state = -1;
    if (!exe) return;
    if (GetEnvironmentVariableA("X4O_SAVEHOOK", on, sizeof on) == 0 || on[0] != '1') {
        g_save_state = 0;
        return;
    }
    if (!save_scan(exe, &found, &list, why, sizeof why)) {
        _snprintf_s(line, sizeof line, _TRUNCATE, "save hook: not installed (%s: another X4 version)", why);
        dump_log(line);
        return;
    }
    at = (unsigned char *)found;
    g_save_list = (unsigned char *)list;
    tr = (unsigned char *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return;
    memcpy(tr, at, XO_SAVE_HEAD);
    tr[17] = 0xFF;
    tr[18] = 0x25;
    memset(tr + 19, 0, 4);
    *(unsigned char **)(tr + 23) = at + XO_SAVE_HEAD;
    g_save_orig = (xo_save_t)tr;
    if (!VirtualProtect(at, XO_SAVE_HEAD, PAGE_EXECUTE_READWRITE, &old)) return;
    {
        unsigned char jmp[XO_SAVE_HEAD];
        void *dest = (void *)save_hook;
        jmp[0] = 0xFF;
        jmp[1] = 0x25;
        memset(jmp + 2, 0, 4);
        memcpy(jmp + 6, &dest, 8);
        memset(jmp + 14, 0x90, 3);
        memcpy(at, jmp, sizeof jmp);
    }
    VirtualProtect(at, XO_SAVE_HEAD, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, XO_SAVE_HEAD);
    g_save_state = 1;
    _snprintf_s(line, sizeof line, _TRUNCATE, "save hook: installed (save +0x%llx, list +0x%llx)",
                (unsigned long long)(found - exe), (unsigned long long)(list - exe));
    dump_log(line);
}

XO_API int xo_save_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m, *at, *list;
    char why[120];
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    ok = save_scan(b, &at, &list, why, sizeof why);
    if (ok)
        _snprintf_s(out, outlen, _TRUNCATE, "save +0x%llx head %d, list +0x%llx next +0x%x", (unsigned long long)(at - b),
                    XO_SAVE_HEAD, (unsigned long long)(list - b), XO_SAVE_NEXT);
    else
        _snprintf_s(out, outlen, _TRUNCATE, "not found: %s", why);
    FreeLibrary(m);
    return ok;
}

typedef unsigned long long xo_cu64;
typedef struct { int code; unsigned rva; int vec; unsigned tail; } xo_chain_def;
static const xo_chain_def XO_CHAINS[] = {
    {0x54, 0x6cf2878, 0, 0}, {0x56, 0x6cf2850, 1, 0}, {0x58, 0x6cf2860, 0, 0}, {0x59, 0x6cf28a8, 0, 0},
    {0x5a, 0x6cf28b8, 0, 0}, {0x5b, 0x6cf28c8, 1, 0x6cf28c0}, {0x5e, 0x6cf2898, 0, 0}, {0x5f, 0x6cf2830, 0, 0},
    {0x60, 0x6cf2840, 0, 0}, {0x61, 0x6cf2800, 0, 0}, {0x64, 0x6cf19c8, 0, 0}, {0x65, 0x6cf2888, 0, 0}};
#define XO_NCHAINS (int)(sizeof XO_CHAINS / sizeof XO_CHAINS[0])
#define XO_CHAIN_54 0x6cf2878
static int g_chain_state;
static volatile DWORD g_move_tid_now;
static int g_chain_broken[XO_NCHAINS];
static volatile LONG g_chain_breaks, g_chain_moved;
static char g_chain_text[1024];

static int chain_ptr_ok(xo_cu64 p) { return p >= 0x10000 && p < 0x7FFFFFFFFFFFull && (p & 7) == 0; }

static void chain_bytes(char *out, int outlen, const unsigned char *p, int n)
{
    int i, o = 0;
    for (i = 0; i < n && o < outlen - 4; i++) o += _snprintf_s(out + o, outlen - o, _TRUNCATE, "%02x", p[i]);
    if (o < outlen - 2) out[o++] = ' ';
    for (i = 0; i < n && o < outlen - 1; i++) out[o++] = (p[i] >= 32 && p[i] < 127) ? (char)p[i] : '.';
    out[o < outlen ? o : outlen - 1] = 0;
}

static int chain_walk(const xo_cu64 *head, int vec, const xo_cu64 *tail, long long *n, char *out, int outlen)
{
    xo_cu64 prev = 0, cur, at = 0;
    const char *why = NULL;
    char here[200] = "", before[200] = "";
    *n = 0;
    __try {
        cur = *head;
        while (cur) {
            const unsigned char *c;
            int c0, c1;
            at = cur;
            if (!chain_ptr_ok(cur)) { why = "a link to an impossible address"; break; }
            c = (const unsigned char *)cur;
            c0 = *(const int *)c;
            c1 = *(const int *)(c + 4);
            if (*(const xo_cu64 *)(c + 8) != prev) { why = "its previous link isn't the container before it"; break; }
            if (c0 < 0 || c1 < 0 || c0 > (1 << 28) || c1 > (1 << 28)) { why = "impossible counters"; break; }
            if (vec) {
                xo_cu64 b = *(const xo_cu64 *)(c + 0x18), e = *(const xo_cu64 *)(c + 0x20), k = *(const xo_cu64 *)(c + 0x28);
                if (b || e || k) {
                    if (!chain_ptr_ok(b) || e < b || k < e || ((e - b) & 15) || ((k - b) & 15) || k - b > (1ull << 30)) {
                        why = "an impossible value vector";
                        break;
                    }
                }
            }
            if (++*n > 50000000) { why = "no end (a loop)"; break; }
            prev = cur;
            cur = *(const xo_cu64 *)(c + 0x10);
        }
        if (!why && tail && *tail != prev) why = "the chain doesn't end at its tail";
        if (why) {
            if (at && chain_ptr_ok(at)) chain_bytes(here, sizeof here, (const unsigned char *)at, 0x30);
            if (prev) chain_bytes(before, sizeof before, (const unsigned char *)prev, 0x30);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        why = "a link to memory that can't be read";
    }
    if (!why) return 1;
    _snprintf_s(out, outlen, _TRUNCATE, "container %lld at 0x%llx: %s; it holds %s; the one before (0x%llx) holds %s",
                *n, (unsigned long long)at, why, here[0] ? here : "?", (unsigned long long)prev, before[0] ? before : "-");
    return 0;
}

XO_API int xo_chain_check(char *out, int outlen, long long *containers, int *us)
{
    const unsigned char *exe = (const unsigned char *)GetModuleHandleA(NULL);
    LARGE_INTEGER f, t0, t1;
    long long total = 0, counts[XO_NCHAINS] = {0};
    int i, ok = 1;
    if (out && outlen) out[0] = 0;
    if (containers) *containers = 0;
    if (us) *us = 0;
    if (!g_chain_state) {
        const unsigned char *at, *list;
        char why[120];
        g_chain_state = -1;
        if (exe && save_scan(exe, &at, &list, why, sizeof why) && list == exe + XO_CHAIN_54) {
            g_chain_state = 1;
            dump_log("script value chains: watched");
        } else {
            dump_log("script value chains: not watched (the save list isn't at 9.00's place: another X4 version)");
        }
    }
    if (g_chain_state != 1) {
        if (out) _snprintf_s(out, outlen, _TRUNCATE, "off: another X4 version");
        return -1;
    }
    if (!g_move_tid_now || GetCurrentThreadId() != g_move_tid_now) {
        if (out) _snprintf_s(out, outlen, _TRUNCATE, "waiting: not the scripts' thread (Move on %lu, this %lu)",
                             (unsigned long)g_move_tid_now, (unsigned long)GetCurrentThreadId());
        return -2;
    }
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    for (i = 0; i < XO_NCHAINS; i++) {
        long long n = 0;
        char why[700];
        const xo_chain_def *d = &XO_CHAINS[i];
        if (g_chain_broken[i]) { ok = 0; continue; }
        if (!chain_walk((const xo_cu64 *)(exe + d->rva), d->vec, d->tail ? (const xo_cu64 *)(exe + d->tail) : NULL, &n, why,
                        sizeof why)) {
            long long n2 = 0;
            char why2[700];
            if (chain_walk((const xo_cu64 *)(exe + d->rva), d->vec, d->tail ? (const xo_cu64 *)(exe + d->tail) : NULL, &n2,
                           why2, sizeof why2)) {
                InterlockedIncrement(&g_chain_moved);
                if (g_chain_moved <= 20) {
                    _snprintf_s(g_chain_text, sizeof g_chain_text, _TRUNCATE,
                                "script value chain 0x%x changed while this thread walked it (another thread): %s", d->code, why);
                    dump_log(g_chain_text);
                }
                total += n2;
                counts[i] = n2;
                continue;
            }
            g_chain_broken[i] = 1;
            ok = 0;
            InterlockedIncrement(&g_chain_breaks);
            _snprintf_s(g_chain_text, sizeof g_chain_text, _TRUNCATE, "script value chain 0x%x broken at %s", d->code, why);
            dump_log(g_chain_text);
            write_dump("chain", NULL);
            if (out) _snprintf_s(out, outlen, _TRUNCATE, "%s", g_chain_text);
        }
        total += n;
        counts[i] = n;
    }
    QueryPerformanceCounter(&t1);
    if (containers) *containers = total;
    if (us) *us = (int)((t1.QuadPart - t0.QuadPart) * 1000000 / (f.QuadPart ? f.QuadPart : 1));
    if (ok && out) {
        int o = _snprintf_s(out, outlen, _TRUNCATE, "sound:");
        for (i = 0; i < XO_NCHAINS && o > 0 && o < outlen - 24; i++)
            o += _snprintf_s(out + o, outlen - o, _TRUNCATE, " 0x%x %lld", XO_CHAINS[i].code, counts[i]);
    }
    else if (!ok && out && !out[0]) _snprintf_s(out, outlen, _TRUNCATE, "%s", g_chain_text);
    return ok;
}

XO_API int xo_chain_selftest(char *out, int outlen)
{
    xo_cu64 node[4][6], head, tail, junk[8];
    long long n;
    char why[700];
    int i, r[7];
    memset(node, 0, sizeof node);
    for (i = 0; i < 4; i++) {
        node[i][0] = 1;
        node[i][1] = i ? (xo_cu64)(ULONG_PTR)node[i - 1] : 0;
        node[i][2] = i < 3 ? (xo_cu64)(ULONG_PTR)node[i + 1] : 0;
    }
    node[1][3] = node[1][4] = (xo_cu64)(ULONG_PTR)junk;
    node[1][5] = (xo_cu64)(ULONG_PTR)(junk + 8);
    head = (xo_cu64)(ULONG_PTR)node[0];
    tail = (xo_cu64)(ULONG_PTR)node[3];
    r[0] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 1 && n == 4;
    node[2][1] = (xo_cu64)(ULONG_PTR)node[0];
    r[1] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 0 && n == 2 && strstr(why, "previous link") != NULL;
    node[2][1] = (xo_cu64)(ULONG_PTR)node[1];
    memcpy(junk, "\x11\x22\x33\x44\x55\x66\x77\x88pychk State $far", 24);
    node[1][2] = (xo_cu64)(ULONG_PTR)junk;
    r[2] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 0 && strstr(why, "pychk") != NULL;
    node[1][2] = 0x0000000000001234ull;
    r[3] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 0 && strstr(why, "impossible address") != NULL;
    node[1][2] = (xo_cu64)(ULONG_PTR)node[2];
    node[1][4] = node[1][3] + 8;
    r[4] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 0 && strstr(why, "vector") != NULL;
    node[1][4] = node[1][3];
    tail = (xo_cu64)(ULONG_PTR)node[2];
    r[5] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 0 && strstr(why, "tail") != NULL;
    tail = (xo_cu64)(ULONG_PTR)node[3];
    node[3][2] = (xo_cu64)(ULONG_PTR)node[0];
    r[6] = chain_walk(&head, 1, &tail, &n, why, sizeof why) == 0;
    _snprintf_s(out, outlen, _TRUNCATE, "sound %d, two appends %d, reused memory %d, bad address %d, vector %d, tail %d, loop %d",
                r[0], r[1], r[2], r[3], r[4], r[5], r[6]);
    return r[0] && r[1] && r[2] && r[3] && r[4] && r[5] && r[6];
}

static int hook_head(const unsigned char *f);
static void *frz_patch(unsigned char *at, int head, void *hook);

static const char XO_SVG_CASES_PAT[] =
    "49 63 c4 8b 8c 87 ?? ?? ?? ?? 48 03 cf ff e1 "
    "48 8d 55 a0 48 8b 4b 28 e8 ?? ?? ?? ?? e9 ?? ?? ?? ?? "
    "48 8b 4b 28 48 83 c1 18 48 8d 55 a0 e8 ?? ?? ?? ?? e9 ?? ?? ?? ?? "
    "48 8b 43 28 48 8d 48 e0 48 85 c0 48 0f 44 ce 48 8d 55 a0 e8 ?? ?? ?? ?? e9 ?? ?? ?? ?? "
    "48 8b 4b 28 48 83 c1 20 48 8d 55 a0 e8 ?? ?? ?? ??";
#define XO_SVG_TABLE 6
#define XO_SVG_CASE_STR 15
#define XO_SVG_CALL_STR 24
#define XO_SVG_CASE_LIST 33
#define XO_SVG_CALL_LIST 46
#define XO_SVG_CASE_TBL 84
#define XO_SVG_CALL_TBL 97
static const char XO_SVG_STR_PAT[] =
    "48 89 5c 24 08 48 89 74 24 10 44 88 44 24 18 57 48 83 ec 30 48 83 79 38 10 48 8d 59 20 48 8b 7b 10";
static const char XO_SVG_LIST_PAT[] =
    "48 89 5c 24 18 48 89 6c 24 20 56 57 41 54 41 56 41 57 48 83 ec 30 4c 8b ca 48 8b d9 48 8b 51 08 48 2b 11 48 c1 fa 04";
static const char XO_SVG_TBL_PAT[] =
    "48 89 5c 24 18 48 89 6c 24 20 56 57 41 54 41 56 41 57 48 83 ec 30 48 8d b2 c8 00 00 00 48 8b e9 4c 8b 41 28 "
    "48 8b 82 f0 00 00 00 4a 8d 14 40 48 8b ce e8 ?? ?? ?? ?? 48 8b 5d 20 48 3b dd 0f 84";

typedef unsigned long long (*xo_svg_fn)(unsigned char *, void *, unsigned long long);
static struct {
    int state;
    xo_svg_fn str, list, tbl;
    volatile LONG n[3], logged[3];
    volatile LONG dumped;
    char why[200], last[700];
} g_svg;
static __declspec(align(16)) unsigned char g_svg_estr[0x60], g_svg_elist[0x40], g_svg_etbl[0x60];

static int svg_readable(xo_cu64 p)
{
    volatile unsigned char c;
    if (p < 0x10000 || p >= 0x7FFFFFFFFFFFull) return 0;
    __try {
        c = *(const volatile unsigned char *)(ULONG_PTR)p;
        (void)c;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}

static const char *svg_bad_str(const unsigned char *s)
{
    xo_cu64 p, size, cap;
    if (!svg_readable((xo_cu64)(ULONG_PTR)s) || !svg_readable((xo_cu64)(ULONG_PTR)(s + 0x1f))) return "can't be read";
    p = *(const xo_cu64 *)s;
    size = *(const xo_cu64 *)(s + 0x10);
    cap = *(const xo_cu64 *)(s + 0x18);
    if (cap < 15 || cap > (1ull << 30)) return "an impossible capacity";
    if (size > cap) return "a size over its capacity";
    if (cap >= 16 && (!svg_readable(p) || !svg_readable(p + size))) return "text that can't be read";
    return NULL;
}
static const char *svg_bad_list(const unsigned char *v)
{
    xo_cu64 b, e, k;
    if (!svg_readable((xo_cu64)(ULONG_PTR)v) || !svg_readable((xo_cu64)(ULONG_PTR)(v + 0x17))) return "can't be read";
    b = *(const xo_cu64 *)v;
    e = *(const xo_cu64 *)(v + 8);
    k = *(const xo_cu64 *)(v + 0x10);
    if (!b && !e && !k) return NULL;
    if (!chain_ptr_ok(b) || e < b || k < e || ((e - b) & 15) || ((k - b) & 15) || k - b > (1ull << 30))
        return "an impossible value vector";
    if (e > b && (!svg_readable(b) || !svg_readable(e - 1))) return "values that can't be read";
    return NULL;
}
static const char *svg_bad_tbl(const unsigned char *t)
{
    xo_cu64 first, count;
    if (!svg_readable((xo_cu64)(ULONG_PTR)t) || !svg_readable((xo_cu64)(ULONG_PTR)(t + 0x2f))) return "can't be read";
    first = *(const xo_cu64 *)(t + 0x20);
    count = *(const xo_cu64 *)(t + 0x28);
    if (count > (1ull << 26)) return "an impossible count";
    if (count == 0) return first == (xo_cu64)(ULONG_PTR)t ? NULL : "no entries but a first node";
    if (first == (xo_cu64)(ULONG_PTR)t || !chain_ptr_ok(first) || !svg_readable(first + 0x2f)) return "a first node that can't be read";
    return NULL;
}

static int svg_in_chain(unsigned rva, xo_cu64 c)
{
    const unsigned char *exe = (const unsigned char *)GetModuleHandleA(NULL);
    long long n = 0;
    xo_cu64 cur;
    if (g_chain_state != 1 || !exe) return -1;
    __try {
        for (cur = *(const xo_cu64 *)(exe + rva); cur && n < 50000000; n++) {
            if (cur == c) return 1;
            if (!chain_ptr_ok(cur)) return -1;
            cur = *(const xo_cu64 *)(ULONG_PTR)(cur + 0x10);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return 0;
}

static void svg_bytes_at(char *out, int outlen, xo_cu64 p)
{
    if (!chain_ptr_ok(p) || !svg_readable(p) || !svg_readable(p + 0x3f)) {
        strcpy_s(out, outlen, "(can't be read)");
        return;
    }
    __try {
        chain_bytes(out, outlen, (const unsigned char *)(ULONG_PTR)p, 0x40);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(out, outlen, "(can't be read)");
    }
}

static void svg_tbl_text(char *out, int outlen, const unsigned char *t)
{
    xo_cu64 first = 0, count = 0;
    char node[200];
    __try {
        first = *(const xo_cu64 *)(t + 0x20);
        count = *(const xo_cu64 *)(t + 0x28);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(out, outlen, "the table's header can't be read");
        return;
    }
    if (first == (xo_cu64)(ULONG_PTR)t) strcpy_s(node, sizeof node, "(none: the header itself)");
    else svg_bytes_at(node, sizeof node, first);
    _snprintf_s(out, outlen, _TRUNCATE, "the table's header: count %llu, first node 0x%llx: %s",
                (unsigned long long)count, (unsigned long long)first, node);
}

static void svg_caught(int k, const unsigned char *c, unsigned rva, const char *why)
{
    static const char *const kind[3] = { "string", "list", "table" };
    char bytes[300] = "?", prev[200], next[200], line[500];
    xo_cu64 lp = 0, ln = 0;
    LONG nth;
    int in;
    InterlockedIncrement(&g_svg.n[k]);
    nth = InterlockedIncrement(&g_svg.logged[k]);
    if (nth > 4) return;
    __try {
        chain_bytes(bytes, sizeof bytes, c, 0x50);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(bytes, sizeof bytes, "(can't be read)");
    }
    in = svg_in_chain(rva, (xo_cu64)(ULONG_PTR)c);
    _snprintf_s(g_svg.last, sizeof g_svg.last, _TRUNCATE,
                "save guard: a released %s at 0x%llx in the save's container list (%s), written empty; %s; it holds %s",
                kind[k], (unsigned long long)(ULONG_PTR)c, why,
                in == 1 ? "still linked in its chain (released without being unlinked)"
                        : in == 0 ? "not in its chain (released properly, the list's pointer left behind)" : "its chain not walked",
                bytes);
    dump_log(g_svg.last);
    if (k == 2) {
        char tt[420];
        svg_tbl_text(tt, sizeof tt, c + 0x20);
        _snprintf_s(line, sizeof line, _TRUNCATE, "save guard: the table at 0x%llx: %s", (unsigned long long)(ULONG_PTR)c, tt);
        dump_log(line);
    }
    __try {
        lp = *(const xo_cu64 *)(c + 8);
        ln = *(const xo_cu64 *)(c + 0x10);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        lp = ln = 0;
    }
    svg_bytes_at(prev, sizeof prev, lp);
    svg_bytes_at(next, sizeof next, ln);
    _snprintf_s(line, sizeof line, _TRUNCATE, "save guard: before the %s at 0x%llx in its chain: 0x%llx %s",
                kind[k], (unsigned long long)(ULONG_PTR)c, (unsigned long long)lp, prev);
    dump_log(line);
    _snprintf_s(line, sizeof line, _TRUNCATE, "save guard: after the %s at 0x%llx in its chain: 0x%llx %s",
                kind[k], (unsigned long long)(ULONG_PTR)c, (unsigned long long)ln, next);
    dump_log(line);
    if (InterlockedCompareExchange(&g_svg.dumped, 1, 0) == 0) write_dump("savevalue", NULL);
}

static char g_svg_mark[128];
static volatile LONG g_svg_marklen, g_svg_marked;

static int svg_is_mark(const unsigned char *s)
{
    xo_cu64 size, cap;
    const char *t;
    LONG n = g_svg_marklen;
    if (n <= 0) return 0;
    __try {
        size = *(const xo_cu64 *)(s + 0x10);
        cap = *(const xo_cu64 *)(s + 0x18);
        if (size != (xo_cu64)n) return 0;
        t = cap >= 16 ? (const char *)(ULONG_PTR)*(const xo_cu64 *)s : (const char *)s;
        if (cap >= 16 && (!svg_readable((xo_cu64)(ULONG_PTR)t) || !svg_readable((xo_cu64)(ULONG_PTR)(t + n - 1)))) return 0;
        return memcmp(t, g_svg_mark, (size_t)n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static unsigned long long svg_str_hook(unsigned char *c, void *el, unsigned long long flag)
{
    const char *why = svg_bad_str(c + 0x20);
    if (why) {
        svg_caught(0, c, 0x6cf2878, why);
        c = g_svg_estr;
    } else if (g_svg_marklen > 0 && svg_is_mark(c + 0x20)) {
        char line[200];
        LONG k = InterlockedIncrement(&g_svg_marked);
        _snprintf_s(line, sizeof line, _TRUNCATE, "save guard: test: the marked string at 0x%llx written empty (%ld so far)",
                    (unsigned long long)(ULONG_PTR)c, (long)k);
        if (g_svg.logged[0] < 100) dump_log(line);
        c = g_svg_estr;
    }
    return g_svg.str(c, el, flag);
}
static unsigned long long svg_list_hook(unsigned char *v, void *el, unsigned long long r8)
{
    const char *why = svg_bad_list(v);
    if (why) {
        svg_caught(1, v - 0x18, 0x6cf2850, why);
        v = g_svg_elist;
    }
    return g_svg.list(v, el, r8);
}
static unsigned long long svg_tbl_hook(unsigned char *t, void *el, unsigned long long r8)
{
    const char *why = svg_bad_tbl(t);
    if (why) {
        svg_caught(2, t - 0x20, 0x6cf2860, why);
        t = g_svg_etbl;
    }
    return g_svg.tbl(t, el, r8);
}

static void svg_empties(void)
{
    *(xo_cu64 *)(g_svg_estr + 0x38) = 15;
    *(xo_cu64 *)(g_svg_etbl + 0x20) = (xo_cu64)(ULONG_PTR)g_svg_etbl;
}

static int svg_scan(const unsigned char *base, const unsigned char **w, char *why, int whylen)
{
    int n = 0, nk[3] = {0, 0, 0}, i;
    const unsigned char *at = pat_find(base, XO_SVG_CASES_PAT, &n);
    const unsigned char *pk[3];
    unsigned tbl;
    if (!at) {
        _snprintf_s(why, whylen, _TRUNCATE, "the container section's cases: %d matches", n);
        return 0;
    }
    tbl = (unsigned)rd32(at + XO_SVG_TABLE);
    if (((const unsigned *)(base + tbl))[0] != (unsigned)(at + XO_SVG_CASE_STR - base)
        || ((const unsigned *)(base + tbl))[1] != (unsigned)(at + XO_SVG_CASE_STR - base)
        || ((const unsigned *)(base + tbl))[2] != (unsigned)(at + XO_SVG_CASE_LIST - base)
        || ((const unsigned *)(base + tbl))[4] != (unsigned)(at + XO_SVG_CASE_TBL - base)) {
        _snprintf_s(why, whylen, _TRUNCATE, "the jump table at +0x%x doesn't send the kinds to these cases", tbl);
        return 0;
    }
    w[0] = rip_at(at + XO_SVG_CALL_STR);
    w[1] = rip_at(at + XO_SVG_CALL_LIST);
    w[2] = rip_at(at + XO_SVG_CALL_TBL);
    pk[0] = pat_find(base, XO_SVG_STR_PAT, &nk[0]);
    pk[1] = pat_find(base, XO_SVG_LIST_PAT, &nk[1]);
    pk[2] = pat_find(base, XO_SVG_TBL_PAT, &nk[2]);
    for (i = 0; i < 3; i++) {
        if (pk[i] != w[i]) {
            _snprintf_s(why, whylen, _TRUNCATE, "writer %d isn't the one its case calls (%d matches)", i, nk[i]);
            return 0;
        }
    }
    _snprintf_s(why, whylen, _TRUNCATE, "string writer +0x%llx, list writer +0x%llx, table writer +0x%llx, cases +0x%llx, jump table +0x%x",
                (unsigned long long)(w[0] - base), (unsigned long long)(w[1] - base), (unsigned long long)(w[2] - base),
                (unsigned long long)(at - base), tbl);
    return 1;
}

static void svg_install(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleA(NULL);
    const unsigned char *w[3];
    char name[MAX_PATH], line[300];
    void *const hooks[3] = { (void *)svg_str_hook, (void *)svg_list_hook, (void *)svg_tbl_hook };
    xo_svg_fn *const orig[3] = { &g_svg.str, &g_svg.list, &g_svg.tbl };
    int i, ok, mine;
    if (g_svg.state) return;
    g_svg.state = -1;
    svg_empties();
    mine = exe && GetModuleFileNameA(NULL, name, sizeof name) && strlen(name) >= 6
           && _stricmp(name + strlen(name) - 6, "X4.exe") == 0;
    if (!mine) {
        strcpy_s(g_svg.why, sizeof g_svg.why, "not X4.exe");
        return;
    }
    __try {
        ok = svg_scan(exe, w, g_svg.why, sizeof g_svg.why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        strcpy_s(g_svg.why, sizeof g_svg.why, "the scan faulted");
    }
    for (i = 0; ok && i < 3; i++) {
        int head = hook_head(w[i]);
        void *tr = head ? frz_patch((unsigned char *)w[i], head, hooks[i]) : NULL;
        if (!tr) {
            _snprintf_s(g_svg.why, sizeof g_svg.why, _TRUNCATE, "writer %d's start can't be moved (head %d)", i, head);
            ok = 0;
            break;
        }
        *orig[i] = (xo_svg_fn)tr;
    }
    if (ok) g_svg.state = 1;
    _snprintf_s(line, sizeof line, _TRUNCATE, "save guard: %s (%s)", ok ? "on" : "not installed", g_svg.why);
    dump_log(line);
}

XO_API int xo_save_guard(long *strings, long *lists, long *tables, const char **text)
{
    if (strings) *strings = g_svg.n[0];
    if (lists) *lists = g_svg.n[1];
    if (tables) *tables = g_svg.n[2];
    if (text) *text = g_svg.last[0] ? g_svg.last : g_svg.why;
    return g_svg.state;
}

XO_API int xo_save_guard_mark(const char *text)
{
    size_t n = text ? strlen(text) : 0;
    InterlockedExchange(&g_svg_marklen, 0);
    if (n > 0 && n < sizeof g_svg_mark) {
        memcpy(g_svg_mark, text, n);
        g_svg_mark[n] = 0;
        InterlockedExchange(&g_svg_marklen, (LONG)n);
    }
    return (int)g_svg_marked;
}

XO_API int xo_save_guard_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *w[3];
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    __try {
        ok = svg_scan((const unsigned char *)m, w, out, outlen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(out, outlen, _TRUNCATE, "the scan faulted");
    }
    if (ok) {
        char heads[80];
        _snprintf_s(heads, sizeof heads, _TRUNCATE, "; heads %d %d %d", hook_head(w[0]), hook_head(w[1]), hook_head(w[2]));
        strncat_s(out, outlen, heads, _TRUNCATE);
    }
    FreeLibrary(m);
    return ok;
}

static unsigned char *volatile g_svg_got;
static unsigned long long svg_stand_in(unsigned char *c, void *el, unsigned long long r8)
{
    (void)el;
    g_svg_got = c;
    return r8 + 1;
}
XO_API int xo_save_guard_selftest(char *out, int outlen)
{
    __declspec(align(16)) unsigned char s[0x60];
    __declspec(align(16)) unsigned char v[0x40];
    __declspec(align(16)) unsigned char t[0x60];
    __declspec(align(16)) unsigned char text[48];
    __declspec(align(16)) unsigned char vals[64];
    unsigned char *hole = (unsigned char *)VirtualAlloc(NULL, 4096, MEM_RESERVE, PAGE_NOACCESS);
    xo_svg_fn keep[3] = { g_svg.str, g_svg.list, g_svg.tbl };
    LONG n0[3] = { g_svg.n[0], g_svg.n[1], g_svg.n[2] };
    LONG logged0[3] = { g_svg.logged[0], g_svg.logged[1], g_svg.logged[2] };
    char desc[420];
    int r[14], i, ok = 1;
    svg_empties();
    memset(s, 0, sizeof s);
    memset(text, 'a', sizeof text);
    text[40] = 0;
    memcpy(s + 0x20, "faction", 8);
    *(xo_cu64 *)(s + 0x30) = 7;
    *(xo_cu64 *)(s + 0x38) = 15;
    r[0] = svg_bad_str(s + 0x20) == NULL;
    *(xo_cu64 *)(s + 0x20) = (xo_cu64)(ULONG_PTR)text;
    *(xo_cu64 *)(s + 0x30) = 40;
    *(xo_cu64 *)(s + 0x38) = 47;
    r[1] = svg_bad_str(s + 0x20) == NULL;
    memcpy(s + 0x20, "ion_play", 8);
    *(xo_cu64 *)(s + 0x30) = 0x247b10d0071ull;
    r[2] = svg_bad_str(s + 0x20) != NULL;
    *(xo_cu64 *)(s + 0x30) = 3;
    *(xo_cu64 *)(s + 0x38) = 3;
    r[3] = svg_bad_str(s + 0x20) != NULL;
    *(xo_cu64 *)(s + 0x20) = (xo_cu64)(ULONG_PTR)hole;
    *(xo_cu64 *)(s + 0x38) = 31;
    r[4] = hole && svg_bad_str(s + 0x20) != NULL;
    memset(v, 0, sizeof v);
    r[5] = svg_bad_list(v) == NULL;
    *(xo_cu64 *)v = (xo_cu64)(ULONG_PTR)vals;
    *(xo_cu64 *)(v + 8) = (xo_cu64)(ULONG_PTR)(vals + 32);
    *(xo_cu64 *)(v + 0x10) = (xo_cu64)(ULONG_PTR)(vals + 64);
    r[6] = svg_bad_list(v) == NULL;
    *(xo_cu64 *)(v + 8) = (xo_cu64)(ULONG_PTR)(vals + 24);
    r[7] = svg_bad_list(v) != NULL;
    memset(t, 0, sizeof t);
    *(xo_cu64 *)(t + 0x20) = (xo_cu64)(ULONG_PTR)t;
    r[8] = svg_bad_tbl(t) == NULL;
    *(xo_cu64 *)(t + 0x20) = (xo_cu64)(ULONG_PTR)vals;
    *(xo_cu64 *)(t + 0x28) = 1;
    r[9] = svg_bad_tbl(t) == NULL;
    memset(vals, 0, sizeof vals);
    memcpy(vals + 0x20, "entrykey", 8);
    svg_tbl_text(desc, sizeof desc, t);
    r[12] = strstr(desc, "count 1,") != NULL && strstr(desc, "entrykey") != NULL;
    memcpy(t + 0x28, "mponents", 8);
    r[10] = svg_bad_tbl(t) != NULL;
    g_svg.str = svg_stand_in;
    *(xo_cu64 *)(s + 0x20) = (xo_cu64)(ULONG_PTR)text;
    memcpy(s + 0x20, "ion_play", 8);
    *(xo_cu64 *)(s + 0x30) = 0x247b10d0071ull;
    g_svg.logged[0] = 100;
    svg_str_hook(s, NULL, 0);
    r[11] = g_svg_got == g_svg_estr && svg_bad_str(g_svg_estr + 0x20) == NULL;
    *(xo_cu64 *)(s + 0x20) = (xo_cu64)(ULONG_PTR)text;
    *(xo_cu64 *)(s + 0x30) = 40;
    *(xo_cu64 *)(s + 0x38) = 47;
    svg_str_hook(s, NULL, 0);
    r[11] = r[11] && g_svg_got == s && g_svg.n[0] == n0[0] + 1;
    {
        LONG m0 = g_svg_marked;
        memset(s + 0x20, 0, 0x20);
        memcpy(s + 0x20, "MPTMARK", 7);
        *(xo_cu64 *)(s + 0x30) = 7;
        *(xo_cu64 *)(s + 0x38) = 15;
        xo_save_guard_mark("MPTMARK");
        g_svg_got = NULL;
        svg_str_hook(s, NULL, 0);
        r[13] = g_svg_got == g_svg_estr && g_svg_marked == m0 + 1 && g_svg.n[0] == n0[0] + 1;
        memcpy(s + 0x20, "MPTMARX", 7);
        svg_str_hook(s, NULL, 0);
        r[13] = r[13] && g_svg_got == s;
        xo_save_guard_mark(NULL);
        memcpy(s + 0x20, "MPTMARK", 7);
        svg_str_hook(s, NULL, 0);
        r[13] = r[13] && g_svg_got == s;
        g_svg_marked = m0;
    }
    g_svg.str = keep[0];
    g_svg.list = keep[1];
    g_svg.tbl = keep[2];
    g_svg.n[0] = n0[0];
    g_svg.n[1] = n0[1];
    g_svg.n[2] = n0[2];
    g_svg.logged[0] = logged0[0];
    g_svg.logged[1] = logged0[1];
    g_svg.logged[2] = logged0[2];
    if (hole) VirtualFree(hole, 0, MEM_RELEASE);
    for (i = 0; i < 14; i++) ok = ok && r[i];
    _snprintf_s(out, outlen, _TRUNCATE,
                "strings: inline %d, heap %d, bad pointer %d, small capacity %d, unreadable text %d; lists: none %d, two %d, half %d; "
                "tables: empty %d, one %d, text count %d, described %d; swap %d; test mark %d",
                r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[12], r[11], r[13]);
    return ok;
}

#define XO_DOCK_MAX 64
#define XO_DOCKOK_HEAD 15
static const char XO_DOCKOK_PAT[] =
    "48 89 5c 24 10 44 88 4c 24 20 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 60 48 8b 02 48 8b f1 48 8b ca 48 8b da "
    "ff 90 ?? ?? ?? ?? 48 8b 16 48 8b ce 48 8b f8 ff 92 ?? ?? ?? ?? 48 3b f8 74 ?? 48 8b 06 48 8d 94 24 a0 00 00 00 "
    "48 8b ce ff 90 ?? ?? ?? ?? 48 83 38 00 0f 84 ?? ?? ?? ?? 48 8b cb e8 ?? ?? ?? ?? 84 c0 0f 85";

static int dock_scan(const unsigned char *base, const unsigned char **at, int *getter, int *access, char *why, int whylen)
{
    int n = 0;
    *at = pat_find(base, XO_DOCKOK_PAT, &n);
    if (!*at) {
        _snprintf_s(why, whylen, _TRUNCATE, "pattern: %d matches", n);
        return 0;
    }
    *getter = rd32(*at + 39);
    *access = rd32(*at + 79);
    if (rd32(*at + 54) != *getter) {
        _snprintf_s(why, whylen, _TRUNCATE, "the owner is read through two vtable offsets (+0x%x, +0x%x)", *getter,
                    rd32(*at + 54));
        return 0;
    }
    return 1;
}
typedef unsigned long long (*xo_dockok_t)(void *, void *, void *, unsigned long long, unsigned long long, unsigned long long,
                                          unsigned long long, unsigned long long, unsigned long long, void *);
static xo_dockok_t g_dockok_orig;
static int g_dockok_state;
static void *volatile g_dock_ships[XO_DOCK_MAX];
static unsigned int g_dock_next, g_dock_evicted;
static volatile LONG g_dock_granted, g_dock_asked;

static int owner_field(void *obj)
{
    unsigned char *g;
    int off = -1;
    if (!obj || !g_own.ready) return -1;
    __try {
        g = (unsigned char *)(*(void ***)obj)[g_own.owneroff / 8];
        if (g[0] == 0x48 && g[1] == 0x8B && g[2] == 0x41 && g[4] == 0xC3) off = (signed char)g[3];
        else if (g[0] == 0x48 && g[1] == 0x8B && g[2] == 0x81 && g[7] == 0xC3) off = rd32(g + 3);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        off = -1;
    }
    if (off < 0 || ((ULONG_PTR)obj + off) % 8) return -1;
    return off;
}

static unsigned long long dockok_hook(void *target, void *ship, void *a3, unsigned long long a4, unsigned long long a5,
                                      unsigned long long a6, unsigned long long a7, unsigned long long a8,
                                      unsigned long long a9, void *a10)
{
    unsigned long long r = g_dockok_orig(target, ship, a3, a4, a5, a6, a7, a8, a9, a10);
    int i, listed = 0, ot, os;
    void **pt, **ps, *keep;
    if ((r & 0xFF) || !target || !ship) return r;
    for (i = 0; i < XO_DOCK_MAX; i++)
        if (g_dock_ships[i] == ship) { listed = 1; break; }
    if (!listed) return r;
    InterlockedIncrement(&g_dock_asked);
    ot = owner_field(target);
    os = owner_field(ship);
    if (ot < 0 || os < 0) return r;
    pt = (void **)((unsigned char *)target + ot);
    ps = (void **)((unsigned char *)ship + os);
    __try {
        if (*pt != *(void **)g_own.player) return r;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return r;
    }
    keep = *ps;
    *ps = *pt;
    __try {
        r = g_dockok_orig(target, ship, a3, a4, a5, a6, a7, a8, a9, a10);
    } __finally {
        *ps = keep;
    }
    if (r & 0xFF) InterlockedIncrement(&g_dock_granted);
    return r;
}

static void dockok_install(void)
{
    const unsigned char *exe = (const unsigned char *)GetModuleHandleA(NULL), *found;
    unsigned char *at, *tr;
    DWORD old;
    int getter, access;
    char why[120], line[200];
    if (g_dockok_state) return;
    g_dockok_state = -1;
    if (!exe || !g_own.ready) return;
    if (!dock_scan(exe, &found, &getter, &access, why, sizeof why)) {
        _snprintf_s(line, sizeof line, _TRUNCATE, "dock hook: not installed (%s: another X4 version)", why);
        dump_log(line);
        return;
    }
    if (getter != g_own.owneroff) {
        _snprintf_s(line, sizeof line, _TRUNCATE,
                    "dock hook: not installed (the check reads the owner at vtable +0x%x, the owner swap at +0x%x)", getter,
                    g_own.owneroff);
        dump_log(line);
        return;
    }
    at = (unsigned char *)found;
    tr = (unsigned char *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return;
    memcpy(tr, at, XO_DOCKOK_HEAD);
    tr[15] = 0xFF;
    tr[16] = 0x25;
    memset(tr + 17, 0, 4);
    *(unsigned char **)(tr + 21) = at + XO_DOCKOK_HEAD;
    g_dockok_orig = (xo_dockok_t)tr;
    if (!VirtualProtect(at, XO_DOCKOK_HEAD, PAGE_EXECUTE_READWRITE, &old)) return;
    {
        unsigned char jmp[XO_DOCKOK_HEAD];
        void *dest = (void *)dockok_hook;
        jmp[0] = 0xFF;
        jmp[1] = 0x25;
        memset(jmp + 2, 0, 4);
        memcpy(jmp + 6, &dest, 8);
        jmp[14] = 0x90;
        memcpy(at, jmp, sizeof jmp);
    }
    VirtualProtect(at, XO_DOCKOK_HEAD, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, XO_DOCKOK_HEAD);
    g_dockok_state = 1;
    _snprintf_s(line, sizeof line, _TRUNCATE, "dock hook: installed (check +0x%llx, owner getter +0x%x)",
                (unsigned long long)(found - exe), getter);
    dump_log(line);
}

XO_API int xo_dock_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m, *at;
    char why[120];
    int ok, getter = 0, access = 0;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    ok = dock_scan(b, &at, &getter, &access, why, sizeof why);
    if (ok)
        _snprintf_s(out, outlen, _TRUNCATE, "check +0x%llx head %d, owner getter +0x%x, access +0x%x",
                    (unsigned long long)(at - b), XO_DOCKOK_HEAD, getter, access);
    else
        _snprintf_s(out, outlen, _TRUNCATE, "not found: %s", why);
    FreeLibrary(m);
    return ok;
}

static int dock_list_put(void *obj, int on)
{
    int i, freei = -1;
    for (i = 0; i < XO_DOCK_MAX; i++) {
        if (g_dock_ships[i] == obj) {
            if (!on) g_dock_ships[i] = NULL;
            return 1;
        }
        if (!g_dock_ships[i] && freei < 0) freei = i;
    }
    if (!on) return 1;
    if (freei < 0) { freei = (int)(g_dock_next % XO_DOCK_MAX); g_dock_next++; g_dock_evicted++; }
    g_dock_ships[freei] = obj;
    return 1;
}

XO_API int xo_dock_allow(unsigned long long id, int on)
{
    void *obj = NULL;
    owner_init();
    if (!g_own.ready) return 0;
    dockok_install();
    if (g_dockok_state != 1) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        obj = NULL;
    }
    if (!obj) return 0;
    return dock_list_put(obj, on);
}

static void dock_clear(void)
{
    int i;
    for (i = 0; i < XO_DOCK_MAX; i++) g_dock_ships[i] = NULL;
}

XO_API int xo_dock_status(int *asked, int *granted)
{
    if (asked) *asked = (int)g_dock_asked;
    if (granted) *granted = (int)g_dock_granted;
    return g_dockok_state;
}

static unsigned char *g_watch_at;
static volatile LONG g_watch_hits;
static DWORD g_watch_tid;

static DWORD WINAPI watch_set(LPVOID arg)
{
    HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, g_watch_tid);
    CONTEXT c;
    int on = arg != NULL;
    if (!t) return 0;
    if (SuspendThread(t) != (DWORD)-1) {
        memset(&c, 0, sizeof c);
        c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        if (GetThreadContext(t, &c)) {
            if (on) {
                c.Dr0 = (DWORD64)g_watch_at;
                c.Dr7 = (c.Dr7 & ~(DWORD64)0xF0003) | 1 | (1 << 16) | (3 << 18);
            } else {
                c.Dr7 &= ~(DWORD64)0xF0003;
            }
            SetThreadContext(t, &c);
        }
        ResumeThread(t);
    }
    CloseHandle(t);
    return 1;
}

static LONG CALLBACK owner_hit(EXCEPTION_POINTERS *ep)
{
    CONTEXT *c = ep->ContextRecord;
    char text[480];
    int n, k;
    unsigned char *exe = (unsigned char *)GetModuleHandleA(NULL);
    LONG hit;
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(c->Dr6 & 1) || !g_watch_at) return EXCEPTION_CONTINUE_SEARCH;
    c->Dr6 &= ~(DWORD64)0xF;
    hit = InterlockedIncrement(&g_watch_hits);
    n = _snprintf_s(text, sizeof text, _TRUNCATE, "owner write %ld: at X4.exe+0x%llx, owner now %p; stack:", hit,
                    (unsigned long long)((unsigned char *)c->Rip - exe), *(void **)g_watch_at);
    __try {
        const unsigned long long *sp = (const unsigned long long *)c->Rsp;
        for (k = 0; k < 64 && n > 0 && n < (int)sizeof text - 24; k++) {
            unsigned long long v = sp[k];
            if (v > (unsigned long long)exe && v < (unsigned long long)exe + 0x8000000) {
                int m = _snprintf_s(text + n, sizeof text - n, _TRUNCATE, " +0x%llx", v - (unsigned long long)exe);
                if (m > 0) n += m;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    dump_log(text);
    if (hit <= 3) write_dump("ownerwrite", ep);
    if (hit >= 20) c->Dr7 &= ~(DWORD64)0xF0003;
    return EXCEPTION_CONTINUE_EXECUTION;
}

XO_API int xo_watch_owner(unsigned long long id)
{
    void *obj = NULL;
    unsigned char *g;
    int off = -1;
    static int veh;
    owner_init();
    if (!g_own.ready) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
        if (obj) {
            g = (unsigned char *)(*(void ***)obj)[g_own.owneroff / 8];
            if (g[0] == 0x48 && g[1] == 0x8B && g[2] == 0x41 && g[4] == 0xC3) off = (signed char)g[3];
            else if (g[0] == 0x48 && g[1] == 0x8B && g[2] == 0x81 && g[7] == 0xC3) off = rd32(g + 3);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        off = -1;
    }
    if (off < 0 || ((ULONG_PTR)obj + off) % 8) {
        dump_log("owner watch: not set (the owner getter has another shape)");
        return 0;
    }
    if (!veh) veh = AddVectoredExceptionHandler(1, owner_hit) != NULL;
    g_watch_at = (unsigned char *)obj + off;
    g_watch_hits = 0;
    g_watch_tid = GetCurrentThreadId();
    {
        char text[120];
        HANDLE t = CreateThread(NULL, 0, watch_set, (LPVOID)1, 0, NULL);
        if (t) {
            WaitForSingleObject(t, 2000);
            CloseHandle(t);
        }
        _snprintf_s(text, sizeof text, _TRUNCATE, "owner watch: set on object %llu (owner at +0x%x)", id, off);
        dump_log(text);
    }
    return 1;
}

#define XO_IDCODE_OFF 0x328
typedef const char *(*xo_getidcode_t)(unsigned long long);

XO_API int xo_set_idcode(unsigned long long id, const char *code)
{
    static xo_getidcode_t get;
    void *obj = NULL;
    size_t n = code ? strlen(code) : 0;
    int ok = 0;
    if (n < 1 || n > 15) return 0;
    if (!get) get = (xo_getidcode_t)GetProcAddress(GetModuleHandleA(NULL), "GetObjectIDCode");
    owner_init();
    if (!get || !g_own.ready) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        const char *now = get(id);
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
        if (obj && now) {
            unsigned char *s = (unsigned char *)obj + XO_IDCODE_OFF;
            unsigned long long len = *(unsigned long long *)(s + 0x10), cap = *(unsigned long long *)(s + 0x18);
            if (cap == 15 && len == strlen(now) && len <= 15 && memcmp(s, now, (size_t)len) == 0) {
                memcpy(s, code, n);
                s[n] = 0;
                *(unsigned long long *)(s + 0x10) = n;
                ok = 1;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    return ok;
}

typedef void (*xo_queuekill_t)(void *c, int method, void *killer, double time);
typedef double (*xo_gametime_t)(void);
XO_API int xo_kill_by(unsigned long long id, unsigned long long killer, int method)
{
    static xo_gametime_t gt;
    int ok = 0;
    if (!gt) gt = (xo_gametime_t)GetProcAddress(GetModuleHandleA(NULL), "GetCurrentGameTime");
    owner_init();
    if (!gt || !g_own.ready || id == 0 || method < 0 || method > 0x14) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        unsigned char *obj = registry ? (unsigned char *)g_own.lookup(registry, id, 4) : NULL;
        void *k = (registry && killer) ? g_own.lookup(registry, killer, 4) : NULL;
        if (obj && (!killer || k)) {
            if (obj[0xd3]) ok = 2;
            else {
                xo_queuekill_t f = *(xo_queuekill_t *)(*(unsigned char **)obj + 0x1548);
                f(obj, method, k, gt());
                ok = 1;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    return ok;
}

XO_API int xo_save_count(void) { return (int)g_saves; }
XO_API int xo_save_cycles(void) { return (int)g_save_cycles; }
XO_API int xo_save_hooked(void) { return g_save_state; }

XO_API double xo_clock(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart && !QueryPerformanceFrequency(&freq)) return 0.0;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}

XO_API void xo_beat(void)
{
    if (!g_dumps_ready) dumps_install();
    if (!g_svg.state) svg_install();
    g_beat = (LONGLONG)GetTickCount64();
}

XO_API int xo_dump_now(const char *kind)
{
    static char clean[33];
    int n = 0;
    for (; kind && *kind && n < 32; kind++) {
        char c = *kind;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') clean[n++] = c;
    }
    clean[n] = 0;
    return write_dump(n ? clean : "asked", NULL);
}

XO_API const char *xo_dump_dir(void) { return g_dumpdir; }

typedef struct lua_State lua_State;
typedef int (*lua_CFunction)(lua_State *L);
typedef ptrdiff_t lua_Integer;
typedef struct luaL_Reg {
    const char *name;
    lua_CFunction func;
} luaL_Reg;

__declspec(dllimport) void lua_pushnil(lua_State *L);
__declspec(dllimport) void lua_pushboolean(lua_State *L, int b);
__declspec(dllimport) void lua_pushinteger(lua_State *L, lua_Integer n);
__declspec(dllimport) void lua_pushlstring(lua_State *L, const char *s, size_t len);
__declspec(dllimport) void lua_pushstring(lua_State *L, const char *s);
__declspec(dllimport) void lua_createtable(lua_State *L, int narr, int nrec);
__declspec(dllimport) const char *luaL_checklstring(lua_State *L, int arg, size_t *len);
__declspec(dllimport) lua_Integer luaL_checkinteger(lua_State *L, int arg);
__declspec(dllimport) double luaL_checknumber(lua_State *L, int arg);
__declspec(dllimport) void luaL_setfuncs(lua_State *L, const luaL_Reg *l, int nup);
__declspec(dllimport) void lua_pushnumber(lua_State *L, double n);
__declspec(dllimport) void lua_setfield(lua_State *L, int idx, const char *k);
__declspec(dllimport) void lua_rawseti(lua_State *L, int idx, int n);
__declspec(dllimport) void lua_rawgeti(lua_State *L, int idx, int n);
__declspec(dllimport) void lua_settop(lua_State *L, int idx);
__declspec(dllimport) int lua_gettop(lua_State *L);
__declspec(dllimport) int lua_type(lua_State *L, int idx);
__declspec(dllimport) double lua_tonumber(lua_State *L, int idx);
__declspec(dllimport) int lua_toboolean(lua_State *L, int idx);
__declspec(dllimport) const char *lua_tolstring(lua_State *L, int idx, size_t *len);
__declspec(dllimport) const void *lua_topointer(lua_State *L, int idx);
__declspec(dllimport) lua_CFunction lua_tocfunction(lua_State *L, int idx);
__declspec(dllimport) size_t lua_objlen(lua_State *L, int idx);
#define XO_LUA_TNIL 0
#define XO_LUA_TBOOLEAN 1
#define XO_LUA_TNUMBER 3
#define XO_LUA_TSTRING 4
#define XO_LUA_TTABLE 5
#define XO_LUA_TUSERDATA 7
#define XO_LUA_TCDATA 10

#define XO_ORD_RING 512
#define XO_ORD_VALS 5
#define XO_ORD_TEXT 40
#define XO_ORD_EXPORTS 15
#define XO_ORD_LUAFN 2
#define XO_ORD_SELFTEST (XO_ORD_EXPORTS + XO_ORD_LUAFN)
#define XO_ORD_N (XO_ORD_SELFTEST + 1)

enum { XO_V_NONE, XO_V_NIL, XO_V_BOOL, XO_V_INT, XO_V_NUM, XO_V_STR, XO_V_ID, XO_V_POS, XO_V_OTHER };

typedef unsigned long long xo_u64;
typedef xo_u64 (*xo_ord6_t)(xo_u64, xo_u64, xo_u64, xo_u64, xo_u64, xo_u64);

typedef struct {
    const char *name, *kinds;
    const char *names[XO_ORD_VALS];
    char ret;
} xo_ord_def;

static const xo_ord_def XO_ORD_DEFS[XO_ORD_N] = {
    {"AdjustOrder", "nnbbc", {"idx", "newidx", "enabled", "forcestates"}, 'b'},
    {"CreateOrder3", "sbbb", {"order", "default", "override", "temp"}, 'u'},
    {"EnableOrder", "n", {"idx"}, 'b'},
    {"RemoveOrder2", "nbcb", {"idx", "playercancelled", NULL, "onlyimmediate"}, 'b'},
    {"RemoveAllOrders", "", {NULL}, 'b'},
    {"RemoveAllOrders2", "bb", {"onlytrade", "onlypriority"}, 'b'},
    {"ResetOrder", "nb", {"idx", "usedefault"}, 'v'},
    {"SetOrderLoop", "nc", {"idx"}, 'b'},
    {"ResetOrderLoop", "", {NULL}, 'v'},
    {"SetCurrentLoopOrder", "nbbc", {"idx", "enabled", "forcestates"}, 'v'},
    {"EnablePlannedDefaultOrder", "c", {NULL}, 'b'},
    {"RemovePlannedDefaultOrder", "", {NULL}, 'v'},
    {"CreateDeployToStationOrder", "", {NULL}, 'u'},
    {"SetOrderSyncPointID", "nuc", {"idx", "syncid"}, 'b'},
    {"RemoveOrderSyncPointID", "n", {"idx"}, 'v'},
    {"SetOrderParam", "LLLL", {"order", "param", "index", "value"}, 'L'},
    {"RemoveOrderListParam", "LLL", {"order", "param", "index"}, 'L'},
    {"selftest", "nnbbc", {"idx", "newidx", "enabled", "forcestates"}, 'b'},
};

typedef struct {
    unsigned int seq;
    unsigned char fn, ok, nv, pad;
    xo_u64 id, result;
    double time, pos[3];
    unsigned char vt[XO_ORD_VALS];
    xo_u64 vu[XO_ORD_VALS];
    double vn[XO_ORD_VALS];
    char vs[XO_ORD_VALS][XO_ORD_TEXT];
} xo_ord_ev;

static struct {
    void *orig[XO_ORD_N];
    unsigned char *at[XO_ORD_N];
    int state[XO_ORD_N];
    unsigned char *tramp;
    int ntramp;
    double (*gametime)(void);
    char why[300];
} g_ord;
static xo_ord_ev g_ord_ring[XO_ORD_RING];
static volatile LONG g_ord_head, g_ord_tail;
static volatile LONG g_ord_busy, g_ord_watch, g_ord_seq, g_ord_recorded, g_ord_dropped, g_ord_checkonly;

static int insn_len(const unsigned char *p)
{
    int n = 0, rexw = 0, o16 = 0, imm = 0;
    unsigned char op, modrm, mod, rm;
    if (p[0] == 0xFF && p[1] == 0x25 && !p[2] && !p[3] && !p[4] && !p[5]) return 14;
    while (p[n] == 0x66 || p[n] == 0xF2 || p[n] == 0xF3) {
        if (p[n] == 0x66) o16 = 1;
        if (++n > 2) return 0;
    }
    if ((p[n] & 0xF0) == 0x40) rexw = (p[n++] & 8) != 0;
    op = p[n++];
    if (op >= 0x50 && op <= 0x5F) return n;
    if (op == 0x90) return n;
    if (op >= 0xB0 && op <= 0xB7) return n + 1;
    if (op >= 0xB8 && op <= 0xBF) return n + (rexw ? 8 : o16 ? 2 : 4);
    if (op == 0x6A) return n + 1;
    if (op == 0x68) return n + 4;
    if (op == 0x0F) {
        op = p[n++];
        switch (op) {
        case 0x10: case 0x11: case 0x28: case 0x29: case 0x57: case 0x6F: case 0x7F: case 0xD6:
        case 0xB6: case 0xB7: case 0xBE: case 0xBF: case 0x1F:
            break;
        default:
            return 0;
        }
    } else {
        switch (op) {
        case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8D:
        case 0x01: case 0x03: case 0x09: case 0x0B: case 0x21: case 0x23: case 0x29: case 0x2B:
        case 0x31: case 0x33: case 0x39: case 0x3B: case 0x84: case 0x85:
            break;
        case 0x80: case 0x83: imm = 1; break;
        case 0x81: imm = o16 ? 2 : 4; break;
        case 0xC6: imm = 1; if (((p[n] >> 3) & 7) != 0) return 0; break;
        case 0xC7: imm = o16 ? 2 : 4; if (((p[n] >> 3) & 7) != 0) return 0; break;
        default:
            return 0;
        }
    }
    modrm = p[n++];
    mod = modrm >> 6;
    rm = modrm & 7;
    if (mod != 3) {
        if (rm == 4) {
            if (mod == 0 && (p[n] & 7) == 5) n += 4;
            n++;
        } else if (mod == 0 && rm == 5) {
            return 0;
        }
        if (mod == 1) n += 1;
        else if (mod == 2) n += 4;
    }
    return n + imm;
}

static int hook_head(const unsigned char *f)
{
    int n = 0, k;
    __try {
        while (n < 14) {
            k = insn_len(f + n);
            if (!k) return 0;
            n += k;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return n <= 32 ? n : 0;
}

static const unsigned char *thunk_target(const unsigned char *f)
{
    int i;
    __try {
        for (i = 0; i < 24; i++) {
            if (f[i] == 0xC3 || f[i] == 0xCC) return NULL;
            if (f[i] == 0xE8 || f[i] == 0xE9) return f + i + 5 + rd32(f + i + 1);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return NULL;
}

static int ord_install(int k, unsigned char *at, void *hook)
{
    unsigned char *tr, jmp[32];
    void *back;
    DWORD old;
    int head;
    if (g_ord.state[k] == 1) return 1;
    if (!at) return 0;
    head = hook_head(at);
    if (!head) {
        g_ord.state[k] = -1;
        return 0;
    }
    if (!g_ord.tramp) {
        HMODULE pin;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)ord_install, &pin);
        g_ord.tramp = (unsigned char *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!g_ord.tramp) return 0;
    }
    if (g_ord.ntramp >= 4096 / 64) return 0;
    tr = g_ord.tramp + 64 * g_ord.ntramp++;
    memcpy(tr, at, (size_t)head);
    tr[head] = 0xFF;
    tr[head + 1] = 0x25;
    memset(tr + head + 2, 0, 4);
    back = at + head;
    memcpy(tr + head + 6, &back, 8);
    FlushInstructionCache(GetCurrentProcess(), tr, 64);
    g_ord.orig[k] = tr;
    g_ord.at[k] = at;
    jmp[0] = 0xFF;
    jmp[1] = 0x25;
    memset(jmp + 2, 0, 4);
    memcpy(jmp + 6, &hook, 8);
    memset(jmp + 14, 0x90, sizeof jmp - 14);
    if (!VirtualProtect(at, (SIZE_T)head, PAGE_EXECUTE_READWRITE, &old)) {
        g_ord.orig[k] = NULL;
        g_ord.state[k] = -1;
        return 0;
    }
    memcpy(at, jmp, (size_t)head);
    VirtualProtect(at, (SIZE_T)head, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, (SIZE_T)head);
    g_ord.state[k] = 1;
    return 1;
}

static xo_ord_ev *ord_begin(int k)
{
    xo_ord_ev *e;
    if (InterlockedCompareExchange(&g_ord_busy, 1, 0) != 0) {
        InterlockedIncrement(&g_ord_dropped);
        return NULL;
    }
    if (g_ord_head - g_ord_tail >= XO_ORD_RING) {
        InterlockedIncrement(&g_ord_dropped);
        InterlockedExchange(&g_ord_busy, 0);
        return NULL;
    }
    e = &g_ord_ring[g_ord_head % XO_ORD_RING];
    memset(e, 0, sizeof *e);
    e->fn = (unsigned char)k;
    e->seq = (unsigned int)InterlockedIncrement(&g_ord_seq);
    __try {
        e->time = g_ord.gametime ? g_ord.gametime() : 0.0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        e->time = 0.0;
    }
    return e;
}

static void ord_commit(void)
{
    InterlockedIncrement(&g_ord_head);
    InterlockedIncrement(&g_ord_recorded);
    InterlockedExchange(&g_ord_busy, 0);
}

static int ord_is_checkonly(int k, const xo_u64 *a)
{
    const char *kinds = XO_ORD_DEFS[k].kinds;
    int i;
    for (i = 0; i < XO_ORD_VALS && kinds[i]; i++)
        if (kinds[i] == 'c' && (a[i] & 0xFF)) return 1;
    return 0;
}

static xo_u64 ord_call(int k, xo_u64 id, xo_u64 a1, xo_u64 a2, xo_u64 a3, xo_u64 a4, xo_u64 a5)
{
    xo_u64 a[XO_ORD_VALS] = {a1, a2, a3, a4, a5};
    xo_u64 r = ((xo_ord6_t)g_ord.orig[k])(id, a1, a2, a3, a4, a5);
    const xo_ord_def *d = &XO_ORD_DEFS[k];
    xo_ord_ev *e;
    int i;
    if (!g_ord_watch) return r;
    if (ord_is_checkonly(k, a)) {
        InterlockedIncrement(&g_ord_checkonly);
        return r;
    }
    e = ord_begin(k);
    if (!e) return r;
    e->id = id;
    e->ok = d->ret == 'b' ? (r & 0xFF) != 0 : d->ret == 'u' ? (r & 0xFFFFFFFF) != 0 : 1;
    e->result = d->ret == 'b' ? (r & 0xFF) != 0 : d->ret == 'u' ? (r & 0xFFFFFFFF) : 0;
    for (i = 0; i < XO_ORD_VALS && d->kinds[i]; i++) {
        switch (d->kinds[i]) {
        case 'n': e->vt[i] = XO_V_INT; e->vu[i] = a[i]; break;
        case 'u': e->vt[i] = XO_V_INT; e->vu[i] = a[i] & 0xFFFFFFFF; break;
        case 'b': e->vt[i] = XO_V_BOOL; e->vu[i] = (a[i] & 0xFF) != 0; break;
        case 's':
            e->vt[i] = XO_V_STR;
            __try {
                if (a[i]) strncpy_s(e->vs[i], XO_ORD_TEXT, (const char *)a[i], _TRUNCATE);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                e->vs[i][0] = 0;
            }
            break;
        default: e->vt[i] = XO_V_NONE; break;
        }
    }
    e->nv = (unsigned char)i;
    ord_commit();
    return r;
}

#define XO_ORD_HOOK(k) \
    static xo_u64 ord_hook_##k(xo_u64 id, xo_u64 a1, xo_u64 a2, xo_u64 a3, xo_u64 a4, xo_u64 a5) \
    { return ord_call(k, id, a1, a2, a3, a4, a5); }
XO_ORD_HOOK(0) XO_ORD_HOOK(1) XO_ORD_HOOK(2) XO_ORD_HOOK(3) XO_ORD_HOOK(4) XO_ORD_HOOK(5) XO_ORD_HOOK(6)
XO_ORD_HOOK(7) XO_ORD_HOOK(8) XO_ORD_HOOK(9) XO_ORD_HOOK(10) XO_ORD_HOOK(11) XO_ORD_HOOK(12) XO_ORD_HOOK(13)
XO_ORD_HOOK(14) XO_ORD_HOOK(17)
static void *const XO_ORD_HOOKS[XO_ORD_EXPORTS] = {
    (void *)ord_hook_0, (void *)ord_hook_1, (void *)ord_hook_2, (void *)ord_hook_3, (void *)ord_hook_4,
    (void *)ord_hook_5, (void *)ord_hook_6, (void *)ord_hook_7, (void *)ord_hook_8, (void *)ord_hook_9,
    (void *)ord_hook_10, (void *)ord_hook_11, (void *)ord_hook_12, (void *)ord_hook_13, (void *)ord_hook_14,
};

static xo_u64 lua_id_at(lua_State *L, int i)
{
    int t = lua_type(L, i);
    const void *p;
    if (t == XO_LUA_TNUMBER) return (xo_u64)lua_tonumber(L, i);
    if (t != XO_LUA_TUSERDATA && t != XO_LUA_TCDATA) return 0;
    p = lua_topointer(L, i);
    if (p) {
        xo_u64 v = 0;
        __try {
            v = *(const xo_u64 *)p;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            v = 0;
        }
        return v;
    }
    return 0;
}

static void lua_val(lua_State *L, int i, xo_ord_ev *e, int v)
{
    int t = lua_type(L, i);
    switch (t) {
    case XO_LUA_TNIL: e->vt[v] = XO_V_NIL; break;
    case XO_LUA_TBOOLEAN: e->vt[v] = XO_V_BOOL; e->vu[v] = lua_toboolean(L, i) != 0; break;
    case XO_LUA_TNUMBER: e->vt[v] = XO_V_NUM; e->vn[v] = lua_tonumber(L, i); break;
    case XO_LUA_TSTRING: {
        size_t len = 0;
        const char *s = lua_tolstring(L, i, &len);
        e->vt[v] = XO_V_STR;
        if (s) strncpy_s(e->vs[v], XO_ORD_TEXT, s, _TRUNCATE);
        break;
    }
    case XO_LUA_TUSERDATA: case XO_LUA_TCDATA: e->vt[v] = XO_V_ID; e->vu[v] = lua_id_at(L, i); break;
    case XO_LUA_TTABLE: {
        int top = lua_gettop(L), j;
        e->vt[v] = XO_V_OTHER;
        lua_rawgeti(L, i, 1);
        lua_rawgeti(L, i, 2);
        if ((lua_type(L, -2) == XO_LUA_TUSERDATA || lua_type(L, -2) == XO_LUA_TCDATA)
            && lua_type(L, -1) == XO_LUA_TTABLE && lua_objlen(L, -1) == 3) {
            e->vt[v] = XO_V_POS;
            e->vu[v] = lua_id_at(L, top + 1);
            for (j = 0; j < 3; j++) {
                lua_rawgeti(L, top + 2, j + 1);
                e->pos[j] = lua_tonumber(L, -1);
                lua_settop(L, top + 2);
            }
        }
        lua_settop(L, top);
        break;
    }
    default: e->vt[v] = XO_V_OTHER; break;
    }
}

static int ord_lua_call(int k, lua_State *L)
{
    const xo_ord_def *d = &XO_ORD_DEFS[k];
    xo_ord_ev tmp, *e;
    int n, i, nv = (int)strlen(d->kinds);
    if (!g_ord_watch) return ((lua_CFunction)g_ord.orig[k])(L);
    memset(&tmp, 0, sizeof tmp);
    tmp.id = lua_id_at(L, 1);
    for (i = 0; i < nv && i < XO_ORD_VALS; i++) lua_val(L, i + 2, &tmp, i);
    tmp.nv = (unsigned char)i;
    n = ((lua_CFunction)g_ord.orig[k])(L);
    e = ord_begin(k);
    if (!e) return n;
    tmp.seq = e->seq;
    tmp.time = e->time;
    tmp.fn = e->fn;
    tmp.ok = n >= 1 && lua_type(L, -1) == XO_LUA_TBOOLEAN && lua_toboolean(L, -1);
    tmp.result = tmp.ok;
    *e = tmp;
    ord_commit();
    return n;
}

static int ord_lua_hook_15(lua_State *L) { return ord_lua_call(15, L); }
static int ord_lua_hook_16(lua_State *L) { return ord_lua_call(16, L); }

XO_API int xo_orders_install(void)
{
    HMODULE exe = GetModuleHandleA(NULL);
    int k, n = 0;
    if (exe && !g_ord.gametime) g_ord.gametime = (double (*)(void))GetProcAddress(exe, "GetCurrentGameTime");
    for (k = 0; k < XO_ORD_EXPORTS; k++) {
        if (!g_ord.state[k] && exe) {
            unsigned char *f = (unsigned char *)GetProcAddress(exe, XO_ORD_DEFS[k].name);
            if (!f || !ord_install(k, f, XO_ORD_HOOKS[k])) g_ord.state[k] = -1;
        }
        n += g_ord.state[k] == 1;
    }
    return n;
}

static int ord_install_lua(lua_State *L, int i, int k, lua_CFunction hook)
{
    lua_CFunction f;
    HMODULE m = NULL;
    if (g_ord.state[k] == 1) return 1;
    if (lua_type(L, i) <= XO_LUA_TNIL) return 0;
    f = lua_tocfunction(L, i);
    if (!f || (k == XO_ORD_EXPORTS + 1 && f == lua_tocfunction(L, i - 1)) || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  (LPCSTR)f, &m)
        || (m != GetModuleHandleA(NULL) && m != (HMODULE)g_self)) {
        g_ord.state[k] = -1;
        return 0;
    }
    return ord_install(k, (unsigned char *)f, (void *)hook);
}

static void ord_status_text(void)
{
    int k, len;
    len = _snprintf_s(g_ord.why, sizeof g_ord.why, _TRUNCATE, "hooked:");
    for (k = 0; k < XO_ORD_SELFTEST && len > 0; k++) {
        if (g_ord.state[k] == 1) continue;
        if (len == 7) len = _snprintf_s(g_ord.why, sizeof g_ord.why, _TRUNCATE, "not hooked:");
        len += _snprintf_s(g_ord.why + len, sizeof g_ord.why - len, _TRUNCATE, " %s%s", XO_ORD_DEFS[k].name,
                           g_ord.state[k] == 0 ? " (not given)" : "");
    }
    if (len == 7) _snprintf_s(g_ord.why, sizeof g_ord.why, _TRUNCATE, "all %d hooked", XO_ORD_SELFTEST);
}

XO_API int xo_orders_watch(int on)
{
    LONG was = g_ord_watch;
    if (on >= 0) InterlockedExchange(&g_ord_watch, on ? 1 : 0);
    return was != 0;
}

XO_API int xo_orders_status(int *recorded, int *dropped, int *checkonly, const char **why)
{
    int k, n = 0;
    for (k = 0; k < XO_ORD_SELFTEST; k++) n += g_ord.state[k] == 1;
    if (recorded) *recorded = (int)g_ord_recorded;
    if (dropped) *dropped = (int)g_ord_dropped;
    if (checkonly) *checkonly = (int)g_ord_checkonly;
    ord_status_text();
    if (why) *why = g_ord.why;
    return n;
}

XO_API int xo_orders_test(const char *exepath, char *out, int outlen)
{
    static const char *thunks[3][2] = {{"CreateOrder", "CreateOrder3"}, {"CreateOrder2", "CreateOrder3"},
                                       {"RemoveOrder", "RemoveOrder2"}};
    static const unsigned int luarva[XO_ORD_LUAFN] = {0x2c2d90, 0x2c3230};
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *f[XO_ORD_SELFTEST];
    int k, len = 0, ok = 1, hookable = 0, callers[XO_ORD_SELFTEST] = {0};
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    for (k = 0; k < XO_ORD_SELFTEST; k++) {
        int head;
        f[k] = k < XO_ORD_EXPORTS ? (const unsigned char *)GetProcAddress(m, XO_ORD_DEFS[k].name)
                                  : (const unsigned char *)m + luarva[k - XO_ORD_EXPORTS];
        head = f[k] ? hook_head(f[k]) : 0;
        hookable += head > 0;
        if (!head) ok = 0;
        len += _snprintf_s(out + len, outlen - len, _TRUNCATE, "%s%s %d", k ? ", " : "", XO_ORD_DEFS[k].name, head);
        if (len < 0) return 0;
    }
    for (k = 0; k < 3; k++) {
        const unsigned char *t = (const unsigned char *)GetProcAddress(m, thunks[k][0]);
        const unsigned char *to = (const unsigned char *)GetProcAddress(m, thunks[k][1]);
        int good = t && to && thunk_target(t) == to;
        if (!good) ok = 0;
        len += _snprintf_s(out + len, outlen - len, _TRUNCATE, "; %s->%s %s", thunks[k][0], thunks[k][1], good ? "yes" : "NO");
        if (len < 0) return 0;
    }
    {
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((unsigned char *)m + ((IMAGE_DOS_HEADER *)m)->e_lfanew);
        IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
        int s, total = 0;
        for (s = 0; s < nt->FileHeader.NumberOfSections; s++) {
            const unsigned char *b = (const unsigned char *)m + sec[s].VirtualAddress, *p;
            if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
            for (p = b; p + 5 <= b + sec[s].Misc.VirtualSize; p++) {
                const unsigned char *to;
                if (*p != 0xE8 && *p != 0xE9) continue;
                to = p + 5 + rd32(p + 1);
                for (k = 0; k < XO_ORD_SELFTEST; k++)
                    if (to == f[k]) { callers[k]++; total++; }
            }
        }
        len += _snprintf_s(out + len, outlen - len, _TRUNCATE, "; callers: %d (CreateOrder3 %d, RemoveOrder2 %d)", total,
                           callers[1], callers[3]);
        if (len < 0) return 0;
        if (total != callers[1] + callers[3] || callers[1] != 2 || callers[3] != 1) ok = 0;
    }
    _snprintf_s(out + len, outlen - len, _TRUNCATE, "; hookable %d of %d", hookable, XO_ORD_SELFTEST);
    return ok;
}

#pragma optimize("", off)
static volatile LONG g_ord_test_calls;
static xo_u64 ord_test_target(xo_u64 id, xo_u64 idx, xo_u64 newidx, xo_u64 enabled, xo_u64 force, xo_u64 checkonly)
{
    InterlockedIncrement(&g_ord_test_calls);
    return (id + idx * 10 + newidx * 100 + (enabled & 0xFF) + (force & 0xFF) + (checkonly & 0xFF)) & 1 ? 1 : 0x100;
}
static int l_orders_probe(lua_State *L)
{
    int n = lua_gettop(L);
    lua_pushboolean(L, n == 5);
    InterlockedIncrement(&g_ord_test_calls);
    return 1;
}
#pragma optimize("", on)

XO_API int xo_orders_selftest(char *out, int outlen)
{
    xo_ord6_t volatile call = ord_test_target;
    LONG calls0 = g_ord_test_calls, rec0 = g_ord_recorded, chk0 = g_ord_checkonly;
    xo_u64 r1, r2;
    int head = g_ord.state[XO_ORD_SELFTEST] ? 0 : hook_head((const unsigned char *)ord_test_target);
    int probe = g_ord.state[XO_ORD_EXPORTS] ? 0 : hook_head((const unsigned char *)l_orders_probe);
    int ok = ord_install(XO_ORD_SELFTEST, (unsigned char *)ord_test_target, (void *)ord_hook_17);
    xo_orders_watch(1);
    r1 = call(4242, 2, 1, 1, 0, 0);
    r2 = call(4242, 2, 1, 1, 0, 1);
    ok = ok && g_ord_test_calls - calls0 == 2 && r1 == 1 && r2 == 0x100 && g_ord_recorded - rec0 == 1
         && g_ord_checkonly - chk0 == 1;
    _snprintf_s(out, outlen, _TRUNCATE,
                "hooked %d (head %d; the Lua probe's %d), original ran %ld times, results %llu %llu, recorded %ld, checkonly %ld",
                g_ord.state[XO_ORD_SELFTEST], head, probe, g_ord_test_calls - calls0, r1, r2, g_ord_recorded - rec0,
                g_ord_checkonly - chk0);
    return ok;
}

#define XO_FRZ_MAX 1024
#define XO_FRZ_NPAT 7
#define XO_DIR_ENT 0x238
#define XO_CTX_ENT 0x120
#define XO_CTX_ATT 0x128
#define XO_ENT_ATT 0x1EC
#define XO_CTX_MASK 0x188
#define XO_CTX_NEXT 0xB8
#define XO_FRAME_TIMEOUT 0x28
#define XO_FRAME_BLOCKED 0x30
#define XO_WAKE_CHILD 0x20

static const char *const XO_FRZ_PAT[XO_FRZ_NPAT] = {
    "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 54 41 56 41 57 48 83 ec 30 48 8b 2d ?? ?? ?? ?? "
    "48 b8 00 00 00 00 00 00 f0 bf 0f 29 74 24 20 48 8b d9 f3 0f 10 35 ?? ?? ?? ?? 49 bf 2d 7f 95 4c 2d f4 51 58 "
    "48 89 41 28 49 bc 4f 81 67 f7 7e 7b 05 14 48 89 0d ?? ?? ?? ?? c6 41 30 00",
    "48 89 54 24 10 48 83 ec 28 8b 81 30 02 00 00 4c 8b c2 48 8d 14 c2 48 8d 04 40 48 8d 0c c1 48 81 c1 00 02 00 00 "
    "48 83 ba b0 01 00 00 ff 75 ?? 48 8b 41 08 48 2b 01 48 c1 f8 03 48 89 82 b0 01 00 00",
    "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 c7 81 88 01 00 00 00 00 00 00 48 8b f9 48 8b b1 c8 00 00 00 "
    "48 8b 99 c0 00 00 00",
    "48 89 5c 24 08 57 48 83 ec 20 48 8b d9 e8 ?? ?? ?? ?? 48 8b 3d ?? ?? ?? ?? 48 b8 00 00 00 00 00 00 f0 bf "
    "48 89 83 90 01 00 00 48 81 c7 c0 01 00 00 c7 83 8c 01 00 00 00 00 00 00",
    "49 8b 85 20 01 00 00 48 89 81 38 02 00 00",
    "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 48 89 4c 24 08 57 48 83 ec 20 49 8b d8 48 8b f2 48 8b f9 33 ed "
    "48 89 a9 a8 00 00 00 48 8b 05 ?? ?? ?? ?? 48 89 81 b0 00 00 00 48 8b 05 ?? ?? ?? ?? 48 85 c0 74 08 48 05 b8 00 00 00 "
    "eb 07 48 8d 05 ?? ?? ?? ?? 48 89 08 48 89 a9 b8 00 00 00 48 89 0d ?? ?? ?? ?? e8 ?? ?? ?? ?? 48 8d 05 ?? ?? ?? ?? "
    "48 89 07",
    "40 57 48 83 ec 20 48 8b 81 20 01 00 00 8b b9 28 01 00 00 8b 90 ec 01 00 00 3b fa 75 08 32 c0 48 83 c4 20 5f c3"};
static const char *const XO_FRZ_NAME[XO_FRZ_NPAT] = {"runner", "wake", "clear", "director", "move", "context", "attention"};

typedef void (*xo_frz_run_t)(void *);
typedef void (*xo_frz_wake_t)(void *, void *);
typedef char (*xo_frz_att_t)(void *);

typedef struct {
    const unsigned char *hit[XO_FRZ_NPAT];
    int count[XO_FRZ_NPAT];
    void **director;
    void **head;
    const void *vtable;
} xo_frz_scan;

static struct {
    int state;
    xo_frz_run_t orig;
    xo_frz_wake_t wake;
    xo_frz_att_t att;
    void **director, **head;
    const void *vtable;
    char why[300];
} g_frz;
static void *volatile g_frz_ent[XO_FRZ_MAX];
static unsigned long long g_frz_id[XO_FRZ_MAX];
static volatile LONG g_frz_top, g_frz_count, g_frz_skips, g_frz_woken, g_frz_stale, g_frz_att_held;
static volatile DWORD g_frz_tid_move, g_frz_tid_lua;
static volatile LONG g_frz_tid_logged;

static int frz_scan(const unsigned char *base, xo_frz_scan *r, char *why, int whylen)
{
    int i, len = 0;
    const unsigned char *run, *dirfn, *ctor, *tail;
    memset(r, 0, sizeof *r);
    why[0] = 0;
    for (i = 0; i < XO_FRZ_NPAT; i++) {
        r->hit[i] = pat_find(base, XO_FRZ_PAT[i], &r->count[i]);
        if (!r->hit[i])
            len += _snprintf_s(why + len, whylen - len, _TRUNCATE, "%s%s: %d matches", len ? ", " : "", XO_FRZ_NAME[i],
                               r->count[i]);
        if (len < 0) return 0;
    }
    if (len) return 0;
    run = r->hit[0];
    dirfn = r->hit[3];
    ctor = r->hit[5];
    tail = rip_at(ctor + 46);
    if (rip_at(run + 33) != rip_at(run + 90)) {
        _snprintf_s(why, whylen, _TRUNCATE, "the runner reads and writes two different frame globals");
        return 0;
    }
    if (rip_at(dirfn + 14) != r->hit[2]) {
        _snprintf_s(why, whylen, _TRUNCATE, "FUN_141066950 doesn't call the wake-state clear");
        return 0;
    }
    if (rip_at(ctor + 60) != tail || rip_at(ctor + 97) != tail) {
        _snprintf_s(why, whylen, _TRUNCATE, "the context list's tail differs in its three uses");
        return 0;
    }
    r->director = (void **)rip_at(dirfn + 21);
    r->head = (void **)rip_at(ctor + 80);
    r->vtable = rip_at(ctor + 109);
    return 1;
}

static int frz_listed(void *ent)
{
    LONG i, top = g_frz_top;
    for (i = 0; i < top; i++) {
        if (g_frz_ent[i] != ent) continue;
        if (g_frz_id[i] && g_own.ready) {
            void *obj = NULL;
            __try {
                void *registry = *(void **)g_own.registry;
                obj = registry ? g_own.lookup(registry, g_frz_id[i], 4) : NULL;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                obj = NULL;
            }
            if (obj != ent) {
                g_frz_ent[i] = NULL;
                g_frz_id[i] = 0;
                InterlockedDecrement(&g_frz_count);
                InterlockedIncrement(&g_frz_stale);
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

static void frz_threads(void)
{
    char line[160];
    if (!g_frz_tid_move || !g_frz_tid_lua || InterlockedExchange(&g_frz_tid_logged, 1)) return;
    _snprintf_s(line, sizeof line, _TRUNCATE, "threads: Move %lu, the mod's Lua %lu (%s)", (unsigned long)g_frz_tid_move,
                (unsigned long)g_frz_tid_lua, g_frz_tid_move == g_frz_tid_lua ? "the same" : "different");
    dump_log(line);
}

static char frz_att_hook(unsigned char *ctx)
{
    if (g_frz_count > 0 && ctx) {
        void *ent = NULL;
        __try {
            ent = *(void **)(ctx + XO_CTX_ENT);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ent = NULL;
        }
        if (ent && frz_listed(ent)) {
            if (InterlockedIncrement(&g_frz_att_held) == 1) dump_log("freeze: a frozen entity's attention change held back (the first)");
            return 0;
        }
    }
    return g_frz.att(ctx);
}

static void frz_hook(unsigned char *frame)
{
    g_move_tid_now = GetCurrentThreadId();
    if (!g_frz_tid_move) {
        g_frz_tid_move = GetCurrentThreadId();
        frz_threads();
    }
    if (g_frz_count > 0 && frame) {
        void *ent = NULL;
        __try {
            unsigned char *dir = (unsigned char *)*g_frz.director;
            if (dir) ent = *(void **)(dir + XO_DIR_ENT);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ent = NULL;
        }
        if (ent && frz_listed(ent)) {
            InterlockedIncrement(&g_frz_skips);
            *(unsigned long long *)(frame + XO_FRAME_TIMEOUT) = 0xBFF0000000000000ULL;
            frame[XO_FRAME_BLOCKED] = 1;
            return;
        }
    }
    g_frz.orig(frame);
}

static int frz_wake(void *ent)
{
    int n = 0, guard = 0;
    __try {
        unsigned char *dir = (unsigned char *)*g_frz.director, *c;
        for (c = dir ? (unsigned char *)*g_frz.head : NULL; c && guard < 1000000;
             c = *(unsigned char **)(c + XO_CTX_NEXT), guard++) {
            if (*(const void **)c != g_frz.vtable || *(void **)(c + XO_CTX_ENT) != ent) continue;
            *(int *)(c + XO_CTX_ATT) = *(int *)((unsigned char *)ent + XO_ENT_ATT);
            *(unsigned int *)(c + XO_CTX_MASK) |= XO_WAKE_CHILD;
            g_frz.wake(dir, c);
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_frz_woken += n;
    return n;
}

static int frz_list(void *ent, unsigned long long id)
{
    LONG i, freei = -1, top = g_frz_top;
    for (i = 0; i < top; i++) {
        if (g_frz_ent[i] == ent) return 1;
        if (!g_frz_ent[i] && freei < 0) freei = i;
    }
    if (freei < 0) {
        if (top >= XO_FRZ_MAX) return 0;
        freei = top;
    }
    g_frz_id[freei] = id;
    MemoryBarrier();
    g_frz_ent[freei] = ent;
    if (freei == top) InterlockedIncrement(&g_frz_top);
    InterlockedIncrement(&g_frz_count);
    return 1;
}

static int frz_unlist(void *ent)
{
    LONG i, top = g_frz_top;
    for (i = 0; i < top; i++) {
        if (g_frz_ent[i] != ent) continue;
        g_frz_ent[i] = NULL;
        g_frz_id[i] = 0;
        InterlockedDecrement(&g_frz_count);
        frz_wake(ent);
        return 1;
    }
    return 0;
}

static void *frz_patch(unsigned char *at, int head, void *hook)
{
    unsigned char *tr, jmp[32];
    void *back = at + head;
    DWORD old;
    HMODULE pin;
    if (head < 14 || head > 32) return NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)frz_patch, &pin);
    tr = (unsigned char *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return NULL;
    memcpy(tr, at, (size_t)head);
    tr[head] = 0xFF;
    tr[head + 1] = 0x25;
    memset(tr + head + 2, 0, 4);
    memcpy(tr + head + 6, &back, 8);
    FlushInstructionCache(GetCurrentProcess(), tr, 64);
    jmp[0] = 0xFF;
    jmp[1] = 0x25;
    memset(jmp + 2, 0, 4);
    memcpy(jmp + 6, &hook, 8);
    memset(jmp + 14, 0x90, sizeof jmp - 14);
    if (!VirtualProtect(at, (SIZE_T)head, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    memcpy(at, jmp, (size_t)head);
    VirtualProtect(at, (SIZE_T)head, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, (SIZE_T)head);
    return tr;
}

#pragma optimize("", off)
static volatile LONG g_chain_calls[3];
static xo_u64 chain_target(xo_u64 a, xo_u64 b)
{
    InterlockedIncrement(&g_chain_calls[0]);
    return a * 10 + b;
}
#pragma optimize("", on)
static xo_u64 (*g_chain_tr1)(xo_u64, xo_u64), (*g_chain_tr2)(xo_u64, xo_u64);
static int g_chain_head1, g_chain_head2;
static xo_u64 chain_hook1(xo_u64 a, xo_u64 b) { InterlockedIncrement(&g_chain_calls[1]); return g_chain_tr1(a, b) + 1000; }
static xo_u64 chain_hook2(xo_u64 a, xo_u64 b) { InterlockedIncrement(&g_chain_calls[2]); return g_chain_tr2(a, b) + 100000; }
XO_API int xo_hook_chain_selftest(char *out, int outlen)
{
    xo_u64 (*volatile call)(xo_u64, xo_u64) = chain_target;
    LONG c0 = g_chain_calls[0], c1 = g_chain_calls[1], c2 = g_chain_calls[2];
    xo_u64 r;
    int ok;
    if (!g_chain_tr1) {
        g_chain_head1 = hook_head((const unsigned char *)chain_target);
        if (g_chain_head1) g_chain_tr1 = (xo_u64 (*)(xo_u64, xo_u64))frz_patch((unsigned char *)chain_target, g_chain_head1, (void *)chain_hook1);
    }
    if (g_chain_tr1 && !g_chain_tr2) {
        g_chain_head2 = hook_head((const unsigned char *)chain_target);
        if (g_chain_head2) g_chain_tr2 = (xo_u64 (*)(xo_u64, xo_u64))frz_patch((unsigned char *)chain_target, g_chain_head2, (void *)chain_hook2);
    }
    r = g_chain_tr2 ? call(4, 2) : 0;
    ok = g_chain_tr2 && g_chain_head2 == 14 && r == 101042 && g_chain_calls[0] == c0 + 1 && g_chain_calls[1] == c1 + 1
         && g_chain_calls[2] == c2 + 1;
    _snprintf_s(out, outlen, _TRUNCATE, "heads %d then %d; one call: result %llu, original %ld, first hook %ld, second hook %ld",
                g_chain_head1, g_chain_head2, r, g_chain_calls[0] - c0, g_chain_calls[1] - c1, g_chain_calls[2] - c2);
    return ok;
}

static void frz_log(const char *what, const char *why)
{
    char line[400];
    _snprintf_s(line, sizeof line, _TRUNCATE, "%s%s%s", what, why, what[strlen(what) - 1] == '(' ? ")" : "");
    dump_log(line);
}

static void frz_install(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleA(NULL);
    xo_frz_scan r;
    int head, ok;
    if (g_frz.state) return;
    g_frz.state = -1;
    __try {
        ok = exe && frz_scan(exe, &r, g_frz.why, sizeof g_frz.why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(g_frz.why, sizeof g_frz.why, _TRUNCATE, "the scan faulted");
    }
    if (!ok) {
        frz_log("freeze: not installed (", g_frz.why);
        return;
    }
    g_frz.wake = (xo_frz_wake_t)r.hit[1];
    g_frz.director = r.director;
    g_frz.head = r.head;
    g_frz.vtable = r.vtable;
    head = hook_head(r.hit[6]);
    g_frz.att = (xo_frz_att_t)frz_patch((unsigned char *)r.hit[6], head, (void *)frz_att_hook);
    if (!g_frz.att) {
        _snprintf_s(g_frz.why, sizeof g_frz.why, _TRUNCATE, "the attention test's start can't be moved (head %d)", head);
        frz_log("freeze: not installed (", g_frz.why);
        return;
    }
    head = hook_head(r.hit[0]);
    g_frz.orig = (xo_frz_run_t)frz_patch((unsigned char *)r.hit[0], head, (void *)frz_hook);
    if (!g_frz.orig) {
        _snprintf_s(g_frz.why, sizeof g_frz.why, _TRUNCATE, "the runner's start can't be moved (head %d)", head);
        frz_log("freeze: not installed (", g_frz.why);
        return;
    }
    _snprintf_s(g_frz.why, sizeof g_frz.why, _TRUNCATE,
                "hooked: runner +0x%llx, attention +0x%llx, director +0x%llx, contexts +0x%llx",
                (unsigned long long)(r.hit[0] - exe), (unsigned long long)(r.hit[6] - exe),
                (unsigned long long)((unsigned char *)r.director - exe), (unsigned long long)((unsigned char *)r.head - exe));
    g_frz.state = 1;
    frz_log("freeze: ", g_frz.why);
}

#define XO_GATE_TAILS 4
static const unsigned XO_GATE_TAIL_RVA[XO_GATE_TAILS] = {0x6cf2868, 0x6cf2870, 0x6cf2848, 0x6cf28c0};
static long g_gate_off, g_gate_moved, g_gate_open_logged;

XO_API int xo_frame_gate(long *off_frames, long *moved_frames)
{
    const unsigned char *exe = (const unsigned char *)GetModuleHandleA(NULL);
    static int in_x4 = -1;
    if (in_x4 < 0) {
        char path[MAX_PATH];
        DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
        in_x4 = n >= 6 && _stricmp(path + n - 6, "X4.exe") == 0;
    }
    if (!in_x4) return -1;
    frz_install();
    if (off_frames) *off_frames = g_gate_off;
    if (moved_frames) *moved_frames = g_gate_moved;
    if (g_frz.state != 1 || g_chain_state == -1) return -1;
    if (g_move_tid_now && GetCurrentThreadId() == g_move_tid_now) {
        if (!g_gate_open_logged) {
            char line[200];
            g_gate_open_logged = 1;
            _snprintf_s(line, sizeof line, _TRUNCATE,
                        "frame gate: open on thread %lu after %ld frames off the scripts' thread; the chains changed under %ld of them",
                        (unsigned long)g_move_tid_now, g_gate_off, g_gate_moved);
            dump_log(line);
        }
        return 1;
    }
    g_gate_off++;
    if (exe && g_chain_state == 1) {
        xo_cu64 a[XO_GATE_TAILS], b[XO_GATE_TAILS];
        LARGE_INTEGER f, t0, t1;
        int i, changed = 0;
        for (i = 0; i < XO_GATE_TAILS; i++) a[i] = *(volatile xo_cu64 *)(exe + XO_GATE_TAIL_RVA[i]);
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        do { YieldProcessor(); QueryPerformanceCounter(&t1); } while ((t1.QuadPart - t0.QuadPart) * 1000000 / (f.QuadPart ? f.QuadPart : 1) < 200);
        for (i = 0; i < XO_GATE_TAILS; i++) {
            b[i] = *(volatile xo_cu64 *)(exe + XO_GATE_TAIL_RVA[i]);
            if (a[i] != b[i]) changed = 1;
        }
        if (changed) g_gate_moved++;
    }
    if (off_frames) *off_frames = g_gate_off;
    if (moved_frames) *moved_frames = g_gate_moved;
    return 0;
}

XO_API int xo_freeze(unsigned long long id, int on)
{
    void *obj = NULL;
    owner_init();
    if (!g_own.ready || !id) return 0;
    frz_install();
    if (g_frz.state != 1) return 0;
    if (!g_frz_tid_lua) {
        g_frz_tid_lua = GetCurrentThreadId();
        frz_threads();
    }
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        obj = NULL;
    }
    if (!obj) return 0;
    if (!on) {
        frz_unlist(obj);
        return 1;
    }
    return frz_list(obj, id);
}

XO_API int xo_freeze_status(int *listed, int *held, int *woken, int *stale, const char **why)
{
    if (listed) *listed = (int)g_frz_count;
    if (held) *held = (int)g_frz_skips;
    if (woken) *woken = (int)g_frz_woken;
    if (stale) *stale = (int)g_frz_stale;
    if (why) *why = g_frz.why;
    return g_frz.state;
}

XO_API int xo_freeze_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m;
    xo_frz_scan r;
    char why[300];
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    ok = frz_scan(b, &r, why, sizeof why);
    if (!ok) {
        _snprintf_s(out, outlen, _TRUNCATE, "not found: %s", why);
        return 0;
    }
    _snprintf_s(out, outlen, _TRUNCATE,
                "runner +0x%llx head %d, wake +0x%llx, clear +0x%llx, director +0x%llx, move +0x%llx, contexts +0x%llx, "
                "vtable +0x%llx, attention +0x%llx head %d",
                (unsigned long long)(r.hit[0] - b), hook_head(r.hit[0]), (unsigned long long)(r.hit[1] - b),
                (unsigned long long)(r.hit[2] - b), (unsigned long long)((const unsigned char *)r.director - b),
                (unsigned long long)(r.hit[4] - b), (unsigned long long)((const unsigned char *)r.head - b),
                (unsigned long long)((const unsigned char *)r.vtable - b), (unsigned long long)(r.hit[6] - b),
                hook_head(r.hit[6]));
    return 1;
}

#pragma optimize("", off)
static volatile LONG g_frz_test_woken;
static void *volatile g_frz_test_wake_dir, *volatile g_frz_test_wake_ctx;
static void frz_test_run(unsigned char *frame, xo_u64 a, xo_u64 b, xo_u64 c)
{
    frame[0x40] = (unsigned char)(1 + (a & 0) + (b & 0) + (c & 0));
    frame[XO_FRAME_BLOCKED] = 0;
}
static void frz_test_wake(void *dir, void *ctx)
{
    g_frz_test_wake_dir = dir;
    g_frz_test_wake_ctx = ctx;
    InterlockedIncrement(&g_frz_test_woken);
}
static char frz_test_att(unsigned char *ctx, xo_u64 a, xo_u64 b, xo_u64 c)
{
    return (char)(1 + (ctx[0] & 0) + (a & 0) + (b & 0) + (c & 0));
}
#pragma optimize("", on)

XO_API int xo_freeze_selftest(char *out, int outlen)
{
    static unsigned char dir[0x300], ent[0x200], ctx[0x200], frame[0x80], vt[8];
    static void *dirp, *headp;
    void (*volatile run)(unsigned char *, xo_u64, xo_u64, xo_u64) = frz_test_run;
    char (*volatile att)(unsigned char *, xo_u64, xo_u64, xo_u64) = frz_test_att;
    int r1, r2, held, r3, woke, mask, head, a1, a2, a3, lvl;
    if (g_frz.state != 0 && g_frz.state != 2) {
        _snprintf_s(out, outlen, _TRUNCATE, "not run: the real hook is in (state %d)", g_frz.state);
        return 0;
    }
    if (g_frz.state == 0) {
        head = hook_head((const unsigned char *)frz_test_att);
        g_frz.att = (xo_frz_att_t)frz_patch((unsigned char *)frz_test_att, head, (void *)frz_att_hook);
        if (!g_frz.att) {
            _snprintf_s(out, outlen, _TRUNCATE, "the attention stand-in can't be hooked (head %d)", head);
            return 0;
        }
        head = hook_head((const unsigned char *)frz_test_run);
        g_frz.orig = (xo_frz_run_t)frz_patch((unsigned char *)frz_test_run, head, (void *)frz_hook);
        if (!g_frz.orig) {
            _snprintf_s(out, outlen, _TRUNCATE, "the stand-in can't be hooked (head %d)", head);
            return 0;
        }
        g_frz.state = 2;
    } else {
        head = -1;
    }
    dirp = dir;
    headp = ctx;
    *(void **)(dir + XO_DIR_ENT) = ent;
    *(void **)ctx = vt;
    *(void **)(ctx + XO_CTX_ENT) = ent;
    *(void **)(ctx + XO_CTX_NEXT) = NULL;
    *(unsigned int *)(ctx + XO_CTX_MASK) = 0;
    g_frz.director = &dirp;
    g_frz.head = &headp;
    g_frz.vtable = vt;
    g_frz.wake = frz_test_wake;
    *(int *)(ent + XO_ENT_ATT) = 5;
    *(int *)(ctx + XO_CTX_ATT) = 2;
    memset(frame, 0, sizeof frame);
    run(frame, 0, 0, 0);
    r1 = frame[0x40] == 1;
    a1 = att(ctx, 0, 0, 0) == 1;
    memset(frame, 0, sizeof frame);
    frz_list(ent, 0);
    held = g_frz_skips;
    run(frame, 0, 0, 0);
    r2 = frame[0x40] == 0 && frame[XO_FRAME_BLOCKED] == 1
         && *(unsigned long long *)(frame + XO_FRAME_TIMEOUT) == 0xBFF0000000000000ULL && g_frz_skips == held + 1;
    a2 = att(ctx, 0, 0, 0) == 0;
    woke = g_frz_test_woken;
    frz_unlist(ent);
    woke = g_frz_test_woken - woke;
    mask = *(unsigned int *)(ctx + XO_CTX_MASK);
    lvl = *(int *)(ctx + XO_CTX_ATT);
    memset(frame, 0, sizeof frame);
    run(frame, 0, 0, 0);
    r3 = frame[0x40] == 1 && woke == 1 && g_frz_test_wake_dir == dir && g_frz_test_wake_ctx == ctx && mask == XO_WAKE_CHILD;
    a3 = lvl == 5 && att(ctx, 0, 0, 0) == 1;
    _snprintf_s(out, outlen, _TRUNCATE,
                "head %d; unlisted runs %d, attention answers %d; listed held %d, attention held %d; dropped: woken %d "
                "(mask 0x%x), runs %d, its level the entity's and the attention test back %d",
                head, r1, a1, r2, a2, woke, mask, r3, a3);
    return r1 && r2 && r3 && a1 && a2 && a3;
}

#define XO_BD_RING 4096
#define XO_REAL_HEAD 15
#define XO_KILL_HEAD 16
#define XO_C_ID 0x08
#define XO_C_STATE 0x68
#define XO_C_PARENT 0x70
#define XO_C_REALIZED 0xd1
#define XO_CLS_SECTOR 0x58

static const char XO_REAL_PAT[] =
    "48 89 6C 24 20 41 56 48 83 EC 50 44 0F B6 F2 48 8B E9 38 91 D1 00 00 00 0F 84 ?? ?? ?? ?? 48 89 5C 24 60 88 91 D1 "
    "00 00 00 48 8B 89 A8 00 00 00";
static const char XO_KILL_PAT[] =
    "40 53 55 57 41 57 48 81 EC 88 00 00 00 48 8B 01 49 8B F9 49 8B D8 8B EA 4C 8B F9 FF 90 ?? ?? ?? ?? 84 C0";

typedef unsigned long long (*xo_real_t)(unsigned char *c, unsigned long long on);
typedef unsigned long long (*xo_kill_t)(unsigned char *c, unsigned long long method, unsigned char *killer,
                                        unsigned char *root, unsigned long long a5, unsigned long long a6,
                                        unsigned long long a7, unsigned long long a8, unsigned long long a9,
                                        unsigned long long a10);
typedef int (*xo_ownclass_t)(void *obj);

typedef struct {
    unsigned long long id, sector, killer;
    int cls, kind, state, method, depth;
    unsigned int seq;
} xo_bd_ev;

static struct {
    int state;
    char why[240];
    xo_real_t real;
    xo_kill_t kill;
    unsigned char *realat, *killat;
} g_bd;
static volatile LONG g_bd_armed, g_bd_busy, g_bd_dropped, g_bd_other, g_bd_seq, g_bd_recorded;
static volatile LONG g_bd_head, g_bd_tail;
static DWORD g_bd_thread;
static int g_bd_depth;
static xo_bd_ev g_bd_ring[XO_BD_RING];

static int bd_wanted(int cls)
{
    switch (cls) {
    case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e:
    case 0x62:
    case 0x55: case 0x40: case 0x46: case 0x53:
    case 0x29: case 0x1b: case 0x1c: case 0x1d: case 0x1e:
    case 0x3f:
    case 0x6e: case 0x15: case 0x12: case 0x14: case 0x13: case 0x11:
        return 1;
    default:
        return 0;
    }
}

static int bd_ownclass(unsigned char *c)
{
    void **vt = *(void ***)c;
    return ((xo_ownclass_t)vt[(g_own.classoff - 0x10) / 8])(c);
}

static unsigned long long bd_sector(unsigned char *c)
{
    int i;
    for (i = 0; c && i < 16; i++) {
        void **vt = *(void ***)c;
        if (((xo_isclass_t)vt[g_own.classoff / 8])(c, XO_CLS_SECTOR)) return *(unsigned long long *)(c + XO_C_ID);
        c = *(unsigned char **)(c + XO_C_PARENT);
    }
    return 0;
}

static void bd_record(unsigned char *c, int kind, int cls, int method, unsigned char *killer)
{
    xo_bd_ev *e;
    if (InterlockedCompareExchange(&g_bd_busy, 1, 0) != 0) {
        InterlockedIncrement(&g_bd_dropped);
        return;
    }
    if (g_bd_head - g_bd_tail >= XO_BD_RING) {
        InterlockedIncrement(&g_bd_dropped);
        InterlockedExchange(&g_bd_busy, 0);
        return;
    }
    e = &g_bd_ring[g_bd_head % XO_BD_RING];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->cls = cls;
    e->method = method;
    e->depth = g_bd_depth;
    e->seq = (unsigned int)InterlockedIncrement(&g_bd_seq);
    __try {
        e->id = *(unsigned long long *)(c + XO_C_ID);
        e->state = *(int *)(c + XO_C_STATE);
        if (kind == 1) e->sector = bd_sector(*(unsigned char **)(c + XO_C_PARENT));
        if (killer) e->killer = *(unsigned long long *)(killer + XO_C_ID);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    InterlockedIncrement(&g_bd_head);
    InterlockedIncrement(&g_bd_recorded);
    InterlockedExchange(&g_bd_busy, 0);
}

static unsigned long long bd_real_hook(unsigned char *c, unsigned long long on)
{
    unsigned long long r;
    if (g_bd_armed && c) {
        if (GetCurrentThreadId() != g_bd_thread) {
            InterlockedIncrement(&g_bd_other);
        } else {
            __try {
                if (c[XO_C_REALIZED] != (unsigned char)on) {
                    int cls = bd_ownclass(c);
                    if (bd_wanted(cls)) bd_record(c, (unsigned char)on ? 1 : 2, cls, 0, NULL);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }
    g_bd_depth++;
    r = g_bd.real(c, on);
    g_bd_depth--;
    return r;
}

static unsigned long long bd_kill_hook(unsigned char *c, unsigned long long method, unsigned char *killer,
                                       unsigned char *root, unsigned long long a5, unsigned long long a6,
                                       unsigned long long a7, unsigned long long a8, unsigned long long a9,
                                       unsigned long long a10)
{
    if (g_bd_armed && c && c == root) {
        if (GetCurrentThreadId() != g_bd_thread) {
            InterlockedIncrement(&g_bd_other);
        } else {
            __try {
                int cls = bd_ownclass(c);
                if (bd_wanted(cls)) bd_record(c, 3, cls, (int)(unsigned int)method, killer);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }
    return g_bd.kill(c, method, killer, root, a5, a6, a7, a8, a9, a10);
}

static int bd_scan(const unsigned char *base, const unsigned char **real, const unsigned char **kill, char *why, int len)
{
    int n1 = 0, n2 = 0;
    const unsigned char *r = pat_find(base, XO_REAL_PAT, &n1), *k = pat_find(base, XO_KILL_PAT, &n2);
    *real = r;
    *kill = k;
    if (!r || !k) {
        _snprintf_s(why, len, _TRUNCATE, "realize flag %d matches, Killed %d matches (want 1 each)", n1, n2);
        return 0;
    }
    if (r[0xa1] != 0xE8 || r + 0xa1 + 5 + rd32(r + 0xa2) != r || r[0x151] != 0xE8 || r + 0x151 + 5 + rd32(r + 0x152) != r) {
        _snprintf_s(why, len, _TRUNCATE, "the realize flag doesn't call itself at +0xa1 and +0x151");
        return 0;
    }
    if (k[0x1ad] != 0xE8 || k + 0x1ad + 5 + rd32(k + 0x1ae) != k) {
        _snprintf_s(why, len, _TRUNCATE, "Killed doesn't call itself at +0x1ad");
        return 0;
    }
    _snprintf_s(why, len, _TRUNCATE, "realize +0x%llx head %d, killed +0x%llx head %d",
                (unsigned long long)(r - base), XO_REAL_HEAD, (unsigned long long)(k - base), XO_KILL_HEAD);
    return 1;
}

static void bd_install(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleA(NULL);
    const unsigned char *r = NULL, *k = NULL;
    int ok;
    if (g_bd.state) return;
    g_bd.state = -1;
    owner_init();
    if (!g_own.ready) {
        _snprintf_s(g_bd.why, sizeof g_bd.why, _TRUNCATE, "the owner swap isn't ready (it gives the class getters)");
        frz_log("births: not installed (", g_bd.why);
        return;
    }
    __try {
        ok = exe && bd_scan(exe, &r, &k, g_bd.why, sizeof g_bd.why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(g_bd.why, sizeof g_bd.why, _TRUNCATE, "the scan faulted");
    }
    if (!ok) {
        frz_log("births: not installed (", g_bd.why);
        return;
    }
    g_bd.realat = (unsigned char *)r;
    g_bd.killat = (unsigned char *)k;
    g_bd.real = (xo_real_t)frz_patch(g_bd.realat, XO_REAL_HEAD, (void *)bd_real_hook);
    if (!g_bd.real) {
        _snprintf_s(g_bd.why, sizeof g_bd.why, _TRUNCATE, "the realize flag's start can't be patched");
        frz_log("births: not installed (", g_bd.why);
        return;
    }
    g_bd.kill = (xo_kill_t)frz_patch(g_bd.killat, XO_KILL_HEAD, (void *)bd_kill_hook);
    if (!g_bd.kill) {
        _snprintf_s(g_bd.why, sizeof g_bd.why, _TRUNCATE, "Killed's start can't be patched (births only)");
        frz_log("births: ", g_bd.why);
    }
    g_bd.state = 1;
    frz_log("births: installed (", g_bd.why);
}

XO_API int xo_births_arm(int on)
{
    LONG was = g_bd_armed;
    if (on < 0) return (int)was;
    if (on) {
        bd_install();
        if (g_bd.state != 1) return -1;
        g_bd_thread = GetCurrentThreadId();
    }
    InterlockedExchange(&g_bd_armed, on ? 1 : 0);
    return (int)was;
}

XO_API int xo_births_status(int *recorded, int *dropped, int *other, const char **why)
{
    if (recorded) *recorded = (int)g_bd_recorded;
    if (dropped) *dropped = (int)g_bd_dropped;
    if (other) *other = (int)g_bd_other;
    if (why) *why = g_bd.why;
    return g_bd.state;
}

XO_API int xo_births_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m, *r, *k;
    char why[240];
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    __try {
        ok = bd_scan(b, &r, &k, why, sizeof why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(why, sizeof why, _TRUNCATE, "the scan faulted");
    }
    _snprintf_s(out, outlen, _TRUNCATE, "%s%s", ok ? "" : "not found: ", why);
    FreeLibrary(m);
    return ok;
}

#define XO_OFH_HEAD 14
#define XO_OFH_MAX 8192
#define XO_OFH_GONE 0xFFFFFFFFFFFFFFFFULL
#define XO_OFH_EXPORT_JMP 0x5a
#define XO_OFH_PASS_MAX 10000

static const char XO_OFH_PAT[] =
    "48 8B C4 48 89 58 10 44 88 40 18 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 28 F1 FF FF 48 81 EC A0 0F 00 00 "
    "0F 29 70 B8 0F 29 78 A8 44 0F 29 40 98 0F B6 DA 4C 8B F9 8B 41 44 90 83 F8 03 0F 84 ?? ?? ?? ?? F6 05 ?? ?? ?? ?? "
    "08 0F 85";

typedef void (*xo_ofh_t)(unsigned char *c, unsigned long long force, unsigned long long a3, unsigned long long a4);
static int pat_at(const unsigned char *p, const char *text);
static unsigned char *tt_alloc_near(const unsigned char *at, SIZE_T size);

static struct {
    int state;
    char why[240];
    xo_ofh_t orig;
    unsigned char *at;
} g_ofh;
static volatile unsigned long long g_ofh_id[XO_OFH_MAX];
static void *volatile g_ofh_ptr[XO_OFH_MAX];
static volatile ULONGLONG g_ofh_pass[XO_OFH_MAX];
static volatile LONG g_ofh_count, g_ofh_used, g_ofh_skips, g_ofh_passed;

static unsigned int ofh_slot(unsigned long long id)
{
    id ^= id >> 33;
    id *= 0xff51afd7ed558ccdULL;
    id ^= id >> 33;
    return (unsigned int)id & (XO_OFH_MAX - 1);
}

static int ofh_find(unsigned long long id)
{
    unsigned int i = ofh_slot(id), n;
    for (n = 0; n < XO_OFH_MAX; n++, i = (i + 1) & (XO_OFH_MAX - 1)) {
        unsigned long long v = g_ofh_id[i];
        if (v == id) return (int)i;
        if (v == 0) return -1;
    }
    return -1;
}

#define XO_OFH_LIST 0x8f8
#define XO_OFH_LIST_CHECK 0xd9
#define XO_OFH_FAC_SITE 0x110
#define XO_OFH_FAC_CALL 0x11a
static const char XO_OFH_LIST_PAT[] = "4D 8D AF F8 08 00 00";
static const char XO_OFH_FAC_PAT[] =
    "48 8D 95 E0 0E 00 00 49 8B CF E8 ?? ?? ?? ?? F3 44 0F 10 05 ?? ?? ?? ?? 48 83 BD E0 0E 00 00 00 0F 84";
static const char XO_OFH_FACFN_PAT[] = "48 89 5C 24 08 57 48 83 EC 20 4C 8B 05";
typedef unsigned long long *(*xo_ofh_fac_t)(void *c, unsigned long long *out);
static xo_ofh_fac_t g_ofh_fac;
static void *volatile g_ofh_clearing;
static volatile LONG g_ofh_cleared, g_ofh_clearleft;
static int g_ofh_redirect;

static unsigned long long *ofh_fac(void *c, unsigned long long *out)
{
    if (c && c == g_ofh_clearing) {
        *out = 0;
        return out;
    }
    return g_ofh_fac(c, out);
}

static int ofh_has_own(unsigned char *c)
{
    int has = 0;
    __try {
        has = *(void **)(c + XO_OFH_LIST) != *(void **)(c + XO_OFH_LIST + 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        has = 0;
    }
    return has;
}

static void ofh_hook(unsigned char *c, unsigned long long force, unsigned long long a3, unsigned long long a4)
{
    if (g_ofh_count > 0 && c) {
        int held = 0, i = -1;
        __try {
            unsigned long long id = *(unsigned long long *)(c + XO_C_ID);
            i = id ? ofh_find(id) : -1;
            held = i >= 0 && g_ofh_ptr[i] == (void *)c;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            held = 0;
        }
        if (held && g_ofh_pass[i] && GetTickCount64() < g_ofh_pass[i]) {
            InterlockedIncrement(&g_ofh_passed);
            held = 0;
        }
        if (held) {
            if (g_ofh_redirect == 1 && !g_ofh_clearing && ofh_has_own(c)) {
                g_ofh_clearing = c;
                g_ofh.orig(c, 1, a3, a4);
                g_ofh_clearing = NULL;
                InterlockedIncrement(&g_ofh_cleared);
                if (ofh_has_own(c)) InterlockedIncrement(&g_ofh_clearleft);
                return;
            }
            InterlockedIncrement(&g_ofh_skips);
            return;
        }
    }
    g_ofh.orig(c, force, a3, a4);
}

static unsigned char *ofh_fac_target(const unsigned char *fn)
{
    const unsigned char *call = fn + XO_OFH_FAC_CALL, *target = NULL;
    __try {
        if (pat_at(fn + XO_OFH_LIST_CHECK, XO_OFH_LIST_PAT) && pat_at(fn + XO_OFH_FAC_SITE, XO_OFH_FAC_PAT) && call[0] == 0xE8) {
            target = call + 5 + rd32(call + 1);
            if (!pat_at(target, XO_OFH_FACFN_PAT)) target = NULL;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        target = NULL;
    }
    return (unsigned char *)target;
}

static int ofh_redirect(unsigned char *fn, char *why, int len)
{
    unsigned char *call = fn + XO_OFH_FAC_CALL, *target = ofh_fac_target(fn), *stub;
    xo_u64 dest;
    LONG rel;
    DWORD old;
    int ok = target != NULL;
    if (!ok) {
        _snprintf_s(why, len, _TRUNCATE, "the faction call at +0x%x doesn't match", XO_OFH_FAC_CALL);
        return 0;
    }
    stub = tt_alloc_near(call, 32);
    if (!stub) {
        _snprintf_s(why, len, _TRUNCATE, "no memory near the exe for the faction stub");
        return 0;
    }
    stub[0] = 0xFF; stub[1] = 0x25; memset(stub + 2, 0, 4);
    dest = (xo_u64)(ULONG_PTR)ofh_fac;
    memcpy(stub + 6, &dest, 8);
    FlushInstructionCache(GetCurrentProcess(), stub, 14);
    g_ofh_fac = (xo_ofh_fac_t)target;
    rel = (LONG)((LONG_PTR)stub - (LONG_PTR)(call + 5));
    if ((LONG_PTR)stub - (LONG_PTR)(call + 5) != (LONG_PTR)rel || !VirtualProtect(call + 1, 4, PAGE_EXECUTE_READWRITE, &old)) {
        _snprintf_s(why, len, _TRUNCATE, "the faction call can't be redirected");
        return 0;
    }
    if (((ULONG_PTR)(call + 1) & 3) == 0)
        InterlockedExchange((volatile LONG *)(call + 1), rel);
    else
        memcpy(call + 1, &rel, 4);
    VirtualProtect(call + 1, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return 1;
}

static int ofh_scan(const unsigned char *base, const unsigned char **hit, char *why, int len)
{
    int n = 0;
    const unsigned char *h = pat_find(base, XO_OFH_PAT, &n);
    const unsigned char *e = (const unsigned char *)GetProcAddress((HMODULE)base, "UpdateProductionTradeOffers");
    *hit = h;
    if (!h) {
        _snprintf_s(why, len, _TRUNCATE, "the offer update %d matches (want 1)", n);
        return 0;
    }
    if (!e || e[XO_OFH_EXPORT_JMP] != 0xE9 || e + XO_OFH_EXPORT_JMP + 5 + rd32(e + XO_OFH_EXPORT_JMP + 1) != h) {
        _snprintf_s(why, len, _TRUNCATE, "UpdateProductionTradeOffers doesn't jump to the offer update at +0x%x",
                    XO_OFH_EXPORT_JMP);
        return 0;
    }
    _snprintf_s(why, len, _TRUNCATE, "offer update +0x%llx head %d", (unsigned long long)(h - base), XO_OFH_HEAD);
    return 1;
}

static void ofh_install(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleA(NULL);
    const unsigned char *h = NULL;
    int ok;
    if (g_ofh.state) return;
    g_ofh.state = -1;
    __try {
        ok = exe && ofh_scan(exe, &h, g_ofh.why, sizeof g_ofh.why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(g_ofh.why, sizeof g_ofh.why, _TRUNCATE, "the scan faulted");
    }
    if (!ok) {
        frz_log("held offers: not installed (", g_ofh.why);
        return;
    }
    g_ofh.at = (unsigned char *)h;
    g_ofh.orig = (xo_ofh_t)frz_patch(g_ofh.at, XO_OFH_HEAD, (void *)ofh_hook);
    if (!g_ofh.orig) {
        _snprintf_s(g_ofh.why, sizeof g_ofh.why, _TRUNCATE, "the offer update's start can't be patched");
        frz_log("held offers: not installed (", g_ofh.why);
        return;
    }
    g_ofh.state = 1;
    {
        char rwhy[120];
        size_t n = strlen(g_ofh.why);
        rwhy[0] = 0;
        g_ofh_redirect = ofh_redirect(g_ofh.at, rwhy, sizeof rwhy) ? 1 : -1;
        _snprintf_s(g_ofh.why + n, sizeof g_ofh.why - n, _TRUNCATE, "; own offers cleared: %s",
                    g_ofh_redirect == 1 ? "yes" : rwhy);
    }
    frz_log("held offers: installed (", g_ofh.why);
}

XO_API int xo_offers_install(void)
{
    ofh_install();
    return g_ofh.state;
}

XO_API int xo_offers_clear(void)
{
    LONG was = g_ofh_count;
    int i;
    InterlockedExchange(&g_ofh_count, 0);
    for (i = 0; i < XO_OFH_MAX; i++) {
        g_ofh_id[i] = 0;
        g_ofh_ptr[i] = NULL;
        g_ofh_pass[i] = 0;
    }
    InterlockedExchange(&g_ofh_used, 0);
    return (int)was;
}

XO_API int xo_offers_hold(unsigned long long id, int on)
{
    void *obj = NULL;
    int i;
    ofh_install();
    if (g_ofh.state != 1) return 0;
    owner_init();
    if (!g_own.ready || !id || id == XO_OFH_GONE) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        obj = NULL;
    }
    i = ofh_find(id);
    if (!on) {
        if (i < 0) return 1;
        g_ofh_ptr[i] = NULL;
        g_ofh_pass[i] = 0;
        MemoryBarrier();
        g_ofh_id[i] = XO_OFH_GONE;
        InterlockedDecrement(&g_ofh_count);
        return 2;
    }
    if (!obj) return 0;
    if (i >= 0) {
        if (g_ofh_ptr[i] == obj) return 1;
        g_ofh_ptr[i] = obj;
        return 2;
    }
    if (g_ofh_count >= XO_OFH_MAX / 2 - 1) return 0;
    if (g_ofh_used >= XO_OFH_MAX * 3 / 4) {
        static unsigned long long ids[XO_OFH_MAX / 2];
        static void *ptrs[XO_OFH_MAX / 2];
        static ULONGLONG pass[XO_OFH_MAX / 2];
        int n = 0, k;
        for (k = 0; k < XO_OFH_MAX; k++) {
            if (g_ofh_id[k] && g_ofh_id[k] != XO_OFH_GONE && n < XO_OFH_MAX / 2) {
                ids[n] = g_ofh_id[k];
                pass[n] = g_ofh_pass[k];
                ptrs[n++] = g_ofh_ptr[k];
            }
        }
        xo_offers_clear();
        for (k = 0; k < n; k++) {
            unsigned int s = ofh_slot(ids[k]);
            while (g_ofh_id[s]) s = (s + 1) & (XO_OFH_MAX - 1);
            g_ofh_ptr[s] = ptrs[k];
            g_ofh_pass[s] = pass[k];
            MemoryBarrier();
            g_ofh_id[s] = ids[k];
            InterlockedIncrement(&g_ofh_used);
            InterlockedIncrement(&g_ofh_count);
        }
    }
    {
        unsigned int s = ofh_slot(id);
        while (g_ofh_id[s] && g_ofh_id[s] != XO_OFH_GONE) s = (s + 1) & (XO_OFH_MAX - 1);
        if (!g_ofh_id[s]) InterlockedIncrement(&g_ofh_used);
        g_ofh_ptr[s] = obj;
        g_ofh_pass[s] = 0;
        MemoryBarrier();
        g_ofh_id[s] = id;
        InterlockedIncrement(&g_ofh_count);
    }
    return 2;
}

XO_API int xo_offers_pass(unsigned long long id, int ms)
{
    int i;
    if (g_ofh.state != 1 || !id || id == XO_OFH_GONE) return 0;
    i = ofh_find(id);
    if (i < 0) return 0;
    if (ms <= 0) {
        if (!g_ofh_pass[i]) return 1;
        g_ofh_pass[i] = 0;
        return 2;
    }
    if (ms > XO_OFH_PASS_MAX) ms = XO_OFH_PASS_MAX;
    g_ofh_pass[i] = GetTickCount64() + (ULONGLONG)ms;
    return 2;
}

XO_API int xo_offers_passed(void)
{
    return (int)g_ofh_passed;
}

XO_API int xo_offers_cleared(int *left)
{
    if (left) *left = (int)g_ofh_clearleft;
    return (int)g_ofh_cleared;
}

XO_API int xo_offers_status(int *listed, int *skipped, const char **why)
{
    if (listed) *listed = (int)g_ofh_count;
    if (skipped) *skipped = (int)g_ofh_skips;
    if (why) *why = g_ofh.why;
    return g_ofh.state;
}

XO_API int xo_offers_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m, *h = NULL;
    char why[240];
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    __try {
        ok = ofh_scan(b, &h, why, sizeof why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(why, sizeof why, _TRUNCATE, "the scan faulted");
    }
    if (ok) {
        const unsigned char *t = ofh_fac_target(h);
        size_t n = strlen(why);
        if (t) _snprintf_s(why + n, sizeof why - n, _TRUNCATE, "; faction call -> +0x%llx", (unsigned long long)(t - b));
        else {
            _snprintf_s(why + n, sizeof why - n, _TRUNCATE, "; the faction call at +0x%x doesn't match", XO_OFH_FAC_CALL);
            ok = 0;
        }
    }
    _snprintf_s(out, outlen, _TRUNCATE, "%s%s", ok ? "" : "not found: ", why);
    FreeLibrary(m);
    return ok;
}

static int push_error(lua_State *L)
{
    char msg[300];
    char text[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, g_error, 0, text, sizeof text, NULL);
    {
        size_t n = strlen(text);
        while (n && (text[n - 1] == '\r' || text[n - 1] == '\n' || text[n - 1] == ' ')) text[--n] = 0;
    }
    _snprintf_s(msg, sizeof msg, _TRUNCATE, "%lu %s", (unsigned long)g_error, text);
    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

static int l_open(lua_State *L)
{
    int slot = xo_open(luaL_checklstring(L, 1, NULL));
    if (slot < 0) return push_error(L);
    lua_pushinteger(L, slot);
    return 1;
}

static int l_read(lua_State *L)
{
    char *buf = NULL;
    int n = xo_read_alloc((int)luaL_checkinteger(L, 1), &buf);
    if (n < 0) return push_error(L);
    if (n == 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, buf, (size_t)n);
    xo_free(buf);
    return 1;
}

static int l_write(lua_State *L)
{
    size_t len = 0;
    int slot = (int)luaL_checkinteger(L, 1);
    const char *s = luaL_checklstring(L, 2, &len);
    if (len > 0x7fffffff) {
        g_error = ERROR_BUFFER_OVERFLOW;
        return push_error(L);
    }
    if (xo_write(slot, s, (int)len) < 0) return push_error(L);
    lua_pushboolean(L, 1);
    return 1;
}

static int l_close(lua_State *L)
{
    xo_close((int)luaL_checkinteger(L, 1));
    return 0;
}

static int l_pending(lua_State *L)
{
    int n = xo_pending((int)luaL_checkinteger(L, 1));
    if (n < 0) return push_error(L);
    lua_pushinteger(L, n);
    return 1;
}

static int l_queued(lua_State *L)
{
    lua_pushinteger(L, xo_queued((int)luaL_checkinteger(L, 1)));
    return 1;
}

static int l_write_limit(lua_State *L)
{
    lua_pushinteger(L, xo_write_limit(lua_gettop(L) >= 1 ? (int)luaL_checkinteger(L, 1) : -1));
    return 1;
}

static int l_version(lua_State *L)
{
    lua_pushinteger(L, XO_VERSION);
    return 1;
}

static int l_cmdline(lua_State *L)
{
    lua_pushstring(L, xo_command_line());
    return 1;
}

static int l_owner_status(lua_State *L)
{
    const char *why = "";
    lua_pushboolean(L, xo_owner_status(&why));
    lua_pushstring(L, why);
    return 2;
}

static int l_owner_begin(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    int kind = (int)luaL_checkinteger(L, 2);
    lua_pushboolean(L, id > 0 && xo_owner_begin((unsigned long long)id, kind));
    return 1;
}

static int l_owner_end(lua_State *L)
{
    lua_pushboolean(L, xo_owner_end());
    return 1;
}

static int l_faction_illegal(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    const char *w = luaL_checklstring(L, 2, NULL);
    int illegal = (int)luaL_checkinteger(L, 3);
    lua_pushinteger(L, id > 0 ? xo_faction_illegal((unsigned long long)id, w, illegal != 0) : 0);
    return 1;
}

static int l_illegal_status(lua_State *L)
{
    const char *why = "";
    lua_pushboolean(L, xo_illegal_status(&why));
    lua_pushstring(L, why);
    return 2;
}

static int l_setpos_state(lua_State *L)
{
    int faults = 0;
    lua_pushboolean(L, xo_setpos_state(&faults));
    lua_pushinteger(L, faults);
    return 2;
}

static int l_set_sector_pos(lua_State *L)
{
    double id = luaL_checknumber(L, 1), sec = luaL_checknumber(L, 2);
    lua_pushboolean(L, id > 0 && sec > 0 && xo_set_sector_pos((unsigned long long)id, (unsigned long long)sec,
        (float)luaL_checknumber(L, 3), (float)luaL_checknumber(L, 4), (float)luaL_checknumber(L, 5),
        (float)luaL_checknumber(L, 6), (float)luaL_checknumber(L, 7), (float)luaL_checknumber(L, 8)));
    return 1;
}

static int l_beat(lua_State *L)
{
    (void)L;
    xo_beat();
    return 0;
}

static int l_clock(lua_State *L)
{
    lua_pushnumber(L, xo_clock());
    return 1;
}

static int l_dump_now(lua_State *L)
{
    lua_pushboolean(L, xo_dump_now(luaL_checklstring(L, 1, NULL)));
    return 1;
}

static int l_dump_dir(lua_State *L)
{
    lua_pushstring(L, g_dumpdir);
    return 1;
}

static int l_replaying(lua_State *L)
{
    lua_pushboolean(L, replay_on());
    return 1;
}

static int l_watch_owner(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    lua_pushboolean(L, id > 0 && xo_watch_owner((unsigned long long)id));
    return 1;
}

static int l_dock_allow(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    int on = (int)luaL_checknumber(L, 2) != 0;
    lua_pushboolean(L, id > 0 && xo_dock_allow((unsigned long long)id, on));
    return 1;
}
static int l_dock_status(lua_State *L)
{
    int asked = 0, granted = 0, st = xo_dock_status(&asked, &granted);
    lua_pushinteger(L, st);
    lua_pushinteger(L, asked);
    lua_pushinteger(L, granted);
    return 3;
}
static int l_set_idcode(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    const char *code = luaL_checklstring(L, 2, NULL);
    lua_pushboolean(L, id > 0 && xo_set_idcode((unsigned long long)id, code));
    return 1;
}

#pragma comment(lib, "user32.lib")
#define XO_KEYS_MAX 16
static volatile LONG xo_keys_n;
static int xo_keys_code[XO_KEYS_MAX];
static volatile LONG xo_keys_swallowed;
static volatile LONG xo_keys_hooked;
static HANDLE xo_keys_thread_h;

static int xo_keys_match(int dik, int shift, int ctrl)
{
    LONG i, n = xo_keys_n;
    for (i = 0; i < n && i < XO_KEYS_MAX; i++) {
        int c = xo_keys_code[i];
        if ((c & 0xFF) == dik && ((c & 256) != 0) == (shift != 0) && ((c & 512) != 0) == (ctrl != 0)) return 1;
    }
    return 0;
}

static LRESULT CALLBACK xo_keys_proc(int code, WPARAM w, LPARAM l)
{
    if (code == HC_ACTION && xo_keys_n > 0) {
        const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)l;
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        if (pid == GetCurrentProcessId()) {
            int dik = (int)(k->scanCode & 0x7F) | ((k->flags & LLKHF_EXTENDED) ? 0x80 : 0);
            int shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0, ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            if (xo_keys_match(dik, shift, ctrl)) {
                if (w == WM_KEYDOWN || w == WM_SYSKEYDOWN) InterlockedIncrement(&xo_keys_swallowed);
                return 1;
            }
        }
    }
    return CallNextHookEx(NULL, code, w, l);
}

static DWORD WINAPI xo_keys_thread(LPVOID p)
{
    MSG m;
    HHOOK h;
    (void)p;
    h = SetWindowsHookExW(WH_KEYBOARD_LL, xo_keys_proc, g_self, 0);
    InterlockedExchange(&xo_keys_hooked, h ? 1 : -1);
    if (!h) return 0;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    UnhookWindowsHookEx(h);
    return 0;
}

static int l_keys_block(lua_State *L)
{
    const char *s = luaL_checklstring(L, 1, NULL);
    int n = 0;
    while (*s && n < XO_KEYS_MAX) {
        char *end;
        long v = strtol(s, &end, 10);
        if (end == s) { s++; continue; }
        if (v > 0 && v < 1024) xo_keys_code[n++] = (int)v;
        s = end;
    }
    InterlockedExchange(&xo_keys_n, n);
    if (n > 0 && !xo_keys_thread_h) xo_keys_thread_h = CreateThread(NULL, 0, xo_keys_thread, NULL, 0, NULL);
    lua_pushinteger(L, n);
    lua_pushinteger(L, xo_keys_hooked);
    return 2;
}

static int l_keys_status(lua_State *L)
{
    lua_pushinteger(L, xo_keys_n);
    lua_pushinteger(L, xo_keys_swallowed);
    lua_pushinteger(L, xo_keys_hooked);
    return 3;
}

static int l_keys_selftest(lua_State *L)
{
    int bad = 0;
    LONG was = xo_keys_n;
    int keep[XO_KEYS_MAX];
    memcpy(keep, xo_keys_code, sizeof keep);
    xo_keys_code[0] = 0x3F; xo_keys_code[1] = 0x43 + 512;
    InterlockedExchange(&xo_keys_n, 2);
    if (!xo_keys_match(0x3F, 0, 0)) bad++;
    if (xo_keys_match(0x3F, 1, 0)) bad++;
    if (xo_keys_match(0x43, 0, 0)) bad++;
    if (!xo_keys_match(0x43, 0, 1)) bad++;
    if (xo_keys_match(0x40, 0, 0)) bad++;
    memcpy(xo_keys_code, keep, sizeof keep);
    InterlockedExchange(&xo_keys_n, was);
    lua_pushinteger(L, bad);
    return 1;
}

static void xo_fault_setpos(unsigned long long id, unsigned long long sector, xo_posrot p)
{
    volatile int *z = (volatile int *)(ULONG_PTR)(id - id);
    (void)sector; (void)p;
    *z = 1;
}

static int l_guards_selftest(lua_State *L)
{
    void *keep[XO_DOCK_MAX];
    unsigned int keepNext = g_dock_next, keepEv = g_dock_evicted;
    LONG keepFaults = g_setpos_faults, keepOff = g_setpos_off;
    int i, n = 0, dbad = 0, fbad = 0, r1, r2, r3, r4, f3, off3;
    unsigned int ev;
    char det[200];
    xo_posrot p;
    memset(&p, 0, sizeof p);
    for (i = 0; i < XO_DOCK_MAX; i++) keep[i] = g_dock_ships[i];
    dock_clear();
    g_dock_next = 0; g_dock_evicted = 0;
    for (i = 1; i <= XO_DOCK_MAX + 2; i++) dock_list_put((void *)(ULONG_PTR)(0x1000 * i), 1);
    for (i = 0; i < XO_DOCK_MAX; i++) {
        if (g_dock_ships[i] == (void *)(ULONG_PTR)0x1000 || g_dock_ships[i] == (void *)(ULONG_PTR)0x2000) dbad++;
        if (g_dock_ships[i] == (void *)(ULONG_PTR)(0x1000 * (XO_DOCK_MAX + 2))) n++;
    }
    ev = g_dock_evicted;
    if (n != 1 || ev != 2) dbad++;
    dock_list_put((void *)(ULONG_PTR)(0x1000 * 10), 0);
    n = 0;
    for (i = 0; i < XO_DOCK_MAX; i++) if (!g_dock_ships[i]) n++;
    if (n != 1) dbad++;
    dock_clear();
    for (i = 0; i < XO_DOCK_MAX; i++) if (g_dock_ships[i]) { dbad++; break; }
    for (i = 0; i < XO_DOCK_MAX; i++) g_dock_ships[i] = keep[i];
    g_dock_next = keepNext; g_dock_evicted = keepEv;
    InterlockedExchange(&g_setpos_faults, 0);
    InterlockedExchange(&g_setpos_off, 0);
    r1 = setpos_guarded(xo_fault_setpos, 1, 1, p);
    r2 = setpos_guarded(xo_fault_setpos, 1, 1, p);
    r3 = setpos_guarded(xo_fault_setpos, 1, 1, p);
    f3 = (int)g_setpos_faults; off3 = (int)g_setpos_off;
    r4 = setpos_guarded(xo_fault_setpos, 1, 1, p);
    if (r1 || r2 || r3 || r4 || f3 != 3 || off3 != 1 || g_setpos_faults != 3) fbad++;
    InterlockedExchange(&g_setpos_faults, keepFaults);
    InterlockedExchange(&g_setpos_off, keepOff);
    _snprintf(det, sizeof det, "dock evicted %u, faults after 3 calls %d, off %d, fourth call ran %d", ev, f3, off3, r4);
    det[sizeof det - 1] = 0;
    lua_pushinteger(L, dbad);
    lua_pushinteger(L, fbad);
    lua_pushstring(L, det);
    return 3;
}

static int l_kill_by(lua_State *L)
{
    double id = luaL_checknumber(L, 1), killer = luaL_checknumber(L, 2), method = luaL_checknumber(L, 3);
    lua_pushinteger(L, id > 0 ? xo_kill_by((unsigned long long)id, killer > 0 ? (unsigned long long)killer : 0, (int)method) : 0);
    return 1;
}

static int l_chain_check(lua_State *L)
{
    char text[1024];
    long long n = 0;
    int us = 0, r = xo_chain_check(text, sizeof text, &n, &us);
    lua_pushinteger(L, r);
    lua_pushstring(L, text);
    lua_pushnumber(L, (double)n);
    lua_pushinteger(L, us);
    return 4;
}

static int l_frame_gate(lua_State *L)
{
    long off = 0, moved = 0;
    int r = xo_frame_gate(&off, &moved);
    lua_pushinteger(L, r);
    lua_pushinteger(L, off);
    lua_pushinteger(L, moved);
    return 3;
}

static int l_save_guard(lua_State *L)
{
    long s = 0, l = 0, t = 0;
    const char *text = "";
    int r = xo_save_guard(&s, &l, &t, &text);
    lua_pushinteger(L, r);
    lua_pushinteger(L, s);
    lua_pushinteger(L, l);
    lua_pushinteger(L, t);
    lua_pushstring(L, text ? text : "");
    return 5;
}

static int l_save_guard_mark(lua_State *L)
{
    int n;
    if (lua_type(L, 1) == XO_LUA_TSTRING) n = xo_save_guard_mark(lua_tolstring(L, 1, NULL));
    else n = (int)g_svg_marked;
    lua_pushinteger(L, n);
    return 1;
}

static int l_chain_selftest(lua_State *L)
{
    char text[300];
    lua_pushboolean(L, xo_chain_selftest(text, sizeof text));
    lua_pushstring(L, text);
    return 2;
}

static int l_saves(lua_State *L)
{
    lua_pushinteger(L, xo_save_count());
    lua_pushinteger(L, xo_save_cycles());
    lua_pushinteger(L, xo_save_hooked());
    return 3;
}

static int l_orders_hook(lua_State *L)
{
    const char *why = "";
    int n;
    xo_orders_install();
    ord_install_lua(L, 1, XO_ORD_EXPORTS, ord_lua_hook_15);
    ord_install_lua(L, 2, XO_ORD_EXPORTS + 1, ord_lua_hook_16);
    n = xo_orders_status(NULL, NULL, NULL, &why);
    lua_pushinteger(L, n);
    lua_pushinteger(L, XO_ORD_SELFTEST);
    lua_pushstring(L, why);
    return 3;
}

static int l_orders_watch(lua_State *L)
{
    int t = lua_type(L, 1), on = -1;
    if (t == XO_LUA_TBOOLEAN) on = lua_toboolean(L, 1);
    else if (t == XO_LUA_TNUMBER) on = lua_tonumber(L, 1) != 0;
    lua_pushboolean(L, xo_orders_watch(on));
    return 1;
}

static void set_num(lua_State *L, const char *k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); }
static void set_bool(lua_State *L, const char *k, int v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); }
static void set_str(lua_State *L, const char *k, const char *v) { lua_pushstring(L, v); lua_setfield(L, -2, k); }

static int l_orders_take(lua_State *L)
{
    static LONG seen_dropped;
    static const char *vtypes[] = {"none", "nil", "boolean", "number", "number", "string", "id", "position", "other"};
    LONG d = g_ord_dropped;
    int n = 0;
    if (InterlockedCompareExchange(&g_ord_busy, 1, 0) != 0) {
        lua_createtable(L, 0, 0);
        lua_pushinteger(L, 0);
        return 2;
    }
    lua_createtable(L, (int)(g_ord_head - g_ord_tail), 0);
    while (g_ord_tail < g_ord_head) {
        const xo_ord_ev *e = &g_ord_ring[g_ord_tail % XO_ORD_RING];
        const xo_ord_def *def = &XO_ORD_DEFS[e->fn];
        int i;
        lua_createtable(L, 0, 12);
        lua_pushinteger(L, (lua_Integer)e->seq);
        lua_setfield(L, -2, "seq");
        set_str(L, "fn", def->name);
        set_num(L, "id", (double)e->id);
        set_bool(L, "ok", e->ok);
        set_num(L, "result", (double)e->result);
        set_num(L, "time", e->time);
        for (i = 0; i < e->nv; i++) {
            const char *k = def->names[i];
            if (!k) continue;
            switch (e->vt[i]) {
            case XO_V_BOOL: set_bool(L, k, e->vu[i] != 0); break;
            case XO_V_INT: case XO_V_ID: case XO_V_POS: set_num(L, k, (double)e->vu[i]); break;
            case XO_V_NUM: set_num(L, k, e->vn[i]); break;
            case XO_V_STR: set_str(L, k, e->vs[i]); break;
            default: break;
            }
            if (e->vt[i] == XO_V_POS) {
                set_num(L, "x", e->pos[0]);
                set_num(L, "y", e->pos[1]);
                set_num(L, "z", e->pos[2]);
            }
            if (def->kinds[i] == 'L' && strcmp(k, "value") == 0) set_str(L, "vtype", vtypes[e->vt[i]]);
        }
        lua_rawseti(L, -2, ++n);
        InterlockedIncrement(&g_ord_tail);
    }
    InterlockedExchange(&g_ord_busy, 0);
    lua_pushinteger(L, (lua_Integer)(d - seen_dropped));
    seen_dropped = d;
    return 2;
}

static int l_orders_status(lua_State *L)
{
    int rec = 0, dr = 0, chk = 0;
    const char *why = "";
    int n = xo_orders_status(&rec, &dr, &chk, &why);
    lua_pushinteger(L, n);
    lua_pushinteger(L, rec);
    lua_pushinteger(L, dr);
    lua_pushinteger(L, chk);
    lua_pushboolean(L, g_ord_watch != 0);
    lua_pushstring(L, why);
    return 6;
}

static int l_orders_selftest(lua_State *L)
{
    char text[300];
    int ok = xo_orders_selftest(text, sizeof text);
    lua_pushboolean(L, ok);
    lua_pushstring(L, text);
    return 2;
}

static int l_freeze(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    int on = (int)luaL_checknumber(L, 2) != 0;
    lua_pushboolean(L, id > 0 && xo_freeze((unsigned long long)id, on));
    return 1;
}
static int l_freeze_status(lua_State *L)
{
    int listed = 0, held = 0, woken = 0, stale = 0;
    const char *why = "";
    int st = xo_freeze_status(&listed, &held, &woken, &stale, &why);
    lua_pushinteger(L, st);
    lua_pushinteger(L, listed);
    lua_pushinteger(L, held);
    lua_pushinteger(L, woken);
    lua_pushinteger(L, stale);
    lua_pushstring(L, why);
    return 6;
}
static int l_freeze_selftest(lua_State *L)
{
    char text[300];
    int ok = xo_freeze_selftest(text, sizeof text);
    lua_pushboolean(L, ok);
    lua_pushstring(L, text);
    return 2;
}

static int l_births_arm(lua_State *L)
{
    lua_pushinteger(L, xo_births_arm((int)luaL_checknumber(L, 1)));
    return 1;
}
static int l_births_take(lua_State *L)
{
    static LONG seen_dropped, seen_other;
    static const char *kinds[] = {"none", "born", "gone", "killed"};
    LONG d = g_bd_dropped, o = g_bd_other;
    int n = 0;
    if (InterlockedCompareExchange(&g_bd_busy, 1, 0) != 0) {
        lua_createtable(L, 0, 0);
        lua_pushinteger(L, 0);
        lua_pushinteger(L, 0);
        return 3;
    }
    lua_createtable(L, (int)(g_bd_head - g_bd_tail), 0);
    while (g_bd_tail < g_bd_head) {
        const xo_bd_ev *e = &g_bd_ring[g_bd_tail % XO_BD_RING];
        lua_createtable(L, 0, 9);
        lua_pushinteger(L, (lua_Integer)e->seq);
        lua_setfield(L, -2, "seq");
        set_str(L, "kind", kinds[e->kind & 3]);
        set_num(L, "id", (double)e->id);
        set_num(L, "cls", e->cls);
        set_num(L, "state", e->state);
        set_num(L, "depth", e->depth);
        set_num(L, "sector", (double)e->sector);
        set_num(L, "method", e->method);
        set_num(L, "killer", (double)e->killer);
        lua_rawseti(L, -2, ++n);
        InterlockedIncrement(&g_bd_tail);
    }
    InterlockedExchange(&g_bd_busy, 0);
    lua_pushinteger(L, (lua_Integer)(d - seen_dropped));
    lua_pushinteger(L, (lua_Integer)(o - seen_other));
    seen_dropped = d;
    seen_other = o;
    return 3;
}
static int l_births_status(lua_State *L)
{
    int rec = 0, dr = 0, ot = 0;
    const char *why = "";
    int st = xo_births_status(&rec, &dr, &ot, &why);
    lua_pushinteger(L, st);
    lua_pushinteger(L, rec);
    lua_pushinteger(L, dr);
    lua_pushinteger(L, ot);
    lua_pushstring(L, why);
    return 5;
}

static int l_offers_install(lua_State *L)
{
    lua_pushinteger(L, xo_offers_install());
    return 1;
}

#define XO_ND_MAX 4096
#define XO_ND_GONE 0xFFFFFFFFFFFFFFFFULL
#define XO_ND_APPLY_HEAD 17
#define XO_ND_AREA_HEAD 15
#define XO_ND_ATT_HEAD 15
#define XO_ND_BULLET_DS 0x2e0
#define XO_ND_BULLET_ADS 0x320
#define XO_ND_DS_BACK 0x08
#define XO_ND_BULLET_WEAPON 0x2a0
#define XO_ND_MISSILE_LAUNCHER 0x410
#define XO_ND_EXPL_DS 0x5b0
#define XO_ND_AREA_SRC 0x120
#define XO_ND_AREA_SRC_AT 0x62c
#define XO_CLS_OBJECT 0x49
#define XO_CLS_BULLET 0x0b
#define XO_CLS_MISSILE 0x42

static const char XO_ND_APPLY_PAT[] =
    "48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 41 56 48 81 EC A0 00 00 00 48 8B B4 24 D8 00 00 00 48 8B FA "
    "4C 8B B4 24 D0 00 00 00 48 8B D9 0F 29 70 E8 0F 28 F2 44 0F 29 50 A8 44 0F 28 D3";
static const char XO_ND_BAPPLY1_PAT[] = "49 8D 94 24 E0 02 00 00 48 8B CB E8 ?? ?? ?? ?? EB";
static const char XO_ND_BAPPLY2_PAT[] = "49 8D 94 24 E0 02 00 00 48 8B CB E8 ?? ?? ?? ?? 48 3B FE";
static const char XO_ND_BINIT_PAT[] =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 30 65 48 8B 04 25 58 00 00 00 48 8B F1 "
    "41 BE 10 00 00 00 0F 29 74 24 20 48 89 89 E8 02 00 00";
static const char XO_ND_BINIT2_PAT[] = "48 89 B6 28 03 00 00";
static const char XO_ND_BWEAPON_PAT[] =
    "49 8B BC 24 A0 02 00 00 48 85 FF 74 ?? 0F 1F 44 00 00 48 8B 07 BA 49 00 00 00 48 8B CF FF 90 ?? ?? ?? ?? 84 C0 "
    "75 ?? 48 8B 7F 70";
static const char XO_ND_MLAUNCH_PAT[] =
    "49 8B 9C 24 10 04 00 00 48 85 DB 74 ?? 66 90 48 8B 03 BA 49 00 00 00 48 8B CB FF 90 ?? ?? ?? ?? 84 C0 75 ?? "
    "48 8B 5B 70";
static const char XO_ND_EXPL_PAT[] = "4D 89 BE B8 05 00 00 48 8D 1D ?? ?? ?? ?? 49 89 9E B0 05 00 00";
static const char XO_ND_AREA_PAT[] =
    "48 8B C4 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 58 FD FF FF 48 81 EC 68 03 00 00 0F 29 70 A8 0F 29 78 98 "
    "44 0F 29 40 88 4C 8B E2 4C 8B F9 65 48 8B 04 25 58 00 00 00";
static const char XO_ND_THUNK_PAT[] = "48 3B D1 75 08 49 8B D1 E9 ?? ?? ?? ?? C3";
static const char XO_ND_AREASRC_PAT[] = "4D 8B B7 20 01 00 00 41 80 BF 28 01 00 00 00 74 ?? 48 8D 55 ?? E8";
static const char XO_ND_ATT_PAT[] =
    "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 89 54 24 10 57 41 54 41 55 41 56 41 57 48 81 EC 80 00 00 00 "
    "0F 29 74 24 70 4D 8B F1 49 8B F0";

typedef void (*xo_nd_apply_t)(unsigned char *target, unsigned char *src, float factor, double time,
                              unsigned char *out1, unsigned char *out2);
typedef void *(*xo_nd_area_t)(unsigned char *sensor, unsigned long long *targetid);
typedef void (*xo_nd_att_t)(unsigned char *target, unsigned long long method, unsigned char *attacker,
                            unsigned char *weapon, double time);

static struct {
    int state;
    int area, att;
    char why[240];
    xo_nd_apply_t apply;
    xo_nd_area_t area_fn;
    xo_nd_att_t att_fn;
    void *expl_vt;
} g_nd;
static volatile unsigned long long g_nd_tab[2][XO_ND_MAX];
static volatile LONG g_nd_cur;
static volatile LONG g_nd_count, g_nd_used, g_nd_dropped, g_nd_area_dropped, g_nd_att_dropped, g_nd_other;
static volatile LONG g_nd_att_posted;
static volatile LONG g_nd_att_on = 1;
static DWORD g_nd_thread;

static unsigned int nd_slot(unsigned long long id)
{
    id ^= id >> 33;
    id *= 0xff51afd7ed558ccdULL;
    id ^= id >> 33;
    return (unsigned int)id & (XO_ND_MAX - 1);
}

static int nd_find_in(volatile unsigned long long *t, unsigned long long id)
{
    unsigned int i = nd_slot(id), n;
    for (n = 0; n < XO_ND_MAX; n++, i = (i + 1) & (XO_ND_MAX - 1)) {
        unsigned long long v = t[i];
        if (v == id) return (int)i;
        if (v == 0) return -1;
    }
    return -1;
}

static int nd_find(unsigned long long id)
{
    return nd_find_in(g_nd_tab[g_nd_cur & 1], id);
}

static int nd_put(volatile unsigned long long *t, unsigned long long id)
{
    unsigned int s = nd_slot(id);
    int fresh;
    while (t[s] && t[s] != XO_ND_GONE) s = (s + 1) & (XO_ND_MAX - 1);
    fresh = t[s] == 0;
    MemoryBarrier();
    t[s] = id;
    return fresh;
}

static void nd_compact(void)
{
    LONG cur = g_nd_cur & 1, nxt = cur ^ 1, used = 0;
    volatile unsigned long long *from = g_nd_tab[cur], *to = g_nd_tab[nxt];
    int i;
    for (i = 0; i < XO_ND_MAX; i++) to[i] = 0;
    for (i = 0; i < XO_ND_MAX; i++)
        if (from[i] && from[i] != XO_ND_GONE) used += nd_put(to, from[i]);
    MemoryBarrier();
    InterlockedExchange(&g_nd_cur, nxt);
    InterlockedExchange(&g_nd_used, used);
}

static int nd_ownclass(unsigned char *c)
{
    void **vt = *(void ***)c;
    return ((xo_ownclass_t)vt[(g_own.classoff - 0x10) / 8])(c);
}

static int nd_isa(unsigned char *c, int cls)
{
    void **vt = *(void ***)c;
    return ((xo_isclass_t)vt[g_own.classoff / 8])(c, cls) != 0;
}

static int nd_chain_listed(unsigned char *c)
{
    int i;
    for (i = 0; c && i < 12; i++) {
        unsigned long long id = *(unsigned long long *)(c + XO_C_ID);
        if (id && nd_find(id) >= 0) return 1;
        if (nd_isa(c, XO_CLS_OBJECT)) return 0;
        c = *(unsigned char **)(c + XO_C_PARENT);
    }
    return 0;
}

static int nd_source_listed(unsigned char *c)
{
    int hop, cls;
    for (hop = 0; c && hop < 3; hop++) {
        if (nd_chain_listed(c)) return 1;
        cls = nd_ownclass(c);
        if (cls == XO_CLS_BULLET) c = *(unsigned char **)(c + XO_ND_BULLET_WEAPON);
        else if (cls == XO_CLS_MISSILE) c = *(unsigned char **)(c + XO_ND_MISSILE_LAUNCHER);
        else return 0;
    }
    return 0;
}

static unsigned char *nd_src_owner(unsigned char *src)
{
    unsigned char *back;
    if (*(void **)src == g_nd.expl_vt) return src - XO_ND_EXPL_DS;
    back = *(unsigned char **)(src + XO_ND_DS_BACK);
    if (back && (back == src - XO_ND_BULLET_DS || back == src - XO_ND_BULLET_ADS) && nd_ownclass(back) == XO_CLS_BULLET)
        return back;
    return NULL;
}

static void nd_note_thread(void)
{
    if (GetCurrentThreadId() != g_nd_thread) InterlockedIncrement(&g_nd_other);
}

static void nd_apply_hook(unsigned char *target, unsigned char *src, float factor, double time, unsigned char *out1,
                          unsigned char *out2)
{
    if (g_nd_count > 0 && src) {
        int drop = 0;
        __try {
            unsigned char *owner = nd_src_owner(src);
            drop = owner && nd_source_listed(owner);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            drop = 0;
        }
        if (drop) {
            nd_note_thread();
            InterlockedIncrement(&g_nd_dropped);
            if (out1) *out1 = 0;
            if (out2) *out2 = 0;
            return;
        }
    }
    g_nd.apply(target, src, factor, time, out1, out2);
}

static void *nd_area_hook(unsigned char *sensor, unsigned long long *targetid)
{
    if (g_nd_count > 0 && sensor) {
        int drop = 0;
        __try {
            unsigned char *s = *(unsigned char **)(sensor + XO_ND_AREA_SRC);
            drop = s && nd_source_listed(s);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            drop = 0;
        }
        if (drop) {
            nd_note_thread();
            InterlockedIncrement(&g_nd_area_dropped);
            return NULL;
        }
    }
    return g_nd.area_fn(sensor, targetid);
}

static void nd_att_hook(unsigned char *target, unsigned long long method, unsigned char *attacker, unsigned char *weapon,
                        double time)
{
    if (g_nd_att_on && g_nd_count > 0) {
        int drop = 0;
        __try {
            drop = (attacker && nd_chain_listed(attacker)) || (weapon && nd_source_listed(weapon));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            drop = 0;
        }
        if (drop) {
            InterlockedIncrement(&g_nd_att_dropped);
            return;
        }
    }
    g_nd.att_fn(target, method, attacker, weapon, time);
}

static int nd_scan(const unsigned char *base, const unsigned char **apply, const unsigned char **area,
                   const unsigned char **att, void **explvt, char *why, int len)
{
    int n = 0, n2 = 0, na = 0, k = 0, tj, ts;
    char areaw[120];
    const unsigned char *a = pat_find(base, XO_ND_APPLY_PAT, &n), *p, *p2, *t, *th;
    *apply = *area = *att = NULL;
    *explvt = NULL;
    if (!a) { _snprintf_s(why, len, _TRUNCATE, "ApplyDamage: %d matches (want 1)", n); return 0; }
    p = pat_find(base, XO_ND_BAPPLY1_PAT, &n);
    p2 = pat_find(base, XO_ND_BAPPLY2_PAT, &n2);
    if (!p || !p2 || p + 16 + rd32(p + 12) != a || p2 + 16 + rd32(p2 + 12) != a) {
        _snprintf_s(why, len, _TRUNCATE, "bullet hit's ApplyDamage calls: %d and %d matches, or not calling it", n, n2);
        return 0;
    }
    t = pat_find(base, XO_ND_BINIT_PAT, &n);
    if (!t || !pat_at(t + 0x94, XO_ND_BINIT2_PAT)) { _snprintf_s(why, len, _TRUNCATE, "bullet init: %d matches or no +0x328 back pointer", n); return 0; }
    if (!pat_find(base, XO_ND_BWEAPON_PAT, &n)) { _snprintf_s(why, len, _TRUNCATE, "bullet weapon read: %d matches", n); return 0; }
    if (!pat_find(base, XO_ND_MLAUNCH_PAT, &n)) { _snprintf_s(why, len, _TRUNCATE, "missile launcher read: %d matches", n); return 0; }
    t = pat_find(base, XO_ND_EXPL_PAT, &n);
    if (!t) { _snprintf_s(why, len, _TRUNCATE, "explosion source ctor: %d matches", n); return 0; }
    *explvt = (void *)(t + 14 + rd32(t + 10));
    *apply = a;
    t = pat_find(base, XO_ND_AREA_PAT, &na);
    th = (t && pat_at(t - 16, XO_ND_THUNK_PAT)) ? t - 16 : NULL;
    k = th ? 1 : 0;
    tj = (t && th && th + 13 + rd32(th + 9) == t);
    ts = (t && pat_at(t + XO_ND_AREA_SRC_AT, XO_ND_AREASRC_PAT));
    if (tj && ts) *area = t;
    *att = pat_find(base, XO_ND_ATT_PAT, &n);
    if (*area) _snprintf_s(areaw, sizeof areaw, _TRUNCATE, "found");
    else _snprintf_s(areaw, sizeof areaw, _TRUNCATE, "not found (handler %d matches, thunk before it %d, its jump %s, source read %s)", na, k, tj ? "ok" : "no", ts ? "ok" : "no");
    _snprintf_s(why, len, _TRUNCATE, "apply +0x%llx head %d, area %s, attacked %s, explosion vt +0x%llx",
                (unsigned long long)(a - base), XO_ND_APPLY_HEAD,
                areaw, *att ? "found" : "not found",
                (unsigned long long)((const unsigned char *)*explvt - base));
    return 1;
}

static void nd_install(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleA(NULL);
    const unsigned char *a = NULL, *ar = NULL, *at = NULL;
    void *vt = NULL;
    int ok;
    if (g_nd.state) return;
    g_nd.state = -1;
    owner_init();
    if (!g_own.ready) {
        _snprintf_s(g_nd.why, sizeof g_nd.why, _TRUNCATE, "the owner swap isn't ready (it gives the class getters)");
        frz_log("no damage: not installed (", g_nd.why);
        return;
    }
    __try {
        ok = exe && nd_scan(exe, &a, &ar, &at, &vt, g_nd.why, sizeof g_nd.why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(g_nd.why, sizeof g_nd.why, _TRUNCATE, "the scan faulted");
    }
    if (!ok) {
        frz_log("no damage: not installed (", g_nd.why);
        return;
    }
    g_nd.expl_vt = vt;
    if (ar) {
        g_nd.area_fn = (xo_nd_area_t)frz_patch((unsigned char *)ar, XO_ND_AREA_HEAD, (void *)nd_area_hook);
        g_nd.area = g_nd.area_fn != NULL;
    }
    g_nd.apply = (xo_nd_apply_t)frz_patch((unsigned char *)a, XO_ND_APPLY_HEAD, (void *)nd_apply_hook);
    if (!g_nd.apply) {
        _snprintf_s(g_nd.why, sizeof g_nd.why, _TRUNCATE, "ApplyDamage's start can't be patched");
        frz_log("no damage: not installed (", g_nd.why);
        return;
    }
    if (at) {
        g_nd.att_fn = (xo_nd_att_t)frz_patch((unsigned char *)at, XO_ND_ATT_HEAD, (void *)nd_att_hook);
        g_nd.att = g_nd.att_fn != NULL;
    }
    g_nd.state = 1;
    frz_log("no damage: installed (", g_nd.why);
}

XO_API int xo_nodmg_set(unsigned long long id, int on)
{
    int i;
    nd_install();
    if (g_nd.state != 1 || !id || id == XO_ND_GONE) return 0;
    if (!g_nd_thread) g_nd_thread = GetCurrentThreadId();
    i = nd_find(id);
    if (!on) {
        if (i < 0) return 1;
        g_nd_tab[g_nd_cur & 1][i] = XO_ND_GONE;
        InterlockedDecrement(&g_nd_count);
        return 2;
    }
    if (i >= 0) return 1;
    if (g_nd_count >= XO_ND_MAX / 2 - 1) return 0;
    if (g_nd_used >= XO_ND_MAX * 3 / 4) nd_compact();
    if (nd_put(g_nd_tab[g_nd_cur & 1], id)) InterlockedIncrement(&g_nd_used);
    InterlockedIncrement(&g_nd_count);
    return 2;
}

XO_API int xo_nodmg_clear(void)
{
    LONG was = g_nd_count;
    int i;
    InterlockedExchange(&g_nd_count, 0);
    for (i = 0; i < XO_ND_MAX; i++) g_nd_tab[g_nd_cur & 1][i] = 0;
    InterlockedExchange(&g_nd_used, 0);
    return (int)was;
}

XO_API int xo_attacked(unsigned long long target, unsigned long long attacker, int method)
{
    static xo_gametime_t gt;
    int ok = 0;
    if (!gt) gt = (xo_gametime_t)GetProcAddress(GetModuleHandleA(NULL), "GetCurrentGameTime");
    nd_install();
    if (!gt || g_nd.state != 1 || !g_nd.att_fn || !target || !attacker || method < 0 || method > 0x14) return 0;
    __try {
        void *registry = *(void **)g_own.registry;
        unsigned char *t = registry ? (unsigned char *)g_own.lookup(registry, target, 4) : NULL;
        unsigned char *a = registry ? (unsigned char *)g_own.lookup(registry, attacker, 4) : NULL;
        if (t && a && t != a && !t[0xd3]) {
            g_nd.att_fn(t, (unsigned long long)method, a, NULL, gt());
            ok = 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    if (ok) InterlockedIncrement(&g_nd_att_posted);
    return ok;
}

XO_API int xo_nodmg_events(int on)
{
    LONG was = g_nd_att_on;
    if (on >= 0) InterlockedExchange(&g_nd_att_on, on ? 1 : 0);
    return g_nd.att ? (int)was : -1;
}

XO_API int xo_nodmg_status(int *listed, int *dropped, int *area, int *events, int *other, const char **why)
{
    if (listed) *listed = (int)g_nd_count;
    if (dropped) *dropped = (int)g_nd_dropped;
    if (area) *area = (int)g_nd_area_dropped;
    if (events) *events = (int)g_nd_att_dropped;
    if (other) *other = (int)g_nd_other;
    if (why) *why = g_nd.why;
    return g_nd.state;
}

XO_API int xo_nodmg_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m, *a, *ar, *at;
    void *vt;
    char why[240];
    int ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    __try {
        ok = nd_scan(b, &a, &ar, &at, &vt, why, sizeof why);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        _snprintf_s(why, sizeof why, _TRUNCATE, "the scan faulted");
    }
    _snprintf_s(out, outlen, _TRUNCATE, "%s%s", ok ? "" : "not found: ", why);
    FreeLibrary(m);
    return ok;
}

static int l_nodmg_set(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    int on = (int)luaL_checknumber(L, 2);
    lua_pushinteger(L, xo_nodmg_set(id > 0 ? (unsigned long long)id : 0, on));
    return 1;
}
static int l_attacked(lua_State *L)
{
    double t = luaL_checknumber(L, 1), a = luaL_checknumber(L, 2), m = luaL_checknumber(L, 3);
    lua_pushinteger(L, (t > 0 && a > 0) ? xo_attacked((unsigned long long)t, (unsigned long long)a, (int)m) : 0);
    return 1;
}
static int l_attacked_count(lua_State *L)
{
    lua_pushinteger(L, (int)g_nd_att_posted);
    return 1;
}
static int l_nodmg_clear(lua_State *L)
{
    lua_pushinteger(L, xo_nodmg_clear());
    return 1;
}
static int l_nodmg_events(lua_State *L)
{
    lua_pushinteger(L, xo_nodmg_events(lua_type(L, 1) > XO_LUA_TNIL ? (int)lua_tonumber(L, 1) : -1));
    return 1;
}
static int l_nodmg_status(lua_State *L)
{
    int listed = 0, dropped = 0, area = 0, events = 0, other = 0;
    const char *why = "";
    lua_pushinteger(L, xo_nodmg_status(&listed, &dropped, &area, &events, &other, &why));
    lua_pushinteger(L, listed);
    lua_pushinteger(L, dropped);
    lua_pushinteger(L, area);
    lua_pushinteger(L, events);
    lua_pushinteger(L, other);
    lua_pushstring(L, why ? why : "");
    return 7;
}

static int l_offers_hold(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    int on = (int)luaL_checknumber(L, 2);
    lua_pushinteger(L, id > 0 ? xo_offers_hold((unsigned long long)id, on) : 0);
    return 1;
}
static int l_offers_pass(lua_State *L)
{
    double id = luaL_checknumber(L, 1);
    int ms = (int)luaL_checknumber(L, 2);
    lua_pushinteger(L, id > 0 ? xo_offers_pass((unsigned long long)id, ms) : 0);
    return 1;
}
static int l_offers_clear(lua_State *L)
{
    lua_pushinteger(L, xo_offers_clear());
    return 1;
}
static int l_offers_status(lua_State *L)
{
    int listed = 0, skipped = 0;
    const char *why = "";
    int st = xo_offers_status(&listed, &skipped, &why);
    lua_pushinteger(L, st);
    lua_pushinteger(L, listed);
    lua_pushinteger(L, skipped);
    lua_pushstring(L, why);
    lua_pushinteger(L, xo_offers_passed());
    {
        int left = 0;
        lua_pushinteger(L, xo_offers_cleared(&left));
        lua_pushinteger(L, left);
    }
    lua_pushinteger(L, g_ofh_redirect);
    return 8;
}

#define XO_TT_MAX 128

static const char XO_TT_SET_PAT[] =
    "48 89 5c 24 08 48 89 6c 24 20 56 57 41 54 41 56 41 57 48 83 ec 40 0f 29 74 24 30 48 8b fa 48 8b e9 33 f6 44 8b fe "
    "89 74 24 78 48 85 d2 0f 84 ?? ?? ?? ?? 48 8b 02 48 8b ca ff 90 ?? ?? ?? ?? 84 c0 0f 85 ?? ?? ?? ?? 48 8b 07 48 8b cf "
    "ff 90 ?? ?? ?? ?? f3 0f 10 05 ?? ?? ?? ?? 0f 2f 40 20 0f 86 ?? ?? ?? ?? 48 8b 8d ?? ?? ?? ??";
static const char XO_TT_CTRL_PAT[] =
    "48 8b 8d ?? ?? ?? ?? 48 8b 01 4c 8b c7 48 8b d5 ff 90 ?? ?? ?? ?? 84 c0 0f 85 ?? ?? ?? ?? 48 8d 0d ?? ?? ?? ?? e8";
static const char XO_TT_MODE_PAT[] =
    "40 56 57 48 83 ec 48 8b f2 48 8b f9 e8 ?? ?? ?? ?? 84 c0 0f 84 ?? ?? ?? ?? 48 89 5c 24 60 4c 89 74 24 40 4c 8b b7 "
    "?? ?? ?? ?? 89 b7 ?? ?? ?? ?? 4d 85 f6 74 ?? 49 8b 06 48 8d 54 24 ?? 4c 8b c7 49 8b ce 48 8b 98 ?? ?? ?? ?? ff 90 "
    "?? ?? ?? ??";
static const char XO_TT_SEL_PAT[] =
    "48 8b c4 48 89 58 08 55 56 57 41 54 41 55 41 56 41 57 48 8d 68 a1 48 81 ec e0 00 00 00 0f 29 70 b8 0f 29 78 a8 44 "
    "0f 29 40 98 44 0f 29 48 88 48 8b fa 48 8b d9 65 48 8b 04 25 58 00 00 00 4c 8b 28 41 bc 00 03 00 00 f2 0f 10 82 ?? ?? "
    "?? ?? 66 43 0f 2f 04 2c 0f 87 ?? ?? ?? ?? 41 be ?? ?? ?? ??";
static const char XO_TT_SITE_PAT[] =
    "44 8b bf ?? ?? ?? ?? 44 89 7d ?? 41 83 ff 0b 75 ?? 48 8b cf e8 ?? ?? ?? ?? 44 8b f8 89 45 ?? 41 83 ff 0d 0f 85 ?? ?? "
    "?? ?? 48 8d 55 ?? e8 ?? ?? ?? ?? 48 8b 5d ?? 48 85 db 0f 84 ?? ?? ?? ?? 48 8b 03 ba 24 00 00 00 48 8b cb ff 90 ?? ?? "
    "?? ?? 84 c0 75 ?? 48 8b 5b ??";
static const char XO_TT_GET_PAT[] =
    "48 89 5c 24 08 56 48 83 ec 20 48 8b 35 ?? ?? ?? ?? 48 8b da 48 85 f6 74 ?? 48 81 c6 ?? ?? ?? ?? eb ?? 48 8d 35 ?? ?? "
    "?? ?? 48 8b 36 48 85 f6 74 ?? 48 8b 96 ?? ?? ?? ?? 48 85 d2 75 ??";

#define XO_TT_SITE_CALL 45
#define XO_TT_CLASS_WEAPON 0x6b
#define XO_TT_CLASS_DESTRUCTIBLE 0x24
#define XO_TT_CLASS_SHIP 0x75
#define XO_TT_CLASS_STATION 0x62

typedef void *(*xo_tt_set_t)(void *weapon, void *target);
typedef void **(*xo_tt_get_t)(void *ctrl, void **out, void *weapon);
typedef void **(*xo_tt_player_t)(void *unused, void **out);

typedef struct {
    const unsigned char *set, *ctrl, *mode, *sel, *site, *getter;
    int count[5];
    int ctrloff, modeoff, getslot, setslot, clearslot, isaop, parentoff, weaponclass;
    const unsigned char *player_global;
    int player_slot, target_field;
} xo_tt_scan;

static struct {
    int state;
    int redirect;
    xo_tt_set_t set;
    xo_tt_player_t player;
    int ctrloff, getslot, isaop, parentoff, weaponclass;
    unsigned char *site, *stub;
    DWORD thread;
    char why[300];
} g_tt;

static SRWLOCK g_tt_lock = SRWLOCK_INIT;
static xo_u64 g_tt_ship[XO_TT_MAX], g_tt_target[XO_TT_MAX];
static volatile LONG g_tt_count, g_tt_hits, g_tt_passes, g_tt_otherthread;

static int pat_at(const unsigned char *p, const char *text)
{
    short pat[200];
    int n = pat_parse(text, pat, 200), i;
    __try {
        for (i = 0; i < n; i++)
            if (pat[i] >= 0 && p[i] != (unsigned char)pat[i]) return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return n > 0;
}

static int tt_weapon_class(const unsigned char *exe, int classoff)
{
    const unsigned char *f = (const unsigned char *)GetProcAddress((HMODULE)exe, "IsWeaponArmed");
    int i;
    if (!f) return 0;
    __try {
        for (i = 0; i < 96; i++)
            if (f[i] == 0xBA && f[i + 2] == 0 && f[i + 3] == 0 && f[i + 4] == 0 && f[i + 5] == 0x48 && f[i + 6] == 0x8B
                && f[i + 7] == 0xCB && f[i + 8] == 0xFF && f[i + 9] == 0x90 && rd32(f + i + 10) == classoff)
                return f[i + 1];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0;
}

static int tt_scan(const unsigned char *base, int classoff, xo_tt_scan *r, char *why, int whylen)
{
    static const char *const names[5] = {"settarget", "ctrlcall", "modework", "selection", "site"};
    const char *pats[5] = {XO_TT_SET_PAT, XO_TT_CTRL_PAT, XO_TT_MODE_PAT, XO_TT_SEL_PAT, XO_TT_SITE_PAT};
    const unsigned char **hit[5];
    int i, len = 0;
    memset(r, 0, sizeof *r);
    hit[0] = &r->set; hit[1] = &r->ctrl; hit[2] = &r->mode; hit[3] = &r->sel; hit[4] = &r->site;
    why[0] = 0;
    for (i = 0; i < 5; i++) {
        *hit[i] = pat_find(base, pats[i], &r->count[i]);
        if (!*hit[i]) len += _snprintf_s(why + len, whylen - len, _TRUNCATE, "%s%s: %d matches", len ? ", " : "", names[i],
                                         r->count[i]);
        if (len < 0) return 0;
    }
    if (len) return 0;
    r->ctrloff = rd32(r->mode + 38);
    r->modeoff = rd32(r->mode + 44);
    r->clearslot = rd32(r->mode + 70);
    r->getslot = rd32(r->mode + 76);
    r->setslot = rd32(r->ctrl + 18);
    r->isaop = rd32(r->site + 76);
    r->parentoff = r->site[87];
    r->getter = rip_at(r->site + XO_TT_SITE_CALL + 1);
    if (rd32(r->set + 104) != r->ctrloff || rd32(r->ctrl + 3) != r->ctrloff) {
        _snprintf_s(why, whylen, _TRUNCATE, "the controller field differs (+0x%x, +0x%x, +0x%x)", r->ctrloff,
                    rd32(r->set + 104), rd32(r->ctrl + 3));
        return 0;
    }
    if (r->ctrl <= r->set || r->ctrl - r->set > 0x400) {
        _snprintf_s(why, whylen, _TRUNCATE, "the controller call isn't inside Turret::SetTarget");
        return 0;
    }
    if (rd32(r->site + 3) != r->modeoff) {
        _snprintf_s(why, whylen, _TRUNCATE, "the selection reads the mode at +0x%x, SetWeaponMode writes +0x%x",
                    rd32(r->site + 3), r->modeoff);
        return 0;
    }
    if (r->site <= r->sel || r->site - r->sel > 0x200) {
        _snprintf_s(why, whylen, _TRUNCATE, "mode 0xd's branch isn't at the selection's start");
        return 0;
    }
    if (r->site[44] != r->site[53]) {
        _snprintf_s(why, whylen, _TRUNCATE, "the getter's result is read from another slot");
        return 0;
    }
    if (!pat_at(r->getter, XO_TT_GET_PAT)) {
        _snprintf_s(why, whylen, _TRUNCATE, "the 0xd call doesn't reach the player's-target getter");
        return 0;
    }
    if (classoff && r->isaop != classoff + 8) {
        _snprintf_s(why, whylen, _TRUNCATE, "the walk's is-a slot +0x%x isn't the owner swap's +0x%x + 8", r->isaop,
                    classoff);
        return 0;
    }
    r->player_global = rip_at(r->getter + 13);
    r->player_slot = rd32(r->getter + 28);
    r->target_field = rd32(r->getter + 52);
    r->weaponclass = classoff ? tt_weapon_class(base, classoff) : XO_TT_CLASS_WEAPON;
    if (r->weaponclass != XO_TT_CLASS_WEAPON) {
        _snprintf_s(why, whylen, _TRUNCATE, "IsWeaponArmed checks class 0x%x", r->weaponclass);
        return 0;
    }
    return 1;
}

static unsigned char *tt_alloc_near(const unsigned char *at, SIZE_T size)
{
    SYSTEM_INFO si;
    ULONG_PTR gran, lo, hi, a;
    GetSystemInfo(&si);
    gran = si.dwAllocationGranularity;
    lo = (ULONG_PTR)at > 0x7FF00000 ? (ULONG_PTR)at - 0x7FF00000 : gran;
    hi = (ULONG_PTR)at + 0x7FF00000;
    for (a = ((ULONG_PTR)at & ~(gran - 1)) - gran; a > lo; a -= gran) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery((void *)a, &mi, sizeof mi)) break;
        if (mi.State == MEM_FREE) {
            void *p = VirtualAlloc((void *)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) return (unsigned char *)p;
        } else if ((ULONG_PTR)mi.AllocationBase > gran) {
            a = ((ULONG_PTR)mi.AllocationBase & ~(gran - 1));
        }
    }
    for (a = ((ULONG_PTR)at + gran) & ~(gran - 1); a < hi; a += gran) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery((void *)a, &mi, sizeof mi)) break;
        if (mi.State == MEM_FREE) {
            void *p = VirtualAlloc((void *)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) return (unsigned char *)p;
        }
        a = (((ULONG_PTR)mi.BaseAddress + mi.RegionSize + gran - 1) & ~(gran - 1)) - gran;
    }
    return NULL;
}

static void *tt_lookup(xo_u64 id)
{
    void *obj = NULL;
    if (!id) return NULL;
    __try {
        void *registry = *(void **)g_own.registry;
        obj = registry ? g_own.lookup(registry, id, 4) : NULL;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        obj = NULL;
    }
    return obj;
}

static int tt_isa(void *obj, int slot, int cls)
{
    int r = 0;
    __try {
        r = obj && ((xo_isclass_t)(*(void ***)obj)[slot / 8])(obj, cls) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        r = 0;
    }
    return r;
}

static void **tt_player_target(void *rcx, void **out, unsigned char *weapon)
{
    if (g_tt_count > 0 && weapon) {
        unsigned char *p = weapon;
        int depth, i, found = 0;
        xo_u64 target = 0;
        if (GetCurrentThreadId() != g_tt.thread) InterlockedIncrement(&g_tt_otherthread);
        AcquireSRWLockShared(&g_tt_lock);
        __try {
            for (depth = 0; p && depth < 12 && !found; depth++) {
                xo_u64 id = *(xo_u64 *)(p + 8);
                for (i = 0; i < XO_TT_MAX; i++)
                    if (g_tt_ship[i] && g_tt_ship[i] == id) { target = g_tt_target[i]; found = 1; break; }
                p = *(unsigned char **)(p + g_tt.parentoff);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            found = 0;
        }
        ReleaseSRWLockShared(&g_tt_lock);
        if (found) {
            InterlockedIncrement(&g_tt_hits);
            *out = GetCurrentThreadId() == g_tt.thread ? tt_lookup(target) : NULL;
            return out;
        }
    }
    InterlockedIncrement(&g_tt_passes);
    return g_tt.player(rcx, out);
}

static void tt_install(void)
{
    const unsigned char *exe = (const unsigned char *)GetModuleHandleA(NULL);
    xo_tt_scan r;
    unsigned char *call, *stub;
    xo_u64 dest;
    LONG rel;
    DWORD old;
    char line[400];
    if (g_tt.state) return;
    g_tt.state = -1;
    g_tt.redirect = -1;
    owner_init();
    if (!exe || !g_own.ready) {
        _snprintf_s(g_tt.why, sizeof g_tt.why, _TRUNCATE, "the owner swap isn't ready (registry, lookup, classoff)");
        return;
    }
    if (!tt_scan(exe, g_own.classoff, &r, g_tt.why, sizeof g_tt.why)) {
        _snprintf_s(line, sizeof line, _TRUNCATE, "turret targets: off (%s: another X4 version)", g_tt.why);
        dump_log(line);
        return;
    }
    g_tt.set = (xo_tt_set_t)r.set;
    g_tt.ctrloff = r.ctrloff;
    g_tt.getslot = r.getslot;
    g_tt.isaop = r.isaop;
    g_tt.parentoff = r.parentoff;
    g_tt.weaponclass = r.weaponclass;
    g_tt.thread = GetCurrentThreadId();
    g_tt.state = 1;
    call = (unsigned char *)r.site + XO_TT_SITE_CALL;
    g_tt.player = (xo_tt_player_t)r.getter;
    stub = tt_alloc_near(call, 64);
    if (!stub) {
        _snprintf_s(g_tt.why, sizeof g_tt.why, _TRUNCATE, "get/set ready; no memory near the exe for the 0xd stub");
        dump_log("turret targets: get/set only (no memory near the exe)");
        return;
    }
    stub[0] = 0x4C; stub[1] = 0x8B; stub[2] = 0xC7;
    stub[3] = 0xFF; stub[4] = 0x25; memset(stub + 5, 0, 4);
    dest = (xo_u64)(ULONG_PTR)tt_player_target;
    memcpy(stub + 9, &dest, 8);
    FlushInstructionCache(GetCurrentProcess(), stub, 17);
    rel = (LONG)((LONG_PTR)stub - (LONG_PTR)(call + 5));
    if ((LONG_PTR)stub - (LONG_PTR)(call + 5) != (LONG_PTR)rel) return;
    if (!VirtualProtect(call + 1, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    if (((ULONG_PTR)(call + 1) & 3) == 0)
        InterlockedExchange((volatile LONG *)(call + 1), rel);
    else
        memcpy(call + 1, &rel, 4);
    VirtualProtect(call + 1, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    g_tt.site = call;
    g_tt.stub = stub;
    g_tt.redirect = 1;
    _snprintf_s(g_tt.why, sizeof g_tt.why, _TRUNCATE,
                "ready (SetTarget +0x%llx, controller +0x%x, GetTarget +0x%x, mode +0x%x, 0xd call +0x%llx -> getter "
                "+0x%llx, player +0x%x target +0x%x, parent +0x%x)",
                (unsigned long long)(r.set - exe), r.ctrloff, r.getslot, r.modeoff, (unsigned long long)(call - exe),
                (unsigned long long)(r.getter - exe), r.player_slot, r.target_field, r.parentoff);
    _snprintf_s(line, sizeof line, _TRUNCATE, "turret targets: %s", g_tt.why);
    dump_log(line);
}

XO_API int xo_turret_target(xo_u64 turret, xo_u64 *target, xo_u64 *root)
{
    unsigned char *w, *c, *t = NULL, *p;
    int depth;
    if (target) *target = 0;
    if (root) *root = 0;
    tt_install();
    if (g_tt.state != 1) return 0;
    w = (unsigned char *)tt_lookup(turret);
    if (!w || !tt_isa(w, g_own.classoff, g_tt.weaponclass)) return 0;
    __try {
        c = *(unsigned char **)(w + g_tt.ctrloff);
        if (c) {
            void *out = NULL;
            void **r = ((xo_tt_get_t)(*(void ***)c)[g_tt.getslot / 8])(c, &out, w);
            t = r ? (unsigned char *)*r : NULL;
        }
        if (t && target) *target = *(xo_u64 *)(t + 8);
        for (p = t, depth = 0; p && depth < 12; depth++, p = *(unsigned char **)(p + g_tt.parentoff)) {
            if (tt_isa(p, g_own.classoff, XO_TT_CLASS_SHIP) || tt_isa(p, g_own.classoff, XO_TT_CLASS_STATION)) {
                if (root) *root = *(xo_u64 *)(p + 8);
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}

XO_API int xo_turret_set(xo_u64 turret, xo_u64 target)
{
    void *w, *t = NULL;
    tt_install();
    if (g_tt.state != 1) return 0;
    w = tt_lookup(turret);
    if (!w || !tt_isa(w, g_own.classoff, g_tt.weaponclass)) return 0;
    if (target) {
        t = tt_lookup(target);
        if (!t || !tt_isa(t, g_tt.isaop, XO_TT_CLASS_DESTRUCTIBLE)) return 0;
    }
    __try {
        g_tt.set(w, t);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}

XO_API int xo_turret_follow(xo_u64 ship, xo_u64 target, int on)
{
    int i, freei = -1, done = 0;
    tt_install();
    if (g_tt.redirect != 1 || !ship) return 0;
    AcquireSRWLockExclusive(&g_tt_lock);
    for (i = 0; i < XO_TT_MAX; i++) {
        if (g_tt_ship[i] == ship) {
            if (on) g_tt_target[i] = target;
            else { g_tt_ship[i] = 0; g_tt_target[i] = 0; InterlockedDecrement(&g_tt_count); }
            done = 1;
            break;
        }
        if (!g_tt_ship[i] && freei < 0) freei = i;
    }
    if (!done && !on) done = 1;
    if (!done && freei >= 0) {
        g_tt_ship[freei] = ship;
        g_tt_target[freei] = target;
        InterlockedIncrement(&g_tt_count);
        done = 1;
    }
    ReleaseSRWLockExclusive(&g_tt_lock);
    return done;
}

XO_API int xo_turret_status(int *redirect, int *listed, int *hits, int *passes, int *other, const char **why)
{
    if (redirect) *redirect = g_tt.redirect;
    if (listed) *listed = (int)g_tt_count;
    if (hits) *hits = (int)g_tt_hits;
    if (passes) *passes = (int)g_tt_passes;
    if (other) *other = (int)g_tt_otherthread;
    if (why) *why = g_tt.why;
    return g_tt.state;
}

XO_API int xo_turret_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    const unsigned char *b = (const unsigned char *)m;
    xo_tt_scan r;
    char why[300];
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    if (!tt_scan(b, 0x11e0, &r, why, sizeof why)) {
        _snprintf_s(out, outlen, _TRUNCATE, "not found: %s", why);
        FreeLibrary(m);
        return 0;
    }
    _snprintf_s(out, outlen, _TRUNCATE,
                "SetTarget +0x%llx, controller +0x%x, GetTarget +0x%x, SetTarget slot +0x%x, ClearTarget +0x%x, mode +0x%x,"
                " selection +0x%llx, 0xd call +0x%llx -> getter +0x%llx, player +0x%x target +0x%x, is-a +0x%x,"
                " parent +0x%x, weapon class 0x%x",
                (unsigned long long)(r.set - b), r.ctrloff, r.getslot, r.setslot, r.clearslot, r.modeoff,
                (unsigned long long)(r.sel - b), (unsigned long long)(r.site + XO_TT_SITE_CALL - b),
                (unsigned long long)(r.getter - b), r.player_slot, r.target_field, r.isaop, r.parentoff, r.weaponclass);
    FreeLibrary(m);
    return 1;
}

static int l_turret_target(lua_State *L)
{
    xo_u64 t = 0, r = 0;
    double id = luaL_checknumber(L, 1);
    if (id <= 0 || !xo_turret_target((xo_u64)id, &t, &r)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, (double)t);
    lua_pushnumber(L, (double)r);
    return 2;
}
static int l_turret_set(lua_State *L)
{
    double id = luaL_checknumber(L, 1), t = luaL_checknumber(L, 2);
    lua_pushboolean(L, id > 0 && t >= 0 && xo_turret_set((xo_u64)id, (xo_u64)t));
    return 1;
}
static int l_turret_follow(lua_State *L)
{
    double ship = luaL_checknumber(L, 1), t = luaL_checknumber(L, 2);
    int on = (int)luaL_checknumber(L, 3) != 0;
    lua_pushboolean(L, ship > 0 && t >= 0 && xo_turret_follow((xo_u64)ship, (xo_u64)t, on));
    return 1;
}
static int l_turret_status(lua_State *L)
{
    int redirect = 0, listed = 0, hits = 0, passes = 0, other = 0;
    const char *why = "";
    int st = xo_turret_status(&redirect, &listed, &hits, &passes, &other, &why);
    lua_pushinteger(L, st);
    lua_pushinteger(L, redirect);
    lua_pushinteger(L, listed);
    lua_pushinteger(L, hits);
    lua_pushinteger(L, passes);
    lua_pushinteger(L, other);
    lua_pushstring(L, why);
    return 7;
}

#define XO_FWD_RING 256
#define XO_FWD_VALS 6
#define XO_FWD_TEXT 64
#define XO_FWD_WTEXT 512
#define XO_FWD_SET 8192

typedef struct {
    unsigned int seq;
    unsigned char fn, nv, j, pad;
    double time;
    union { xo_u64 u; double d; } v[XO_FWD_VALS];
    char s[XO_FWD_VALS][XO_FWD_TEXT];
    char w[XO_FWD_WTEXT];
} xo_fwd_ev;
typedef struct { const char *id; const char *name; unsigned char active; } xo_wsys;
typedef xo_u64 (*xo_fulead_t)(xo_u64 fleetunit);

static struct {
    void *orig[64];
    int state[64];
    unsigned char *tramp;
    int ntramp;
} g_fwd;
static xo_u64 g_fwd_set[XO_FWD_SET];
static volatile LONG g_fwd_on, g_fwd_pass, g_fwd_busy, g_fwd_held_n, g_fwd_recorded, g_fwd_dropped, g_fwd_seq;
static xo_fwd_ev g_fwd_ring[XO_FWD_RING];
static volatile LONG g_fwd_head, g_fwd_tail;

static int fwd_held(xo_u64 id);
static int fwd_held_fu(xo_u64 fleetunit);
static int fwd_journaled(xo_u64 id);
static void fwd_wsys(xo_fwd_ev *e, const xo_wsys *w, unsigned int n);
static xo_fwd_ev *fwd_begin(int k);
static void fwd_commit(void);
static void fwd_text(xo_fwd_ev *e, int i, const char *s);
static void fwd_posrot(xo_fwd_ev *e, int i, const xo_posrot *p);
#include "x4online_fwd_gen.h"

static int fwd_journaled(xo_u64 id) { return g_fwd_on && !g_fwd_pass && id; }

static unsigned int fwd_slot(xo_u64 id) { return (unsigned int)((id * 0x9E3779B97F4A7C15ull) >> 51) & (XO_FWD_SET - 1); }

static int fwd_held(xo_u64 id)
{
    unsigned int i, n;
    if (!g_fwd_on || g_fwd_pass || !id) return 0;
    for (i = fwd_slot(id), n = 0; n < XO_FWD_SET; i = (i + 1) & (XO_FWD_SET - 1), n++) {
        if (g_fwd_set[i] == id) return 1;
        if (g_fwd_set[i] == 0) return 0;
    }
    return 0;
}

static xo_fulead_t g_fwd_fulead;
static int g_fwd_fulead_tried;
static int fwd_held_fu(xo_u64 fleetunit)
{
    xo_u64 ship = 0;
    if (!g_fwd_on || g_fwd_pass || !fleetunit) return 0;
    if (!g_fwd_fulead && !g_fwd_fulead_tried) {
        HMODULE exe = GetModuleHandleA(NULL);
        g_fwd_fulead_tried = 1;
        if (exe) g_fwd_fulead = (xo_fulead_t)GetProcAddress(exe, "GetFleetUnitFirstCommanderComponent");
    }
    if (!g_fwd_fulead) return 0;
    __try {
        ship = g_fwd_fulead(fleetunit);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return fwd_held(ship);
}

static void fwd_wsys(xo_fwd_ev *e, const xo_wsys *w, unsigned int n)
{
    unsigned int i;
    int len = 0, r;
    e->w[0] = 0;
    __try {
        for (i = 0; w && i < n; i++) {
            r = _snprintf_s(e->w + len, XO_FWD_WTEXT - len, _TRUNCATE, "%s:%d;", w[i].id ? w[i].id : "", w[i].active ? 1 : 0);
            if (r < 0) {
                e->w[len] = 0;
                if (len + 1 < XO_FWD_WTEXT) {
                    memmove(e->w + 1, e->w, (size_t)len + 1);
                    e->w[0] = '!';
                } else {
                    e->w[0] = '!';
                    e->w[1] = 0;
                }
                return;
            }
            len += r;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        e->w[0] = '!';
        e->w[1] = 0;
    }
}

static void fwd_set(xo_u64 id, int on)
{
    unsigned int i, n, free_at = XO_FWD_SET;
    if (!id || id == ~0ull) return;
    for (i = fwd_slot(id), n = 0; n < XO_FWD_SET; i = (i + 1) & (XO_FWD_SET - 1), n++) {
        if (g_fwd_set[i] == id) {
            if (!on) {
                g_fwd_set[i] = ~0ull;
                InterlockedDecrement(&g_fwd_held_n);
            }
            return;
        }
        if (g_fwd_set[i] == ~0ull && free_at == XO_FWD_SET) free_at = i;
        if (g_fwd_set[i] == 0) {
            if (free_at == XO_FWD_SET) free_at = i;
            break;
        }
    }
    if (on && free_at < XO_FWD_SET && g_fwd_held_n < XO_FWD_SET / 2) {
        g_fwd_set[free_at] = id;
        InterlockedIncrement(&g_fwd_held_n);
    }
}

static xo_fwd_ev *fwd_begin(int k)
{
    xo_fwd_ev *e;
    if (InterlockedCompareExchange(&g_fwd_busy, 1, 0) != 0) {
        InterlockedIncrement(&g_fwd_dropped);
        return NULL;
    }
    if (g_fwd_head - g_fwd_tail >= XO_FWD_RING) {
        InterlockedIncrement(&g_fwd_dropped);
        InterlockedExchange(&g_fwd_busy, 0);
        return NULL;
    }
    e = &g_fwd_ring[g_fwd_head % XO_FWD_RING];
    memset(e, 0, sizeof *e);
    e->fn = (unsigned char)k;
    e->nv = (unsigned char)strlen(XO_FWD_KINDS[k]);
    e->seq = (unsigned int)InterlockedIncrement(&g_fwd_seq);
    __try {
        e->time = g_ord.gametime ? g_ord.gametime() : 0.0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        e->time = 0.0;
    }
    return e;
}

static void fwd_commit(void)
{
    InterlockedIncrement(&g_fwd_head);
    InterlockedIncrement(&g_fwd_recorded);
    InterlockedExchange(&g_fwd_busy, 0);
}

static void fwd_posrot(xo_fwd_ev *e, int i, const xo_posrot *p)
{
    __try {
        _snprintf_s(e->s[i], XO_FWD_TEXT, _TRUNCATE, "%.3f,%.3f,%.3f,%.4f,%.4f,%.4f", p->x, p->y, p->z, p->yaw, p->pitch, p->roll);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        e->s[i][0] = 0;
    }
}

static void fwd_text(xo_fwd_ev *e, int i, const char *s)
{
    __try {
        strncpy_s(e->s[i], XO_FWD_TEXT, s ? s : "", _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        e->s[i][0] = 0;
    }
}


static int fwd_install_one(int k, unsigned char *at)
{
    unsigned char *tr, jmp[32];
    void *back, *hook = XO_FWD_HOOKS[k];
    DWORD old;
    int head;
    if (g_fwd.state[k] == 1) return 1;
    if (!at || !(head = hook_head(at))) return 0;
    if (!g_fwd.tramp) {
        g_fwd.tramp = (unsigned char *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!g_fwd.tramp) return 0;
    }
    if (g_fwd.ntramp >= 4096 / 64) return 0;
    tr = g_fwd.tramp + 64 * g_fwd.ntramp++;
    memcpy(tr, at, (size_t)head);
    tr[head] = 0xFF;
    tr[head + 1] = 0x25;
    memset(tr + head + 2, 0, 4);
    back = at + head;
    memcpy(tr + head + 6, &back, 8);
    FlushInstructionCache(GetCurrentProcess(), tr, 64);
    g_fwd.orig[k] = tr;
    jmp[0] = 0xFF;
    jmp[1] = 0x25;
    memset(jmp + 2, 0, 4);
    memcpy(jmp + 6, &hook, 8);
    memset(jmp + 14, 0x90, sizeof jmp - 14);
    if (!VirtualProtect(at, (SIZE_T)head, PAGE_EXECUTE_READWRITE, &old)) {
        g_fwd.orig[k] = NULL;
        return 0;
    }
    memcpy(at, jmp, (size_t)head);
    VirtualProtect(at, (SIZE_T)head, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, (SIZE_T)head);
    return 1;
}

XO_API int xo_fwd_install(void)
{
    HMODULE exe = GetModuleHandleA(NULL);
    int k, n = 0;
    HMODULE pin;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)xo_fwd_install, &pin);
    if (exe && !g_ord.gametime) g_ord.gametime = (double (*)(void))GetProcAddress(exe, "GetCurrentGameTime");
    for (k = 0; k < XO_FWD_N; k++) {
        if (!g_fwd.state[k] && exe)
            g_fwd.state[k] = fwd_install_one(k, (unsigned char *)GetProcAddress(exe, XO_FWD_NAMES[k])) ? 1 : -1;
        n += g_fwd.state[k] == 1;
    }
    return n;
}

#define XO_LST_N 3
#define XO_LST_MAX 512
static const char *const XO_LST_NAMES[XO_LST_N] = { "GetAllBlacklists", "GetAllTradeRules", "GetAllFightRules" };
typedef unsigned int (*xo_lst_t)(int *result, unsigned int resultlen);
static struct {
    xo_lst_t orig[XO_LST_N];
    int state[XO_LST_N];
    int hidden[XO_LST_N][XO_LST_MAX];
    int nh[XO_LST_N];
    LONG raw, removed;
} g_lst;

static unsigned int lst_filter(int k, int *result, unsigned int len)
{
    unsigned int n = g_lst.orig[k](result, len), i, j = 0;
    int h;
    if (g_lst.raw || !result || !g_lst.nh[k]) return n;
    __try {
        for (i = 0; i < n && i < len; i++) {
            int id = result[i], hide = 0;
            for (h = 0; h < g_lst.nh[k]; h++) if (g_lst.hidden[k][h] == id) { hide = 1; break; }
            if (hide) InterlockedIncrement(&g_lst.removed); else result[j++] = id;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return n;
    }
    return j;
}
static unsigned int lst_h0(int *r, unsigned int n) { return lst_filter(0, r, n); }
static unsigned int lst_h1(int *r, unsigned int n) { return lst_filter(1, r, n); }
static unsigned int lst_h2(int *r, unsigned int n) { return lst_filter(2, r, n); }
static void *const XO_LST_HOOKS[XO_LST_N] = { (void *)lst_h0, (void *)lst_h1, (void *)lst_h2 };

static int l_lists_install(lua_State *L)
{
    HMODULE exe = GetModuleHandleA(NULL);
    int k, n = 0;
    for (k = 0; k < XO_LST_N; k++) {
        if (!g_lst.state[k]) {
            unsigned char *at = exe ? (unsigned char *)GetProcAddress(exe, XO_LST_NAMES[k]) : NULL;
            int head = at ? hook_head(at) : 0;
            void *tr = head ? frz_patch(at, head, XO_LST_HOOKS[k]) : NULL;
            g_lst.orig[k] = (xo_lst_t)tr;
            g_lst.state[k] = tr ? 1 : -1;
        }
        n += g_lst.state[k] == 1;
    }
    lua_pushinteger(L, n);
    lua_pushinteger(L, XO_LST_N);
    return 2;
}
static int l_lists_hide(lua_State *L)
{
    int k = (int)lua_tonumber(L, 1), id = (int)lua_tonumber(L, 2), on = lua_toboolean(L, 3), h;
    if (k < 0 || k >= XO_LST_N) { lua_pushinteger(L, -1); return 1; }
    for (h = 0; h < g_lst.nh[k]; h++) {
        if (g_lst.hidden[k][h] == id) {
            if (!on) g_lst.hidden[k][h] = g_lst.hidden[k][--g_lst.nh[k]];
            lua_pushinteger(L, g_lst.nh[k]);
            return 1;
        }
    }
    if (on && g_lst.nh[k] < XO_LST_MAX) g_lst.hidden[k][g_lst.nh[k]++] = id;
    lua_pushinteger(L, g_lst.nh[k]);
    return 1;
}
static int l_lists_clear(lua_State *L)
{
    int k;
    for (k = 0; k < XO_LST_N; k++) g_lst.nh[k] = 0;
    (void)L;
    return 0;
}
static int l_lists_raw(lua_State *L)
{
    int on = lua_gettop(L) >= 1 ? (int)lua_tonumber(L, 1) : -1;
    LONG was = g_lst.raw;
    if (on >= 0) InterlockedExchange(&g_lst.raw, on ? 1 : 0);
    lua_pushboolean(L, was != 0);
    return 1;
}
static int l_lists_status(lua_State *L)
{
    int k, n = 0;
    for (k = 0; k < XO_LST_N; k++) n += g_lst.state[k] == 1;
    lua_pushinteger(L, n);
    lua_pushinteger(L, g_lst.nh[0]);
    lua_pushinteger(L, g_lst.nh[1]);
    lua_pushinteger(L, g_lst.nh[2]);
    lua_pushinteger(L, (lua_Integer)g_lst.removed);
    return 5;
}

#define XO_OSH_MAX 1024
typedef struct {
    size_t queueidx;
    const char *state;
    const char *statename;
    const char *orderdef;
    size_t actualparams;
    unsigned char enabled, isinfinite, issyncpointreached, istemporder;
} xo_order_t;
typedef unsigned char (*xo_defo_t)(xo_order_t *result, unsigned long long controllable);
typedef unsigned int (*xo_ords_t)(xo_order_t *result, unsigned int resultlen, unsigned long long controllable);
static struct {
    xo_defo_t defo;
    xo_ords_t ords;
    int state[2];
    unsigned long long id[XO_OSH_MAX];
    char def[XO_OSH_MAX][48];
    char dflt[XO_OSH_MAX][48];
    int n;
    LONG64 swapped;
} g_osh;
static const char *osh_def(unsigned long long id, int dflt)
{
    int i;
    for (i = 0; i < g_osh.n; i++)
        if (g_osh.id[i] == id) return (dflt && g_osh.dflt[i][0]) ? g_osh.dflt[i] : g_osh.def[i];
    return NULL;
}
static void osh_fix(xo_order_t *o, unsigned long long id, int dflt)
{
    const char *d;
    if (!o || g_osh.n == 0) return;
    __try {
        if (!o->orderdef || strcmp(o->orderdef, "MPTPuppet") != 0) return;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    d = osh_def(id, dflt);
    if (d && d[0]) {
        o->orderdef = d;
        g_osh.swapped++;
    }
}
static unsigned char osh_defo(xo_order_t *r, unsigned long long id)
{
    unsigned char ok = g_osh.defo(r, id);
    if (ok) osh_fix(r, id, 1);
    return ok;
}
static unsigned int osh_ords(xo_order_t *r, unsigned int len, unsigned long long id)
{
    unsigned int n = g_osh.ords(r, len, id), i;
    if (r) for (i = 0; i < n && i < len; i++) osh_fix(&r[i], id, 0);
    return n;
}
static int l_ordshow_install(lua_State *L)
{
    static const char *const names[2] = { "GetDefaultOrder", "GetOrders" };
    void *const hooks[2] = { (void *)osh_defo, (void *)osh_ords };
    HMODULE exe = GetModuleHandleA(NULL);
    int k, n = 0;
    for (k = 0; k < 2; k++) {
        if (!g_osh.state[k]) {
            unsigned char *at = exe ? (unsigned char *)GetProcAddress(exe, names[k]) : NULL;
            int head = at ? hook_head(at) : 0;
            void *tr = head ? frz_patch(at, head, hooks[k]) : NULL;
            if (k == 0) g_osh.defo = (xo_defo_t)tr; else g_osh.ords = (xo_ords_t)tr;
            g_osh.state[k] = tr ? 1 : -1;
        }
        n += g_osh.state[k] == 1;
    }
    lua_pushinteger(L, n);
    lua_pushinteger(L, 2);
    return 2;
}
static void osh_put(int i, const char *d, const char *f)
{
    strncpy_s(g_osh.def[i], sizeof g_osh.def[i], d, _TRUNCATE);
    g_osh.def[i][sizeof g_osh.def[i] - 1] = 0;
    strncpy_s(g_osh.dflt[i], sizeof g_osh.dflt[i], f ? f : "", _TRUNCATE);
    g_osh.dflt[i][sizeof g_osh.dflt[i] - 1] = 0;
}
static int l_ordshow_set(lua_State *L)
{
    unsigned long long id = (unsigned long long)lua_tonumber(L, 1);
    const char *d = lua_tolstring(L, 2, NULL);
    const char *f = lua_type(L, 3) == XO_LUA_TSTRING ? lua_tolstring(L, 3, NULL) : NULL;
    int i;
    for (i = 0; i < g_osh.n; i++) {
        if (g_osh.id[i] == id) {
            if (!d || !d[0]) {
                g_osh.n--;
                g_osh.id[i] = g_osh.id[g_osh.n];
                memcpy(g_osh.def[i], g_osh.def[g_osh.n], sizeof g_osh.def[i]);
                memcpy(g_osh.dflt[i], g_osh.dflt[g_osh.n], sizeof g_osh.dflt[i]);
            } else {
                osh_put(i, d, f);
            }
            lua_pushinteger(L, g_osh.n);
            return 1;
        }
    }
    if (d && d[0] && g_osh.n < XO_OSH_MAX) {
        g_osh.id[g_osh.n] = id;
        osh_put(g_osh.n, d, f);
        g_osh.n++;
    }
    lua_pushinteger(L, g_osh.n);
    return 1;
}
static int l_ordshow_clear(lua_State *L)
{
    g_osh.n = 0;
    (void)L;
    return 0;
}
static int l_ordshow_status(lua_State *L)
{
    lua_pushinteger(L, (g_osh.state[0] == 1) + (g_osh.state[1] == 1));
    lua_pushinteger(L, g_osh.n);
    lua_pushinteger(L, (lua_Integer)g_osh.swapped);
    return 3;
}
XO_API int xo_ordshow_test(const char *exepath, char *out, int outlen)
{
    static const char *const names[2] = { "GetDefaultOrder", "GetOrders" };
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    xo_order_t a = { 0 }, b = { 0 }, c = { 0 }, d = { 0 };
    int k, heads[2] = { 0, 0 }, ok;
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    for (k = 0; k < 2; k++) {
        const unsigned char *f = (const unsigned char *)GetProcAddress(m, names[k]);
        heads[k] = f ? hook_head(f) : 0;
    }
    g_osh.n = 1;
    g_osh.id[0] = 77;
    strncpy_s(g_osh.def[0], sizeof g_osh.def[0], "Wait", _TRUNCATE);
    strncpy_s(g_osh.dflt[0], sizeof g_osh.dflt[0], "Patrol", _TRUNCATE);
    a.orderdef = "MPTPuppet";
    b.orderdef = "MPTPuppet";
    c.orderdef = "TradeRoutine";
    d.orderdef = "MPTPuppet";
    osh_fix(&a, 77, 0);
    osh_fix(&b, 78, 0);
    osh_fix(&c, 77, 0);
    osh_fix(&d, 77, 1);
    g_osh.n = 0;
    g_osh.swapped = 0;
    ok = heads[0] && heads[1] && strcmp(a.orderdef, "Wait") == 0 && strcmp(b.orderdef, "MPTPuppet") == 0 &&
         strcmp(c.orderdef, "TradeRoutine") == 0 && strcmp(d.orderdef, "Patrol") == 0;
    _snprintf_s(out, outlen, _TRUNCATE, "GetDefaultOrder head %d, GetOrders head %d; named puppet %s, other ship %s, other order %s, default %s",
                heads[0], heads[1], a.orderdef, b.orderdef, c.orderdef, d.orderdef);
    return ok;
}

static int l_fwd_install(lua_State *L)
{
    lua_pushinteger(L, xo_fwd_install());
    lua_pushinteger(L, XO_FWD_N);
    return 2;
}
static int l_fwd_on(lua_State *L)
{
    int on = lua_gettop(L) >= 1 ? (int)lua_tonumber(L, 1) : -1;
    LONG was = g_fwd_on;
    if (on >= 0) InterlockedExchange(&g_fwd_on, on ? 1 : 0);
    lua_pushboolean(L, was != 0);
    return 1;
}
static int l_fwd_hold(lua_State *L)
{
    fwd_set(lua_id_at(L, 1), lua_toboolean(L, 2));
    lua_pushinteger(L, (lua_Integer)g_fwd_held_n);
    return 1;
}
static int l_fwd_clear(lua_State *L)
{
    memset(g_fwd_set, 0, sizeof g_fwd_set);
    InterlockedExchange(&g_fwd_held_n, 0);
    (void)L;
    return 0;
}
static int l_fwd_take(lua_State *L)
{
    static LONG seen_dropped;
    LONG d = g_fwd_dropped;
    int n = 0;
    if (g_fwd_head == g_fwd_tail && d == seen_dropped) {
        lua_pushnil(L);
        lua_pushinteger(L, 0);
        return 2;
    }
    if (InterlockedCompareExchange(&g_fwd_busy, 1, 0) != 0) {
        lua_createtable(L, 0, 0);
        lua_pushinteger(L, 0);
        return 2;
    }
    lua_createtable(L, (int)(g_fwd_head - g_fwd_tail), 0);
    while (g_fwd_tail < g_fwd_head) {
        const xo_fwd_ev *e = &g_fwd_ring[g_fwd_tail % XO_FWD_RING];
        const char *kinds = XO_FWD_KINDS[e->fn];
        int i;
        char mode[2] = { XO_FWD_MODE[e->fn], 0 };
        lua_createtable(L, e->nv, 5);
        lua_pushinteger(L, (lua_Integer)e->seq);
        lua_setfield(L, -2, "seq");
        set_str(L, "fn", XO_FWD_NAMES[e->fn]);
        set_str(L, "kinds", kinds);
        set_str(L, "mode", mode);
        set_num(L, "time", e->time);
        if (e->j) {
            lua_pushboolean(L, 1);
            lua_setfield(L, -2, "journal");
        }
        for (i = 0; i < e->nv; i++) {
            switch (kinds[i]) {
            case 'b': lua_pushboolean(L, e->v[i].u != 0); break;
            case 'u': case 'F': lua_pushnumber(L, (double)e->v[i].u); break;
            case 'w': lua_pushstring(L, e->w); break;
            case 'i': lua_pushnumber(L, (double)(long long)e->v[i].u); break;
            case 'f': case 'd': lua_pushnumber(L, e->v[i].d); break;
            default: lua_pushstring(L, e->s[i]); break;
            }
            lua_rawseti(L, -2, i + 1);
        }
        lua_rawseti(L, -2, ++n);
        InterlockedIncrement(&g_fwd_tail);
    }
    InterlockedExchange(&g_fwd_busy, 0);
    lua_pushinteger(L, (lua_Integer)(d - seen_dropped));
    seen_dropped = d;
    return 2;
}
static int l_fwd_status(lua_State *L)
{
    char why[600];
    int k, n = 0, len = 0;
    why[0] = 0;
    for (k = 0; k < XO_FWD_N; k++) {
        if (g_fwd.state[k] == 1) { n++; continue; }
        if (len >= 0 && len < (int)sizeof why - 40)
            len += _snprintf_s(why + len, sizeof why - len, _TRUNCATE, "%s%s", len ? " " : "not hooked: ", XO_FWD_NAMES[k]);
    }
    lua_pushinteger(L, n);
    lua_pushinteger(L, (lua_Integer)g_fwd_held_n);
    lua_pushinteger(L, (lua_Integer)g_fwd_recorded);
    lua_pushinteger(L, (lua_Integer)g_fwd_dropped);
    lua_pushboolean(L, g_fwd_on != 0);
    lua_pushstring(L, n == XO_FWD_N ? "all hooked" : why);
    return 6;
}

static volatile LONG g_fwd_test_calls;
static void fwd_test_stance(xo_u64 ship, const char *stance) { (void)ship; (void)stance; InterlockedIncrement(&g_fwd_test_calls); }
static void fwd_test_wsys(xo_u64 ship, size_t idx, unsigned char def, const xo_wsys *w, unsigned int n)
{
    (void)ship; (void)idx; (void)def; (void)w; (void)n;
    InterlockedIncrement(&g_fwd_test_calls);
}
static void fwd_test_rmfu(xo_u64 fu) { (void)fu; InterlockedIncrement(&g_fwd_test_calls); }
static xo_u64 fwd_test_fulead(xo_u64 fu) { return fu == 555 ? 777001 : 0; }
static int fwd_index(const char *name)
{
    int k;
    for (k = 0; k < XO_FWD_N && strcmp(XO_FWD_NAMES[k], name) != 0; k++) {}
    return k < XO_FWD_N ? k : -1;
}
XO_API int xo_fwd_selftest(char *out, int outlen)
{
    int k = fwd_index("SetShipStance"), kw = fwd_index("SetAllowedWeaponSystems"), kf = fwd_index("RemoveFleetUnit"), ok;
    LONG c0, r0, on0 = g_fwd_on;
    void *orig0, *origw, *origf;
    xo_fulead_t lead0 = g_fwd_fulead;
    xo_wsys ws[3] = { { "primary", "Primary", 1 }, { "secondary", "Secondary", 0 }, { "missile", "Missiles", 1 } };
    char wtext[XO_FWD_WTEXT] = "", modes[4] = "";
    if (k < 0 || kw < 0 || kf < 0) {
        _snprintf_s(out, outlen, _TRUNCATE, "SetShipStance, SetAllowedWeaponSystems or RemoveFleetUnit isn't in the list");
        return 0;
    }
    orig0 = g_fwd.orig[k];
    origw = g_fwd.orig[kw];
    origf = g_fwd.orig[kf];
    g_fwd.orig[k] = (void *)fwd_test_stance;
    g_fwd.orig[kw] = (void *)fwd_test_wsys;
    g_fwd.orig[kf] = (void *)fwd_test_rmfu;
    g_fwd_fulead = fwd_test_fulead;
    InterlockedExchange(&g_fwd_on, 1);
    fwd_set(777001, 1);
    c0 = g_fwd_test_calls;
    r0 = g_fwd_recorded;
    ((void (*)(xo_u64, const char *))XO_FWD_HOOKS[k])(777002, "aggressive");
    ((void (*)(xo_u64, const char *))XO_FWD_HOOKS[k])(777001, "defensive");
    ok = g_fwd_test_calls == c0 + 2 && g_fwd_recorded == r0 + 1 && g_fwd_head > g_fwd_tail;
    if (ok) {
        const xo_fwd_ev *e = &g_fwd_ring[(g_fwd_head - 1) % XO_FWD_RING];
        ok = e->fn == k && e->v[0].u == 777001 && strcmp(e->s[1], "defensive") == 0;
    }
    ((void (*)(xo_u64, size_t, unsigned char, const xo_wsys *, unsigned int))XO_FWD_HOOKS[kw])(777001, 2, 0, ws, 3);
    if (ok) {
        const xo_fwd_ev *e = &g_fwd_ring[(g_fwd_head - 1) % XO_FWD_RING];
        strncpy_s(wtext, sizeof wtext, e->w, _TRUNCATE);
        ok = e->fn == kw && e->v[1].u == 2 && e->v[4].u == 3 && strcmp(e->w, "primary:1;secondary:0;missile:1;") == 0
            && g_fwd_test_calls == c0 + 3 && !e->j;
    }
    ((void (*)(xo_u64, size_t, unsigned char, const xo_wsys *, unsigned int))XO_FWD_HOOKS[kw])(777003, 1, 1, ws, 1);
    if (ok) {
        const xo_fwd_ev *e = &g_fwd_ring[(g_fwd_head - 1) % XO_FWD_RING];
        ok = e->fn == kw && e->j == 1 && e->v[0].u == 777003 && strcmp(e->w, "primary:1;") == 0
            && g_fwd_test_calls == c0 + 4 && XO_FWD_JOURNAL[kw] == 'j' && XO_FWD_JOURNAL[k] == '-';
    }
    ((void (*)(xo_u64))XO_FWD_HOOKS[kf])(556);
    ((void (*)(xo_u64))XO_FWD_HOOKS[kf])(555);
    if (ok) {
        const xo_fwd_ev *e = &g_fwd_ring[(g_fwd_head - 1) % XO_FWD_RING];
        ok = e->fn == kf && e->v[0].u == 555 && !e->j && g_fwd_test_calls == c0 + 5 && g_fwd_recorded == r0 + 5;
    }
    modes[0] = XO_FWD_MODE[k];
    modes[1] = XO_FWD_MODE[kw];
    modes[2] = XO_FWD_MODE[kf];
    ok = ok && strcmp(modes, "ssd") == 0;
    fwd_set(777001, 0);
    ok = ok && !fwd_held(777001) && !fwd_held_fu(555);
    g_fwd.orig[k] = orig0;
    g_fwd.orig[kw] = origw;
    g_fwd.orig[kf] = origf;
    g_fwd_fulead = lead0;
    InterlockedExchange(&g_fwd_on, on0);
    _snprintf_s(out, outlen, _TRUNCATE, "%d hooks generated; recorded %d (the held calls, one journal entry and the fleet unit not held), made %d (all but the held fleet unit's); "
                "weapon systems \"%s\"; modes %s", XO_FWD_N, (int)(g_fwd_recorded - r0), (int)(g_fwd_test_calls - c0), wtext, modes);
    return ok;
}
XO_API int xo_fwd_test(const char *exepath, char *out, int outlen)
{
    HMODULE m = LoadLibraryExA(exepath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    int k, j, len, hookable = 0;
    char bad[400] = "", shared[400] = "";
    if (!m) {
        _snprintf_s(out, outlen, _TRUNCATE, "can't map %s (%lu)", exepath, (unsigned long)GetLastError());
        return 0;
    }
    for (k = 0; k < XO_FWD_N; k++) {
        const unsigned char *f = (const unsigned char *)GetProcAddress(m, XO_FWD_NAMES[k]);
        int head = f ? hook_head(f) : 0;
        if (head) hookable++;
        else _snprintf_s(bad + strlen(bad), sizeof bad - strlen(bad), _TRUNCATE, " %s", XO_FWD_NAMES[k]);
        for (j = 0; j < XO_ORD_EXPORTS; j++)
            if (strcmp(XO_ORD_DEFS[j].name, XO_FWD_NAMES[k]) == 0)
                _snprintf_s(shared + strlen(shared), sizeof shared - strlen(shared), _TRUNCATE, " %s", XO_FWD_NAMES[k]);
    }
    len = _snprintf_s(out, outlen, _TRUNCATE, "hookable %d of %d%s%s; hooked by the order watch too:%s", hookable, XO_FWD_N,
                      bad[0] ? "; not:" : "", bad, shared[0] ? shared : " none");
    (void)len;
    return hookable == XO_FWD_N;
}
static int l_fwd_pass(lua_State *L)
{
    if (lua_toboolean(L, 1)) InterlockedIncrement(&g_fwd_pass);
    else if (g_fwd_pass > 0) InterlockedDecrement(&g_fwd_pass);
    lua_pushinteger(L, (lua_Integer)g_fwd_pass);
    return 1;
}
static int l_fwd_protos(lua_State *L)
{
    int k;
    lua_createtable(L, XO_FWD_N, 0);
    for (k = 0; k < XO_FWD_N; k++) {
        lua_pushstring(L, XO_FWD_PROTOS[k]);
        lua_rawseti(L, -2, k + 1);
    }
    return 1;
}
static int l_fwd_selftest(lua_State *L)
{
    char text[600];
    int ok = xo_fwd_selftest(text, sizeof text);
    lua_pushboolean(L, ok);
    lua_pushstring(L, text);
    return 2;
}

static const luaL_Reg l_funcs[] = {
    {"births_arm", l_births_arm},
    {"births_take", l_births_take},
    {"births_status", l_births_status},
    {"offers_install", l_offers_install},
    {"offers_hold", l_offers_hold},
    {"nodmg_set", l_nodmg_set},
    {"attacked", l_attacked},
    {"attacked_count", l_attacked_count},
    {"nodmg_clear", l_nodmg_clear},
    {"nodmg_events", l_nodmg_events},
    {"nodmg_status", l_nodmg_status},
    {"offers_pass", l_offers_pass},
    {"offers_clear", l_offers_clear},
    {"offers_status", l_offers_status},
    {"freeze", l_freeze},
    {"freeze_status", l_freeze_status},
    {"freeze_selftest", l_freeze_selftest},
    {"orders_hook", l_orders_hook},
    {"orders_watch", l_orders_watch},
    {"orders_take", l_orders_take},
    {"orders_status", l_orders_status},
    {"orders_selftest", l_orders_selftest},
    {"orders_probe", l_orders_probe},
    {"lists_install", l_lists_install},
    {"lists_hide", l_lists_hide},
    {"lists_raw", l_lists_raw},
    {"lists_clear", l_lists_clear},
    {"lists_status", l_lists_status},
    {"ordshow_install", l_ordshow_install},
    {"ordshow_set", l_ordshow_set},
    {"ordshow_clear", l_ordshow_clear},
    {"ordshow_status", l_ordshow_status},
    {"fwd_install", l_fwd_install},
    {"fwd_on", l_fwd_on},
    {"fwd_hold", l_fwd_hold},
    {"fwd_clear", l_fwd_clear},
    {"fwd_take", l_fwd_take},
    {"fwd_status", l_fwd_status},
    {"fwd_pass", l_fwd_pass},
    {"fwd_protos", l_fwd_protos},
    {"fwd_selftest", l_fwd_selftest},
    {"turret_target", l_turret_target},
    {"turret_set", l_turret_set},
    {"turret_follow", l_turret_follow},
    {"turret_status", l_turret_status},
    {"beat", l_beat},
    {"clock", l_clock},
    {"dump_now", l_dump_now},
    {"dump_dir", l_dump_dir},
    {"replaying", l_replaying},
    {"watch_owner", l_watch_owner},
    {"set_idcode", l_set_idcode},
    {"dock_allow", l_dock_allow},
    {"dock_status", l_dock_status},
    {"saves", l_saves},
    {"chain_check", l_chain_check},
    {"chain_selftest", l_chain_selftest},
    {"save_guard", l_save_guard},
    {"save_guard_mark", l_save_guard_mark},
    {"frame_gate", l_frame_gate},
    {"keys_block", l_keys_block},
    {"keys_status", l_keys_status},
    {"keys_selftest", l_keys_selftest},
    {"guards_selftest", l_guards_selftest},
    {"kill_by", l_kill_by},
    {"set_sector_pos", l_set_sector_pos},
    {"setpos_state", l_setpos_state},
    {"faction_illegal", l_faction_illegal},
    {"illegal_status", l_illegal_status},
    {"owner_status", l_owner_status},
    {"owner_begin", l_owner_begin},
    {"owner_end", l_owner_end},
    {"open", l_open},
    {"read", l_read},
    {"write", l_write},
    {"close", l_close},
    {"pending", l_pending},
    {"queued", l_queued},
    {"write_limit", l_write_limit},
    {"version", l_version},
    {"cmdline", l_cmdline},
    {NULL, NULL},
};

XO_API int luaopen_x4online_pipe(lua_State *L)
{
    dumps_install();
    svg_install();
    dock_clear();
    lua_createtable(L, 0, 30);
    luaL_setfuncs(L, l_funcs, 0);
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) g_self = inst;
    if (reason == DLL_PROCESS_DETACH) {
        int i;
        xo_owner_end();
        for (i = 0; i < XO_SLOTS; i++) xo_close(i);
    }
    return TRUE;
}
