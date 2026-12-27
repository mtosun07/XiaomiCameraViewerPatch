#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include "download.h"
#include <stdlib.h>
#include <string.h>

#define MAX_SESSIONS  32
#define MAX_CAMERAS   32
#define MAX_WAITING   4                    /* requests of the app that wait for a file to end */
#define MAX_REQUEST   64
#define MAX_LIST      (4u << 20)
#define MAX_FILE      (128u << 20)
#define MAX_BLIND     (32u << 20)          /* the same if the camera does not say how long the file is */
#define MAX_TRIES     3
#define MAX_DROPS     10                   /* lost connections during one clip that do not count as tries */
#define CMD_FILE      1u
#define CMD_LIST      6u
#define MIN_START     1577836800u          /* 2020-01-01 */

/* Times in ms. The tests shorten them. */
#ifndef T_NO_REPLY
#define T_NO_REPLY    20000                /* no answer to a request */
#define T_IDLE        5000                 /* a reply that went quiet has ended */
#define T_RETRY       5000                 /* pause after a failed try */
#define T_SPACE       5000                 /* first look for new space on a full disk */
#define T_LATE        60000                /* time for a reply that is overdue */
#define T_FILE        (15 * 60 * 1000)     /* for one file. The slowest camera took 31 seconds for a minute of video */
#define T_CHECKED     30000                /* what was seen of the target is true for so long */
#endif
#ifndef T_LIST
#define T_LIST        100000               /* list refresh when the app does not ask, e.g. for a hidden cell */
#endif
#define MAX_SPACE     (30 * 60 * 1000)     /* the longest time between two looks */
#define SPARE         (100u << 20)         /* stays free on the disk */
#define UNSEEN        (16u << 20)          /* room for a file of a camera that has not sent any yet: a minute of video has 4 to 7 MB */

#ifdef DL_TEST                              /* the tests have a disk of their own */
BOOL dl_test_write(HANDLE f, const void *p, DWORD n, DWORD *done);
ULONGLONG dl_test_free(const WCHAR *path);
int dl_test_gone(const WCHAR *path);
void *dl_test_grow(void *p, size_t n);
DWORD dl_test_list_ms(void);
#define write_file(f, p, n, done) dl_test_write(f, p, n, done)
#define free_space dl_test_free
#define root_gone dl_test_gone
#define grow dl_test_grow
#define flush_file(f) 0                     /* a slow disk would take longer than the short times of the tests */
#define list_age() dl_test_list_ms()
#else
#define write_file(f, p, n, done) WriteFile(f, p, n, done, NULL)
#define flush_file(f) dl_flush(f)
#define grow realloc
#define list_age() ((DWORD)T_LIST)
static ULONGLONG free_space(const WCHAR *path)
{
    WCHAR root[MAX_PATH];
    ULARGE_INTEGER n;
    return GetVolumePathNameW(path, root, MAX_PATH) && GetDiskFreeSpaceExW(root, &n, NULL, NULL) ? n.QuadPart : ~0ull;
}
/* The drive or network share is not there, e.g. unplugged, or a cloud drive that has not started yet. */
static int root_gone(const WCHAR *path)
{
    WCHAR root[MAX_PATH];
    unsigned n = 0, slashes = 0, want = !_wcsnicmp(path, L"\\\\?\\UNC\\", 8) ? 6 : path[0] == L'\\' ? 4 : 1;
    while (path[n] && n < MAX_PATH - 1 && slashes < want) { root[n] = path[n]; if (path[n++] == L'\\') slashes++; }
    root[n] = 0;
    return slashes == want && GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES && GetLastError() != ERROR_ACCESS_DENIED;
}
#endif

typedef struct { BYTE *p; unsigned n, cap; } buf_t;

typedef struct { char did[DL_ID_LEN], model[DL_ID_LEN]; WCHAR name[DL_NAME_LEN]; dl_clip *clips; unsigned count, list; DWORD largest; } camera_t;      /* largest: file that came from it */

typedef struct {
    dl_job j;
    WCHAR *path;
    int   tries, drops;
    DWORD not_before;
    int   delayed;
    int   checked;                         /* the target can be written to; seen at that time */
    DWORD checked_tick;
    int   ignored;                         /* the camera did not answer a request for it */
} job_t;

typedef struct {
    void *handle;                          /* NULL: free */
    camera_t *cam;
    int   ready;                           /* the file channel has worked since the last connection */
    int   listed;                          /* a whole list has come since the last connection */
    unsigned closing;                      /* the app closes it: the number that dl_closing gave */
    CRITICAL_SECTION send_cs;              /* taken before g_cs, never after */

    /* a request of the app and its reply, or our own list request */
    int   app_busy, app_replied, app_own;
    DWORD app_cmd, app_tick;
    int   list_on;
    DWORD list_want;
    buf_t list;
    DWORD list_tick;                       /* last whole list on this session, or when it became ready */
    int   list_tried;                      /* a list was requested here since the last whole one */
    DWORD list_tried_tick;
    struct { BYTE data[MAX_REQUEST]; unsigned len; } waiting[MAX_WAITING];
    int   waiting_n;

    /* our file request and its reply */
    enum { F_NONE, F_ASKED, F_RECEIVING, F_COMPLETE } file;
    unsigned job;                          /* 0: cancelled, the data is thrown away */
    int   used;                            /* a file was requested on this session */
    DWORD file_since, file_tick, want, got;    /* since the request; got counts the word in front of the video too */
    BYTE  first[4];
    unsigned lead;                         /* length of that word: 4, or 0 if there is none */
    buf_t data;
    int   too_large;                       /* 2: no memory for it now */
    int   late;                            /* 1: a reply is overdue and can still come; 2: it is coming, and thrown away; 3: overdue for too long */
    DWORD late_tick;
    int   hold;                            /* a send failed: a short pause */
    DWORD hold_tick;
} session_t;

static CRITICAL_SECTION g_cs;
static INIT_ONCE g_cs_once = INIT_ONCE_STATIC_INIT;
static session_t g_sessions[MAX_SESSIONS];
static camera_t g_cameras[MAX_CAMERAS];
static unsigned g_camera_n;
static job_t *g_jobs;
static unsigned g_job_n, g_job_cap, g_next_id = 1;
static dl_send_fn g_send;
static HANDLE g_wake;

/* 1: the disk is full, 2: the drive is gone. Nothing is asked for until that is over. The space that Windows reports can
 * be wrong, e.g. for a cloud drive, so the time to the next try doubles while saving fails. */
static int g_full;
static WCHAR *g_full_path;
static ULONGLONG g_full_size;
static DWORD g_full_tick, g_full_wait = T_SPACE;

static volatile LONG g_version;

static BOOL CALLBACK init_cs(PINIT_ONCE once, void *arg, void **ctx)
{
    (void)once; (void)arg; (void)ctx;
    InitializeCriticalSection(&g_cs);
    return TRUE;
}
/* The window runs from the start of the app, which first uses libmiss.dll, and so dl_start, later. */
static void enter(void)
{
    InitOnceExecuteOnce(&g_cs_once, init_cs, NULL, NULL);
    EnterCriticalSection(&g_cs);
}

static void changed(void) { InterlockedIncrement(&g_version); }
static DWORD u32(const BYTE *p) { DWORD v; memcpy(&v, p, 4); return v; }
static void copy_id(char *to, const char *from) { strncpy(to, from, DL_ID_LEN - 1); to[DL_ID_LEN - 1] = 0; }

static int buf_room(buf_t *b, unsigned cap)
{
    BYTE *q = (BYTE *)grow(b->p, cap);
    if (!q) return 0;
    b->p = q; b->cap = cap;
    return 1;
}
static int buf_add(buf_t *b, const BYTE *p, unsigned n, unsigned limit)
{
    if (n > limit || b->n > limit - n) return 0;
    if (b->n + n > b->cap) {
        unsigned cap = b->cap ? b->cap : 65536;
        while (cap < b->n + n) cap *= 2;
        if (!buf_room(b, cap < limit ? cap : limit)) return 0;
    }
    memcpy(b->p + b->n, p, n);
    b->n += n;
    return 1;
}
static void buf_free(buf_t *b) { free(b->p); memset(b, 0, sizeof *b); }

/* ---- lookups (g_cs held) ----------------------------------------------- */

static session_t *find_session(void *handle)
{
    int i;
    if (handle) for (i = 0; i < MAX_SESSIONS; i++) if (g_sessions[i].handle == handle) return &g_sessions[i];
    return NULL;
}

static camera_t *find_camera(const char *did)
{
    unsigned i;
    for (i = 0; i < g_camera_n; i++) if (!strcmp(g_cameras[i].did, did)) return &g_cameras[i];
    return NULL;
}

static job_t *find_job(unsigned id)
{
    unsigned a = 0, b = g_job_n;                           /* the IDs ascend */
    while (a < b) {
        unsigned m = a + (b - a) / 2;
        if (g_jobs[m].j.id == id) return &g_jobs[m];
        if (g_jobs[m].j.id < id) a = m + 1; else b = m;
    }
    return NULL;
}

/* ---- jobs (g_cs held) --------------------------------------------------- */

static void end_job(job_t *k, dl_state state, dl_error error, DWORD os_error)
{
    k->j.state = state; k->j.error = error; k->j.os_error = os_error;
    changed();
}

/* The transfer did not work out: try again later, or give up. */
static void retry_job(job_t *k, dl_error error)
{
    if (k->tries >= MAX_TRIES) { end_job(k, DL_FAILED, error, 0); return; }
    k->j.state = DL_QUEUED; k->j.error = error; k->j.received = 0; k->checked = 0;
    k->delayed = 1; k->not_before = GetTickCount() + T_RETRY;
    changed();
}

#define PREVIEW 2                          /* of "first": goes to another folder, so a full disk of the others does not hold it up */

/* In the order they were added, those with a higher rank before the others. One that the camera did not answer goes last,
 * so that it does not hold up the rest again and again. */
static int rank(const job_t *k) { return k->j.first == PREVIEW ? 3 : k->ignored ? 0 : k->j.first ? 2 : 1; }
static job_t *next_job(const char *did)
{
    job_t *best = NULL;
    unsigned i;
    DWORD now = GetTickCount();
    for (i = 0; i < g_job_n; i++) {
        job_t *k = &g_jobs[i];
        if (k->j.state != DL_QUEUED || strcmp(k->j.did, did)) continue;
        if (g_full && k->j.first != PREVIEW) continue;
        if (k->delayed && (LONG)(now - k->not_before) < 0) continue;
        if (!best || rank(k) > rank(best)) best = k;
    }
    return best;
}

static int is_checked(const job_t *k) { return k->checked && GetTickCount() - k->checked_tick <= T_CHECKED; }

/* How long the file will be, more or less. */
static DWORD expected(const job_t *k)
{
    const camera_t *c = find_camera(k->j.did);
    return k->j.size && k->j.size <= MAX_FILE ? k->j.size : c && c->largest ? c->largest : UNSEEN;
}

/* Free space for this job, with what is coming in for the others. A preview goes to another folder, which has its own rules. */
static ULONGLONG space_for(const job_t *k)
{
    ULONGLONG n;
    int i;
    if (k->j.first == PREVIEW) return 0;
    n = (ULONGLONG)SPARE + expected(k);
    for (i = 0; i < MAX_SESSIONS; i++) {
        const job_t *other = g_sessions[i].file == F_NONE ? NULL : find_job(g_sessions[i].job);
        if (other && other->j.first != PREVIEW) n += expected(other);
    }
    return n;
}

/* ---- sessions (g_cs held) ----------------------------------------------- */

static void end_file(session_t *s)
{
    s->file = F_NONE; s->job = 0; s->want = s->got = s->lead = 0; s->too_large = 0;
    buf_free(&s->data);
}

/* Nothing more is asked for on this connection. */
static void drop_file(session_t *s)
{
    job_t *k = s->file == F_NONE ? NULL : find_job(s->job);
    if (k) {
        if (++k->drops < MAX_DROPS) k->tries--;            /* seldom the fault of the clip */
        retry_job(k, DL_E_INCOMPLETE);
    }
    end_file(s);
    s->late = s->hold = s->waiting_n = s->ready = s->listed = s->list_tried = 0;
    changed();
}

static void drop_connection(session_t *s)
{
    drop_file(s);
    buf_free(&s->list);
    s->list_on = s->app_busy = s->app_replied = s->app_own = 0;
}

static void release(session_t *s)
{
    drop_connection(s);
    s->handle = NULL; s->cam = NULL; s->closing = s->used = 0;
}

/* ---- list of recordings (g_cs held) ------------------------------------- */

static int __cdecl by_start(const void *a, const void *b)
{
    DWORD x = ((const dl_clip *)a)->start, y = ((const dl_clip *)b)->start;
    return x < y ? -1 : x > y;
}

/* The payload is one zero word, then 8-byte entries: start time, length and flags. */
static void list_done(session_t *s, int whole)
{
    unsigned i, n = 0, m = 0, total = s->list.n > 4 ? (s->list.n - 4) / 8 : 0;
    dl_clip *c = s->closing ? NULL : (dl_clip *)malloc((total + 1) * sizeof *c);       /* there can be a newer list from the next session */

    if (c) {
        for (i = 0; i < total; i++) {
            DWORD start = u32(s->list.p + 4 + i * 8), word = u32(s->list.p + 8 + i * 8);
            /* The app does not show entries of kind 1 either. */
            if (start < MIN_START || word >> 24 == 1 || !(word & 0xFF)) continue;
            c[n].start = start; c[n++].seconds = word & 0xFF;
        }
        qsort(c, n, sizeof *c, by_start);
        for (i = 0; i < n; i++) if (!m || c[m - 1].start != c[i].start) c[m++] = c[i];
        if (m != s->cam->count || (m && memcmp(c, s->cam->clips, m * sizeof *c))) s->cam->list++;
        free(s->cam->clips);
        s->cam->clips = c; s->cam->count = m;
        if (whole) {
            int k;
            DWORD now = GetTickCount();
            s->listed = 1;
            for (k = 0; k < MAX_SESSIONS; k++)
                if (g_sessions[k].handle && !g_sessions[k].closing && g_sessions[k].cam == s->cam) {
                    g_sessions[k].list_tick = now;
                    g_sessions[k].list_tried = 0;
                }
        }
        changed();
    }
    s->list_on = s->app_busy = s->app_own = 0;
    buf_free(&s->list);
}

/* A chunk of a reply to the app, or to our own list request. Returns 1 if the app must not see it. */
static int app_chunk(session_t *s, const BYTE *d, unsigned n)
{
    int own;
    DWORD now;
    if (!s->app_busy) return s->used;                      /* leftovers of a file */
    own = s->app_own;
    if (!s->app_replied) {
        /* A file that ended early can still send data; the app would take it for its reply. */
        if (s->used && (n < 8 || u32(d) != s->app_cmd)) return 1;
        s->app_replied = 1;
        if (n >= 8 && u32(d) == CMD_LIST) {
            s->list_want = u32(d + 4);
            s->list_on = s->list_want <= MAX_LIST;
            d += 8; n -= 8;
        }
    }
    now = GetTickCount();
    s->app_tick = now;
    if (!s->closing && !s->ready) { s->ready = 1; s->list_tick = now; }
    if (s->list_on) {
        if (!buf_add(&s->list, d, n, MAX_LIST + 4096)) { s->list_on = 0; buf_free(&s->list); }
        else if (s->list.n >= s->list_want + 4) { list_done(s, 1); SetEvent(g_wake); }
    }
    return own;
}

/* ---- file replies (g_cs held) ------------------------------------------- */

/* Like in a list, a zero word comes before the data, and the declared length leaves it out. */
static void file_chunk(session_t *s, const BYTE *d, unsigned n)
{
    job_t *k;
    unsigned i, total, most;

    if (s->file == F_ASKED) {
        if (n < 8 || u32(d) != CMD_FILE) return;
        s->want = u32(d + 4);                              /* some models may send 0 */
        s->file = F_RECEIVING;
        d += 8; n -= 8;
        if (s->want > MAX_FILE) s->too_large = 1;
        else if (s->want && s->job && !buf_room(&s->data, s->want + 4)) s->too_large = 2;
    }
    s->file_tick = GetTickCount();
    for (i = 0; i < n && s->got + i < 4; i++) s->first[s->got + i] = d[i];
    if (s->got < 4 && s->got + n >= 4) s->lead = u32(s->first) ? 0 : 4;
    total = s->want + s->lead;
    if (s->want && s->got + n >= 4 && n > total - s->got) n = total - s->got;
    most = (s->want ? s->want : MAX_BLIND) + 4;
    if (s->job && !s->too_large && !buf_add(&s->data, d, n, most)) s->too_large = n > most || s->data.n > most - n ? 1 : 2;
    if (!s->job || s->too_large) buf_free(&s->data);
    s->got += n;
    if ((k = find_job(s->job)) != NULL) { k->j.received = s->got - s->lead; k->j.size = s->want; k->ignored = 0; changed(); }
    if (s->want && s->got >= 4 && s->got >= total) { s->file = F_COMPLETE; SetEvent(g_wake); }
}

/* A file that ends inside one of its parts. */
static int cut_short(const BYTE *p, unsigned n)
{
    unsigned i = 0;
    while (n - i >= 8) {
        unsigned long long size = (unsigned)p[i] << 24 | p[i + 1] << 16 | p[i + 2] << 8 | p[i + 3];
        int k;
        if (size == 1 && n - i >= 16) for (size = 0, k = 8; k < 16; k++) size = size << 8 | p[i + k];
        if (size < 8) return 0;                            /* 0: up to the end */
        if (size > n - i) return 1;
        i += (unsigned)size;
    }
    return 0;
}

/* ---- saving (no lock held) ----------------------------------------------- */

static void make_folders(WCHAR *path)
{
    WCHAR *p;
    for (p = path; *p; p++)
        if (*p == L'\\' && p > path && p[-1] != L':' && p[-1] != L'\\') { *p = 0; CreateDirectoryW(path, NULL); *p = L'\\'; }
}

/* The name that a damaged recording gets. */
static WCHAR *damaged_name(const WCHAR *path)
{
    const size_t len = wcslen(path), more = wcslen(DL_DAMAGED);
    const WCHAR *dot = wcsrchr(path, L'.');
    const size_t base = dot ? (size_t)(dot - path) : len;
    WCHAR *p = (WCHAR *)malloc((len + more + 1) * sizeof *p);
    if (!p) return NULL;
    memcpy(p, path, base * sizeof *p);
    memcpy(p + base, DL_DAMAGED, more * sizeof *p);
    memcpy(p + base + more, path + base, (len - base + 1) * sizeof *p);
    return p;
}

/* Written under another name first, and on the disk before it gets its own, so a file with the final name is always whole. */
static DWORD save(WCHAR *path, const BYTE *p, unsigned n)
{
    size_t len = wcslen(path);
    WCHAR *part = (WCHAR *)malloc((len + 6) * sizeof *part);
    HANDLE f;
    DWORD done = 0, e = 0;

    if (!part) return ERROR_NOT_ENOUGH_MEMORY;
    memcpy(part, path, len * sizeof *part);
    memcpy(part + len, L".part", 6 * sizeof *part);
    make_folders(path);
    f = CreateFileW(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { e = GetLastError(); free(part); return e; }
    if (!write_file(f, p, n, &done)) e = GetLastError();
    else if (done != n) e = ERROR_DISK_FULL;
    else e = flush_file(f);
    CloseHandle(f);
    if (!e && !MoveFileExW(part, path, 0)) e = GetLastError();
    if (e) DeleteFileW(part);
    free(part);
    return e;
}

/* ---- a full disk, or none (g_cs held) ------------------------------------- */

static int is_full(DWORD e) { return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_DISK_QUOTA_EXCEEDED; }

static void set_full(int what, const WCHAR *path, ULONGLONG size)
{
    g_full = what; g_full_size = size; g_full_tick = GetTickCount();
    free(g_full_path);
    g_full_path = _wcsdup(path);
    changed();
}

static void look_for_space(void)
{
    WCHAR *path = NULL;
    ULONGLONG need = 0;
    int what = 0, over;
    EnterCriticalSection(&g_cs);
    if (g_full && GetTickCount() - g_full_tick > (g_full == 1 ? g_full_wait : T_SPACE)) {
        what = g_full;
        g_full_tick = GetTickCount();
        need = g_full_size + SPARE;
        path = g_full_path ? _wcsdup(g_full_path) : NULL;
    }
    LeaveCriticalSection(&g_cs);
    if (!path) return;
    over = what == 1 ? free_space(path) >= need : !root_gone(path);    /* can take long on a network drive */
    free(path);
    if (!over) return;
    EnterCriticalSection(&g_cs);
    g_full = 0;
    if (what == 1) g_full_wait = g_full_wait < MAX_SPACE / 2 ? g_full_wait * 2 : MAX_SPACE;
    changed();
    LeaveCriticalSection(&g_cs);
}

/* ---- worker -------------------------------------------------------------- */

static int other_transfer(session_t *s)
{
    int i;
    for (i = 0; i < MAX_SESSIONS; i++)
        if (&g_sessions[i] != s && g_sessions[i].handle && g_sessions[i].cam == s->cam && g_sessions[i].file != F_NONE) return 1;
    return 0;
}

static int other_busy(session_t *s)
{
    int i;
    for (i = 0; i < MAX_SESSIONS; i++)
        if (&g_sessions[i] != s && g_sessions[i].handle && !g_sessions[i].closing && g_sessions[i].cam == s->cam && (g_sessions[i].file != F_NONE || g_sessions[i].app_busy)) return 1;
    return 0;
}

/* Both locks held; g_cs is released during the send. */
static int send_unlocked(session_t *s, const BYTE *d, unsigned n)
{
    void *handle = s->handle;
    int r;
    LeaveCriticalSection(&g_cs);
    r = g_send(handle, d, n);
    EnterCriticalSection(&g_cs);
    return r;
}

static void app_request(session_t *s, const BYTE *d, unsigned n)
{
    s->app_busy = 1; s->app_replied = 0; s->app_own = 0;
    s->app_cmd = n >= 4 ? u32(d) : 0;
    s->app_tick = GetTickCount();
    s->list_on = 0;
    buf_free(&s->list);
}

static int need_list(session_t *s, DWORD now)
{
    DWORD age = list_age();
    if (!s->ready || s->late || s->hold || other_busy(s)) return 0;
    if (now - s->list_tick < age) return 0;
    if (s->list_tried && now - s->list_tried_tick < age) return 0;
    return 1;
}

static void ask_list(session_t *s)
{
    DWORD v = CMD_LIST;
    app_request(s, (const BYTE *)&v, sizeof v);
    s->app_own = 1;
    s->used = 1;
    s->list_tried = 1;
    s->list_tried_tick = s->app_tick;
    if (send_unlocked(s, (const BYTE *)&v, sizeof v)) {
        s->app_busy = s->app_own = s->list_tried = 0;
        s->hold = 1; s->hold_tick = GetTickCount();
    }
}

static void ask(session_t *s, job_t *k)
{
    BYTE m[20] = {0};
    DWORD v = CMD_FILE, len = 12;
    unsigned id = k->j.id;

    memcpy(m, &v, 4); memcpy(m + 4, &len, 4); memcpy(m + 8, &k->j.clip.start, 4);
    k->tries++; k->j.state = DL_ACTIVE; k->j.error = DL_OK; k->j.received = 0;
    s->job = id; s->file = F_ASKED; s->used = 1; s->want = s->got = s->lead = 0;
    s->file_since = s->file_tick = GetTickCount();
    changed();
    if (send_unlocked(s, m, sizeof m)) {
        /* k may have moved while the lock was released. */
        k = find_job(s->job);
        if (k) { k->j.state = DL_QUEUED; k->tries--; changed(); }      /* not the fault of the clip */
        end_file(s);
        s->hold = 1; s->hold_tick = GetTickCount();
    }
}

/* Looks at the target before the camera is asked: whether the file is there already, and whether the disk has room for it.
 * No lock is held: that can take long on a network drive. */
static void check_target(unsigned id, WCHAR *path, ULONGLONG need)
{
    int there = GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES, gone = !there && root_gone(path), full = !there && !gone && need && free_space(path) < need;
    job_t *k;
    EnterCriticalSection(&g_cs);
    if ((k = find_job(id)) != NULL && k->j.state == DL_QUEUED && !wcscmp(k->path, path)) {
        if (there) end_job(k, DL_SKIPPED, DL_OK, 0);
        else if (gone && k->j.first == PREVIEW) end_job(k, DL_FAILED, DL_E_DISK, ERROR_PATH_NOT_FOUND);
        else if (gone) set_full(2, path, 0);
        else if (full) set_full(1, path, need - SPARE);
        else { k->checked = 1; k->checked_tick = GetTickCount(); }
        SetEvent(g_wake);
    }
    LeaveCriticalSection(&g_cs);
    free(path);
}

static void step(session_t *s)
{
    buf_t data = {0};
    WCHAR *path = NULL, *name = NULL, *target = NULL;
    unsigned id = 0, saved = 0, lead = 0;
    int cut = 0;
    DWORD now;
    ULONGLONG need = 0;
    job_t *k;

    EnterCriticalSection(&s->send_cs);
    EnterCriticalSection(&g_cs);
    now = GetTickCount();
    if (!s->handle || s->closing) goto out;

    if (s->app_busy && now - s->app_tick > (DWORD)(s->app_replied ? T_IDLE : T_NO_REPLY)) {
        /* A list that stopped early does not replace a whole one. */
        if (s->list_on && (s->list.n >= s->list_want || !s->cam->count)) list_done(s, s->list.n >= s->list_want);
        else { s->list_on = s->app_busy = s->app_own = 0; buf_free(&s->list); }
    }
    if (s->file == F_ASKED && now - s->file_tick > T_NO_REPLY) {
        if ((k = find_job(s->job)) != NULL) { k->ignored = 1; retry_job(k, DL_E_NO_REPLY); }
        end_file(s);
        /* A reply does not say which clip it is. Nothing else is asked for while this one can still come. */
        s->late = 1; s->late_tick = now;
    } else if (s->file == F_RECEIVING && now - s->file_since > T_FILE && now - s->file_tick <= T_IDLE) {      /* not after a sleep of the computer */
        if ((k = find_job(s->job)) != NULL) end_job(k, DL_FAILED, DL_E_TOO_SLOW, 0);
        end_file(s);
        s->late = 2; s->late_tick = now;                   /* the rest is still coming */
    } else if (s->file == F_COMPLETE || (s->file == F_RECEIVING && now - s->file_tick > T_IDLE)) {
        int whole = s->file == F_COMPLETE || !s->want;
        k = find_job(s->job);
        if (k && whole && !s->too_large && s->data.n > s->cam->largest) s->cam->largest = s->data.n;
        if (!k) ;
        else if (s->too_large == 1) end_job(k, DL_FAILED, DL_E_TOO_LARGE, 0);
        else if (!whole || s->too_large) retry_job(k, DL_E_INCOMPLETE);
        else if (s->data.n < s->lead + 12 || memcmp(s->data.p + s->lead + 4, "ftyp", 4)) end_job(k, DL_FAILED, DL_E_REFUSED, 0);
        /* Without a length, a transfer that stopped early looks the same. */
        else if ((cut = cut_short(s->data.p + s->lead, s->data.n - s->lead)) != 0 && !(k->j.keep && s->want)) retry_job(k, s->want ? DL_E_DAMAGED : DL_E_INCOMPLETE);
        else if ((name = cut ? damaged_name(k->path) : _wcsdup(k->path)) == NULL || (path = _wcsdup(k->path)) == NULL) end_job(k, DL_FAILED, DL_E_DISK, ERROR_NOT_ENOUGH_MEMORY);
        else { saved = s->job; lead = s->lead; data = s->data; memset(&s->data, 0, sizeof s->data); }
        end_file(s);
    }
    if (s->late == 2 && now - s->late_tick > T_IDLE) s->late = 0;
    /* It can come later still, and would be taken for the next clip. Only a new connection is safe. */
    if (s->late == 1 && now - s->late_tick > T_LATE) { s->late = 3; changed(); }
    if (s->hold && now - s->hold_tick > T_RETRY) s->hold = 0;
    if (s->file == F_NONE && !s->app_busy) {
        if (s->waiting_n) {
            BYTE m[MAX_REQUEST];
            unsigned n = s->waiting[0].len;
            memcpy(m, s->waiting[0].data, n);
            memmove(s->waiting, s->waiting + 1, --s->waiting_n * sizeof s->waiting[0]);
            app_request(s, m, n);
            if (send_unlocked(s, m, n)) s->app_busy = 0;
        } else if (need_list(s, now)) {
            ask_list(s);
        } else if (s->ready && !s->late && !s->hold && !other_transfer(s) && (k = next_job(s->cam->did)) != NULL) {
            if (is_checked(k)) ask(s, k);
            else { id = k->j.id; need = space_for(k); target = _wcsdup(k->path); }
        }
    }
    /* During a transfer the next target is looked at already, so that its request can follow at once. */
    if (s->file != F_NONE && (k = next_job(s->cam->did)) != NULL && !is_checked(k)) { id = k->j.id; need = space_for(k); target = _wcsdup(k->path); }
out:
    LeaveCriticalSection(&g_cs);
    LeaveCriticalSection(&s->send_cs);

    if (path) {
        DWORD e = save(name, data.p + lead, data.n - lead);
        dl_error what = cut ? DL_E_DAMAGED : DL_OK;
        int pause = is_full(e) ? 1 : e && e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS && root_gone(path) ? 2 : 0;
        EnterCriticalSection(&g_cs);
        k = find_job(saved);
        if (k && k->j.first == PREVIEW) pause = 0;
        if (k && k->j.state == DL_ACTIVE && wcscmp(k->path, path)) {      /* it got another target meanwhile, see dl_move */
            k->j.state = DL_QUEUED; k->j.received = 0; k->tries--; k->checked = 0; pause = 0;
            changed();
        } else if (k) {
            if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) end_job(k, DL_SKIPPED, what, 0);
            else if (pause) {
                if (k->j.state == DL_ACTIVE) { k->j.state = DL_QUEUED; k->j.received = 0; k->tries--; k->checked = 0; }
            } else end_job(k, e ? DL_FAILED : DL_DONE, e ? DL_E_DISK : what, e);
        }
        if (pause) set_full(pause, path, data.n);
        else if (!e && k && k->j.first != PREVIEW) g_full_wait = T_SPACE;
        LeaveCriticalSection(&g_cs);
        free(path);
        buf_free(&data);
    }
    free(name);
    if (target) check_target(id, target, need);
}

static DWORD WINAPI worker(void *unused)
{
    int i;
    (void)unused;
    for (;;) {
        WaitForSingleObject(g_wake, 100);
        look_for_space();
        for (i = 0; i < MAX_SESSIONS; i++) if (g_sessions[i].handle) step(&g_sessions[i]);
    }
}

/* ---- called by the loaded module ------------------------------------------ */

int dl_start(dl_send_fn send)
{
    HANDLE t;
    int i;
    InitOnceExecuteOnce(&g_cs_once, init_cs, NULL, NULL);
    for (i = 0; i < MAX_SESSIONS; i++) InitializeCriticalSection(&g_sessions[i].send_cs);
    g_send = send;
    g_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    t = g_wake ? CreateThread(NULL, 0, worker, NULL, 0, NULL) : NULL;
    if (!t) return 0;
    CloseHandle(t);
    return 1;
}

void dl_opened(void *handle, const char *did, const char *model, const WCHAR *name)
{
    session_t *s;
    camera_t *c;
    int i;

    if (!handle || !did || !did[0]) return;
    EnterCriticalSection(&g_cs);
    if ((s = find_session(handle)) != NULL) release(s);    /* the address is used again */
    c = find_camera(did);
    if (!c && g_camera_n < MAX_CAMERAS) { c = &g_cameras[g_camera_n++]; copy_id(c->did, did); }
    if (c) {
        if (model) copy_id(c->model, model);
        if (name) { wcsncpy(c->name, name, DL_NAME_LEN - 1); c->name[DL_NAME_LEN - 1] = 0; }
        for (i = 0; i < MAX_SESSIONS; i++)
            if (!g_sessions[i].handle) { g_sessions[i].handle = handle; g_sessions[i].cam = c; break; }
        changed();
    }
    LeaveCriticalSection(&g_cs);
}

void dl_disconnected(void *handle)
{
    session_t *s;
    EnterCriticalSection(&g_cs);
    if ((s = find_session(handle)) != NULL) drop_connection(s);
    LeaveCriticalSection(&g_cs);
}

/* The session is known until dl_closed: libmiss.dll hands over what arrives until it has closed it, and the app would
 * take a part of a video for a list. A list that the app has asked for still goes to it. */
unsigned dl_closing(void *handle)
{
    static unsigned last;
    session_t *s;
    unsigned n = 0;
    EnterCriticalSection(&g_cs);
    if ((s = find_session(handle)) != NULL && !s->closing) {
        if (!++last) last = 1;
        s->closing = n = last;
    }
    LeaveCriticalSection(&g_cs);
    if (!n) return 0;                                      /* or it is being closed already: the first one ends it */
    EnterCriticalSection(&s->send_cs);
    EnterCriticalSection(&g_cs);
    if (s->handle == handle && s->closing == n) drop_file(s);
    LeaveCriticalSection(&g_cs);
    LeaveCriticalSection(&s->send_cs);
    return n;
}

void dl_closed(void *handle, unsigned closing)
{
    session_t *s;
    EnterCriticalSection(&g_cs);
    if (closing && (s = find_session(handle)) != NULL && s->closing == closing) release(s);     /* the address can be used again already */
    LeaveCriticalSection(&g_cs);
}

int dl_app_send(void *handle, const void *data, unsigned len)
{
    session_t *s;
    int r, i;

    EnterCriticalSection(&g_cs);
    s = find_session(handle);
    LeaveCriticalSection(&g_cs);
    if (!s || !data) return g_send(handle, data, len);

    EnterCriticalSection(&s->send_cs);
    EnterCriticalSection(&g_cs);
    if (s->handle == handle && !s->closing && (s->file != F_NONE || s->app_own || s->waiting_n) && len <= MAX_REQUEST) {
        /* One request at a time: the app's request goes out after the file. */
        for (i = 0; i < s->waiting_n; i++)
            if (s->waiting[i].len == len && !memcmp(s->waiting[i].data, data, len)) break;
        if (i == s->waiting_n && i < MAX_WAITING) {
            memcpy(s->waiting[i].data, data, len);
            s->waiting[i].len = len;
            s->waiting_n++;
        }
        r = i < MAX_WAITING ? 0 : -1;
        LeaveCriticalSection(&g_cs);
    } else {
        if (s->handle == handle) app_request(s, (const BYTE *)data, len);
        LeaveCriticalSection(&g_cs);
        r = g_send(handle, data, len);
    }
    LeaveCriticalSection(&s->send_cs);
    return r;
}

int dl_received(void *handle, const void *data, unsigned len)
{
    session_t *s;
    int mine = 0;
    if (!data || !len) return 0;
    EnterCriticalSection(&g_cs);
    s = find_session(handle);
    if (s && s->closing && s->app_replied && GetTickCount() - s->app_tick > T_IDLE) s->app_busy = s->app_replied = s->list_on = s->app_own = 0;     /* as in step, which leaves it alone */
    if (s) {
        if (s->file == F_ASKED || s->file == F_RECEIVING) { file_chunk(s, (const BYTE *)data, len); mine = 1; }
        else if ((mine = app_chunk(s, (const BYTE *)data, len)) != 0 && s->late) {
            /* Leftovers of an earlier file have no command in front. */
            if (s->late != 2 && len >= 8 && u32((const BYTE *)data) == CMD_FILE) { s->late = 2; changed(); }
            if (s->late == 2) s->late_tick = GetTickCount();
        }
    }
    LeaveCriticalSection(&g_cs);
    return mine;
}

/* ---- called by the window -------------------------------------------------- */

unsigned dl_cameras(dl_camera *out, unsigned max)
{
    unsigned i, n;
    int k, usable;
    enter();
    n = g_camera_n;
    for (i = 0; i < n && i < max; i++) {
        memcpy(out[i].did, g_cameras[i].did, DL_ID_LEN);
        memcpy(out[i].model, g_cameras[i].model, DL_ID_LEN);
        memcpy(out[i].name, g_cameras[i].name, sizeof out[i].name);
        out[i].clips = g_cameras[i].count;
        out[i].list = g_cameras[i].list;
        out[i].connected = out[i].listed = usable = 0;
        for (k = 0; k < MAX_SESSIONS; k++) {
            const session_t *s = &g_sessions[k];
            if (!s->handle || s->closing || s->cam != &g_cameras[i]) continue;
            out[i].connected |= s->ready; out[i].listed |= s->listed;
            usable |= s->ready && s->late != 3;
        }
        out[i].stuck = out[i].connected && !usable;
    }
    LeaveCriticalSection(&g_cs);
    return n;
}

unsigned dl_clips(const char *did, dl_clip *out, unsigned max)
{
    camera_t *c;
    unsigned n = 0;
    enter();
    if ((c = find_camera(did)) != NULL) {
        n = c->count;
        if (n && max) memcpy(out, c->clips, (n < max ? n : max) * sizeof *out);
    }
    LeaveCriticalSection(&g_cs);
    return n;
}

unsigned dl_jobs(dl_job *out, unsigned max)
{
    unsigned i, n;
    enter();
    n = g_job_n;
    for (i = 0; i < n && i < max; i++) out[i] = g_jobs[i].j;
    LeaveCriticalSection(&g_cs);
    return n;
}

unsigned dl_add(const char *did, dl_clip clip, const WCHAR *path, int first, int keep)
{
    WCHAR *copy;
    unsigned id = 0;
    if (!did || !did[0] || !path || !path[0] || (copy = _wcsdup(path)) == NULL) return 0;
    enter();
    if (g_job_n == g_job_cap) {
        unsigned cap = g_job_cap ? g_job_cap * 2 : 256;
        job_t *q = (job_t *)realloc(g_jobs, cap * sizeof *q);
        if (q) { g_jobs = q; g_job_cap = cap; }
    }
    if (g_job_n < g_job_cap) {
        job_t *k = &g_jobs[g_job_n++];
        memset(k, 0, sizeof *k);
        id = k->j.id = g_next_id++;
        copy_id(k->j.did, did);
        k->j.clip = clip;
        k->j.first = first;
        k->j.keep = keep;
        k->path = copy;
        changed();
    }
    LeaveCriticalSection(&g_cs);
    if (id) SetEvent(g_wake); else free(copy);
    return id;
}

int dl_move(unsigned id, const WCHAR *path)
{
    WCHAR *copy = path && path[0] ? _wcsdup(path) : NULL;
    job_t *k;
    int moved = 0;
    if (!copy) return 0;
    enter();
    if ((k = find_job(id)) != NULL && (k->j.state == DL_QUEUED || k->j.state == DL_ACTIVE)) {
        WCHAR *old = k->path;
        k->path = copy; copy = old; k->checked = 0;
        moved = 1;
        if (g_full) {                                      /* look at the new place, and soon */
            free(g_full_path);
            g_full_path = _wcsdup(path);
            g_full_wait = T_SPACE;
        }
    }
    LeaveCriticalSection(&g_cs);
    free(copy);
    return moved;
}

int dl_paused(void)
{
    int r;
    enter();
    r = g_full;
    LeaveCriticalSection(&g_cs);
    return r;
}

void dl_cancel(unsigned id)
{
    unsigned i;
    int n;
    enter();
    for (i = 0; i < g_job_n; i++) {
        job_t *k = &g_jobs[i];
        if ((id && k->j.id != id) || (k->j.state != DL_QUEUED && k->j.state != DL_ACTIVE)) continue;
        /* The camera cannot be told to stop: the rest of the file is received and thrown away. */
        for (n = 0; n < MAX_SESSIONS; n++)
            if (g_sessions[n].job == k->j.id) { g_sessions[n].job = 0; buf_free(&g_sessions[n].data); }
        end_job(k, DL_CANCELLED, DL_OK, 0);
        if (id) break;
    }
    LeaveCriticalSection(&g_cs);
}

typedef struct { DWORD start; unsigned id; } done_t;

static int __cdecl by_clip(const void *a, const void *b)
{
    const done_t *x = (const done_t *)a, *y = (const done_t *)b;
    return x->start != y->start ? (x->start < y->start ? -1 : 1) : x->id < y->id ? -1 : x->id > y->id;
}

/* Whether one of them is a later job for the same clip. */
static int done_since(const done_t *done, unsigned n, const dl_job *j)
{
    done_t failed;
    unsigned a = 0, b = n;
    failed.start = j->clip.start; failed.id = j->id;
    while (a < b) {
        unsigned m = a + (b - a) / 2;
        if (by_clip(&done[m], &failed) > 0) b = m; else a = m + 1;
    }
    return a < n && done[a].start == failed.start;
}

void dl_forget(const char *did, DWORD start, unsigned before)
{
    unsigned i, n = 0, done_n = 0;
    done_t *done;
    enter();
    done = (done_t *)malloc((g_job_n + 1) * sizeof *done);
    for (i = 0; done && i < g_job_n; i++) {
        const dl_job *j = &g_jobs[i].j;
        if ((j->state != DL_DONE && j->state != DL_SKIPPED) || j->id >= before || j->clip.start > start || strcmp(j->did, did)) continue;
        done[done_n].start = j->clip.start; done[done_n++].id = j->id;
    }
    if (!done_n) { LeaveCriticalSection(&g_cs); free(done); return; }
    qsort(done, done_n, sizeof *done, by_clip);
    for (i = 0; i < g_job_n; i++) {
        const dl_job *j = &g_jobs[i].j;
        const int over = j->state == DL_DONE || j->state == DL_SKIPPED;
        /* Without the job that was done, the clip would count as failed again. */
        if (j->clip.start <= start && !strcmp(j->did, did) && ((over && j->id < before) || (j->state == DL_FAILED && done_since(done, done_n, j)))) free(g_jobs[i].path);
        else g_jobs[n++] = g_jobs[i];
    }
    free(done);
    if (n != g_job_n) { g_job_n = n; changed(); }
    LeaveCriticalSection(&g_cs);
}

LONG dl_version(void) { return g_version; }
