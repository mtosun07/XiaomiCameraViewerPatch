/* Plays the camera and the app around src/download.c. Usage: download_test <empty folder> */
#define _CRT_SECURE_NO_WARNINGS
#include "../src/download.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define WAIT(x) do { int w_ = 3000; while (!(x) && w_--) Sleep(10); CHECK(x); } while (0)

/* ---- what the camera was sent ---- */
static struct { void *s; BYTE d[64]; unsigned n; } sent[1024];
static volatile LONG sent_n;
static volatile int send_result;
static int __cdecl fake_send(void *s, const void *d, unsigned n)
{
    LONG i = sent_n;
    sent[i].s = s; sent[i].n = n; memcpy(sent[i].d, d, n < 64 ? n : 64);
    InterlockedIncrement(&sent_n);
    return send_result;
}
static DWORD get(const BYTE *p) { DWORD v; memcpy(&v, p, 4); return v; }
static void put(BYTE *p, DWORD v) { memcpy(p, &v, 4); }
static DWORD sent_cmd(LONG i) { return get(sent[i].d); }
static DWORD sent_start(LONG i) { return get(sent[i].d + 8); }

/* ---- what the app got ---- */
static BYTE app[1 << 16]; static unsigned app_n;
static void push(void *s, const void *d, unsigned n, unsigned step)
{
    unsigned i;
    for (i = 0; i < n; i += step) {
        unsigned k = n - i < step ? n - i : step;
        if (!dl_received(s, (const BYTE *)d + i, k)) { memcpy(app + app_n, (const BYTE *)d + i, k); app_n += k; }
    }
}

#define BASE 1790000000u
static BYTE list[4096]; static unsigned list_n;
static void make_list(void)
{
    /* newest first; one twice; one of a kind the app skips; one from 1970; one without length */
    static const DWORD e[][2] = { { BASE + 180, 0x13B }, { BASE + 120, 60 }, { BASE + 60, 0x13C }, { BASE + 60, 60 },
                                  { BASE + 240, 0x0100013C }, { 5, 60 }, { BASE + 300, 0x100 }, { BASE, 58 } };
    memset(list, 0, sizeof list);
    put(list, 6); put(list + 4, sizeof e); memcpy(list + 12, e, sizeof e);
    list_n = 12 + sizeof e;
}
static BYTE reply[70000];
/* As the cameras send it: command, length, a zero word that the length leaves out, the video. */
static unsigned make_reply(unsigned size, BYTE seed)
{
    unsigned i;
    put(reply, 1); put(reply + 4, size); put(reply + 8, 0);
    for (i = 0; i < size; i++) reply[12 + i] = (BYTE)(i * 7 + seed);
    memcpy(reply + 12, "\0\0\0\x18" "ftypisom", 12);
    memcpy(reply + 36, "\0\0\0\0mdat", 8); reply[38] = (BYTE)((size - 24) >> 8); reply[39] = (BYTE)(size - 24);
    return size + 12;
}

/* ---- the disk ---- */
static volatile LONG disk_full, disk_gone, disk_hold, disk_writes; static volatile LONGLONG disk_free = 1000000000;
static WCHAR disk_asked[MAX_PATH], disk_first[MAX_PATH];     /* first: since it was cleared */
BOOL dl_test_write(HANDLE f, const void *p, DWORD n, DWORD *done)
{
    InterlockedIncrement(&disk_writes);
    while (disk_hold) Sleep(5);
    if (disk_gone) { *done = 0; SetLastError(ERROR_DEV_NOT_EXIST); return FALSE; }
    if (disk_full) { *done = 0; SetLastError(ERROR_DISK_FULL); return FALSE; }
    return WriteFile(f, p, n, done, NULL);
}
int dl_test_gone(const WCHAR *path) { (void)path; return disk_gone; }
ULONGLONG dl_test_free(const WCHAR *path) { wcsncpy(disk_asked, path, MAX_PATH - 1); if (!disk_first[0]) wcsncpy(disk_first, path, MAX_PATH - 1); return (ULONGLONG)disk_free; }

/* ---- the memory ---- */
static volatile LONG grow_calls, grow_fails; static volatile size_t grow_most;
static volatile LONG test_list_ms = 100000;
DWORD dl_test_list_ms(void) { return (DWORD)test_list_ms; }
void *dl_test_grow(void *p, size_t n)
{
    InterlockedIncrement(&grow_calls);
    if (n > grow_most) grow_most = n;
    return grow_fails ? NULL : realloc(p, n);
}

static WCHAR dir[MAX_PATH];
static const WCHAR *in_dir(const WCHAR *name) { static WCHAR p[4][MAX_PATH]; static int i; i = (i + 1) & 3; swprintf(p[i], MAX_PATH, L"%s\\%s", dir, name); return p[i]; }
static int exists(const WCHAR *name) { return GetFileAttributesW(in_dir(name)) != INVALID_FILE_ATTRIBUTES; }
static int same_file(const WCHAR *name, const BYTE *want, unsigned n)
{
    static BYTE b[80000]; size_t got; FILE *f = _wfopen(in_dir(name), L"rb");
    if (!f) return 0;
    got = fread(b, 1, sizeof b, f); fclose(f);
    return got == n && !memcmp(b, want, n);
}
static unsigned add(const char *did, DWORD start, const WCHAR *name) { dl_clip c; c.start = start; c.seconds = 60; return dl_add(did, c, in_dir(name), 0, 0); }
static unsigned add_keep(const char *did, DWORD start, const WCHAR *name) { dl_clip c; c.start = start; c.seconds = 60; return dl_add(did, c, in_dir(name), 0, 1); }
static unsigned add_first(const char *did, DWORD start, const WCHAR *name) { dl_clip c; c.start = start; c.seconds = 60; return dl_add(did, c, in_dir(name), 1, 0); }
static dl_job job(unsigned id)
{
    static dl_job all[256]; dl_job none = {0}; unsigned i, n = dl_jobs(all, 256);
    for (i = 0; i < n && i < 256; i++) if (all[i].id == id) return all[i];
    none.state = (dl_state)-1; return none;
}
static DWORD six = 6;
static void app_list(void *s) { app_n = 0; CHECK(dl_app_send(s, &six, 4) == 0); }
static int stuck(const char *did) { dl_camera c[32]; unsigned i, n = dl_cameras(c, 32); for (i = 0; i < n; i++) if (!strcmp(c[i].did, did)) return c[i].stuck; return -1; }
static void open_ready(void *s, const char *did) { dl_opened(s, did, "model", NULL); app_list(s); push(s, list, list_n, 2048); }

static void renew(void *s, const char *did) { dl_closing(s); open_ready(s, did); }

#define S1 ((void *)0x1000)
#define S2 ((void *)0x2000)
#define S3 ((void *)0x3000)
#define S4 ((void *)0x4000)
#define S5 ((void *)0x5000)

static void test_list(void)
{
    dl_camera c[4]; dl_clip k[8];
    dl_opened(S1, "one", "model.one", L"Garden \x0131");
    CHECK(dl_cameras(c, 4) == 1 && !strcmp(c[0].did, "one") && !strcmp(c[0].model, "model.one") && !wcscmp(c[0].name, L"Garden \x0131") && !c[0].connected);
    app_list(S1); push(S1, list, list_n, 36);              /* splits entries; the last piece is 4 bytes */
    CHECK(app_n == list_n && !memcmp(app, list, list_n));
    CHECK(dl_clips("one", k, 8) == 4);
    CHECK(k[0].start == BASE && k[0].seconds == 58 && k[1].start == BASE + 60 && k[3].start == BASE + 180 && k[3].seconds == 59);
    CHECK(dl_clips("nobody", k, 8) == 0);
    CHECK(dl_cameras(c, 4) == 1 && c[0].connected && c[0].clips == 4);
}

static void test_download(void)
{
    LONG n = sent_n;
    unsigned size = make_reply(5000, 1), a = add("one", BASE, L"x\\y\\a.mp4"), b = add("one", BASE + 60, L"b.mp4");
    CHECK(a && b && a != b);
    WAIT(sent_n == n + 1);
    CHECK(sent[n].s == S1 && sent[n].n == 20 && sent_cmd(n) == 1 && get(sent[n].d + 4) == 12 && sent_start(n) == BASE && get(sent[n].d + 16) == 0);
    /* the app asks for its list in the middle: held back once, however often it asks */
    app_list(S1); app_list(S1); app_n = 0;
    push(S1, reply, 3000, 2048);
    CHECK(job(a).state == DL_ACTIVE && job(a).received == 2988 && job(a).size == 5000);
    CHECK(sent_n == n + 1 && !exists(L"x\\y\\a.mp4"));
    push(S1, reply + 3000, size - 3000, 2048);
    WAIT(job(a).state == DL_DONE);
    CHECK(app_n == 0 && same_file(L"x\\y\\a.mp4", reply + 12, 5000) && !exists(L"x\\y\\a.mp4.part"));
    /* the app's request goes first, and its reply ends before the next file is asked for */
    WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 6 && sent[n + 1].n == 4);
    Sleep(50); CHECK(sent_n == n + 2);
    push(S1, list, list_n, 2048); CHECK(app_n == list_n && !memcmp(app, list, list_n));
    WAIT(sent_n == n + 3); CHECK(sent_cmd(n + 2) == 1 && sent_start(n + 2) == BASE + 60);
    size = make_reply(5000, 2); memcpy(reply + 16, "free", 4);      /* whole, but not a video */
    push(S1, reply, size, 2048);
    WAIT(job(b).state == DL_FAILED); CHECK(job(b).error == DL_E_REFUSED && !exists(L"b.mp4"));
}

static void test_no_length(void)
{
    LONG n = sent_n;
    unsigned a = add("one", BASE, L"nolen.mp4");
    make_reply(4000, 3); put(reply + 4, 0);
    WAIT(sent_n == n + 1);
    push(S1, reply, 8, 8); push(S1, reply + 8, 4004, 1000);
    WAIT(job(a).state == DL_DONE); CHECK(same_file(L"nolen.mp4", reply + 12, 4000));
}

static void test_first_word(void)
{
    LONG n = sent_n; unsigned a = add("one", BASE, L"split.mp4"), b;
    make_reply(3000, 11); WAIT(sent_n == n + 1);
    push(S1, reply, 10, 10); push(S1, reply + 10, 3002, 7);        /* the word comes in two pieces */
    WAIT(job(a).state == DL_DONE); CHECK(same_file(L"split.mp4", reply + 12, 3000) && job(a).received == 3000);
    b = add("one", BASE, L"noword.mp4"); WAIT(sent_n == n + 2);    /* a camera that does not send it */
    memmove(reply + 8, reply + 12, 3000); push(S1, reply, 3008, 2048);
    WAIT(job(b).state == DL_DONE); CHECK(same_file(L"noword.mp4", reply + 8, 3000));
}

static void test_existing(void)
{
    LONG n = sent_n;
    unsigned a = add("one", BASE, L"nolen.mp4");
    WAIT(job(a).state == DL_SKIPPED); CHECK(sent_n == n);
}

static void test_failures(void)
{
    LONG n = sent_n; int i;
    unsigned a = add("one", BASE, L"none.mp4"), b;
    BYTE m[12] = {0};
    for (i = 1; i <= 3; i++) {                             /* no reply: three tries, each on a connection of its own */
        const LONG asked = n + 2 * i - 1;                  /* with the list on every new connection */
        WAIT(sent_n == asked); CHECK(!stuck("one")); WAIT(stuck("one")); Sleep(300); CHECK(sent_n == asked && job(a).state == (i < 3 ? DL_QUEUED : DL_FAILED));
        renew(S1, "one");
    }
    CHECK(job(a).error == DL_E_NO_REPLY); Sleep(300); CHECK(sent_n == n + 6 && !stuck("one"));

    n = sent_n; b = add("one", BASE, L"refused.mp4");      /* refused: no second try */
    WAIT(sent_n == n + 1); put(m, 1); push(S1, m, 12, 12);
    WAIT(job(b).state == DL_FAILED); CHECK(job(b).error == DL_E_REFUSED); Sleep(300); CHECK(sent_n == n + 1);

    n = sent_n; b = add("one", BASE, L"big.mp4");
    WAIT(sent_n == n + 1); put(m + 4, 0x7FFFFFFF); push(S1, m, 12, 12);
    WAIT(job(b).state == DL_FAILED); CHECK(job(b).error == DL_E_TOO_LARGE);

    n = sent_n; b = add("one", BASE, L"nolen.mp4\\x.mp4"); /* the folder name is taken by a file */
    make_reply(500, 4); WAIT(sent_n == n + 1); push(S1, reply, 512, 2048);
    WAIT(job(b).state == DL_FAILED); CHECK(job(b).error == DL_E_DISK && job(b).os_error != 0);

    /* cut short, then complete on the second try; the late rest does not reach the app */
    n = sent_n; b = add("one", BASE, L"second.mp4"); make_reply(5000, 5);
    WAIT(sent_n == n + 1); push(S1, reply, 3000, 2048);
    WAIT(job(b).state == DL_QUEUED); CHECK(job(b).error == DL_E_INCOMPLETE && job(b).received == 0 && !exists(L"second.mp4"));
    app_list(S1); push(S1, reply + 3000, 2012, 2048); CHECK(app_n == 0);
    push(S1, list, list_n, 2048); CHECK(app_n == list_n);
    WAIT(sent_n == n + 3); push(S1, reply, 5012, 2048);
    WAIT(job(b).state == DL_DONE); CHECK(same_file(L"second.mp4", reply + 12, 5000));
}

static void test_cancel(void)
{
    LONG n = sent_n;
    unsigned a = add("one", BASE, L"ca.mp4"), b = add("one", BASE + 60, L"cb.mp4"), c = add("one", BASE + 120, L"cc.mp4");
    WAIT(sent_n == n + 1); make_reply(5000, 6); push(S1, reply, 2048, 2048);
    dl_cancel(a); dl_cancel(b);
    CHECK(job(a).state == DL_CANCELLED && job(b).state == DL_CANCELLED && job(c).state == DL_QUEUED);
    Sleep(50); CHECK(sent_n == n + 1);                     /* waits for the rest of the cancelled file */
    app_n = 0; push(S1, reply + 2048, 5012 - 2048, 2048); CHECK(app_n == 0);
    WAIT(sent_n == n + 2); CHECK(sent_start(n + 1) == BASE + 120 && !exists(L"ca.mp4") && job(a).state == DL_CANCELLED);
    push(S1, reply, 5012, 2048); WAIT(job(c).state == DL_DONE);
    /* only what is done, of this camera, up to that clip and ID */
    { unsigned all = dl_jobs(NULL, 0);
      dl_forget("two", ~0u, ~0u); dl_forget("one", BASE - 1, ~0u); dl_forget("one", ~0u, 0); CHECK(dl_jobs(NULL, 0) == all && job(c).state == DL_DONE);
      dl_forget("one", ~0u, c + 1); CHECK(job(c).id == 0 && job(a).state == DL_CANCELLED && dl_jobs(NULL, 0) < all); }
}

static void test_connections(void)
{
    LONG n = sent_n;
    unsigned a = add("two", BASE, L"two.mp4"), b;
    Sleep(200); CHECK(sent_n == n && job(a).state == DL_QUEUED);           /* camera not there yet */
    dl_opened(S2, "two", "m", NULL); Sleep(200); CHECK(sent_n == n);             /* there, but no list yet */
    app_list(S2); n = sent_n; push(S2, list, list_n, 2048);
    WAIT(sent_n == n + 1); CHECK(sent[n].s == S2);
    b = add("one", BASE, L"par.mp4"); WAIT(sent_n == n + 2); CHECK(sent[n + 1].s == S1);   /* cameras work side by side */
    make_reply(5000, 7); push(S2, reply, 2048, 2048);
    make_reply(4000, 8); push(S1, reply, 4024, 2048); /* 12 bytes too many */ WAIT(job(b).state == DL_DONE); CHECK(same_file(L"par.mp4", reply + 12, 4000));

    dl_closed(S2, dl_closing(S2));                         /* closed in mid-file, then opened again */
    CHECK(job(a).state == DL_QUEUED && !exists(L"two.mp4"));
    n = sent_n; app_n = 0; push(S2, reply, 100, 100); CHECK(app_n == 100);  /* a closed session is not ours */
    dl_opened(S3, "two", "m", NULL); app_list(S3); push(S3, list, list_n, 2048);
    WAIT(sent_n == n + 2); CHECK(sent[n + 1].s == S3);
    dl_disconnected(S3); CHECK(job(a).state == DL_QUEUED);
    n = sent_n; Sleep(400); CHECK(sent_n == n);            /* waits until the channel works again */
    app_list(S3); push(S3, list, list_n, 2048);
    WAIT(sent_n == n + 2); make_reply(5000, 9); push(S3, reply, 5012, 2048);
    WAIT(job(a).state == DL_DONE); CHECK(same_file(L"two.mp4", reply + 12, 5000));
}

/* libmiss.dll hands over what arrives until it has closed a session. The app only has a reader for lists: it takes a video for
 * a list with a wrong length, and crashes. */
static void test_closing(void)
{
    void *const s = (void *)0x7100, *const other = (void *)0x7200;
    dl_camera c[32]; LONG n = sent_n; unsigned a, first, i, k;
    open_ready(s, "close"); a = add("close", BASE, L"close.mp4"); WAIT(sent_n == n + 2);
    make_reply(9000, 21); app_n = 0; push(s, reply, 2048, 2048); CHECK(job(a).state == DL_ACTIVE);
    first = dl_closing(s); CHECK(first && job(a).state == DL_QUEUED);
    push(s, reply + 2048, 4096, 2048); CHECK(app_n == 0);  /* the rest of the video */
    CHECK(dl_closing(s) == 0); dl_closed(s, 0); push(s, reply + 6144, 100, 100); CHECK(app_n == 0);    /* closed once more meanwhile: the first one ends it */
    dl_disconnected(s); push(s, reply + 6144, 2868, 2048); CHECK(app_n == 0);   /* libmiss.dll reports the end while it closes */
    n = sent_n; Sleep(300); CHECK(sent_n == n && job(a).state == DL_QUEUED);    /* nothing is asked for on it */
    dl_closed(s, first);

    /* the same address for the next session, before the end of the last one is reported: it stays, also when it is being closed */
    n = sent_n; open_ready(s, "close"); WAIT(sent_n == n + 2); first = dl_closing(s); open_ready(s, "close"); dl_closed(s, first);
    WAIT(sent_n == n + 4 && job(a).state == DL_ACTIVE); i = dl_closing(s); dl_closed(s, first); app_n = 0; push(s, reply, 2048, 2048); CHECK(i != first && app_n == 0);
    dl_closed(s, i); n = sent_n; open_ready(s, "close"); WAIT(sent_n == n + 2); push(s, reply, 9012, 2048); WAIT(job(a).state == DL_DONE); CHECK(same_file(L"close.mp4", reply + 12, 9000));

    /* the reply to a file comes after the close: the request was not answered yet, or its reply is overdue */
    for (i = 0; i < 2; i++) {
        n = sent_n; a = add("close", BASE + 60 + i * 60, L"never.mp4"); WAIT(sent_n == n + 1); if (i) WAIT(job(a).state == DL_QUEUED && job(a).error == DL_E_NO_REPLY);
        first = dl_closing(s); app_n = 0; push(s, reply, 9012, 2048); CHECK(app_n == 0); dl_cancel(a); dl_closed(s, first); open_ready(s, "close");
    }

    /* a list that the app has asked for is still the app's, whether its reply has begun or not; a late file behind it is not */
    for (i = 0; i < 2; i++) {
        n = sent_n; a = add("close", BASE + 180, i ? L"list2.mp4" : L"list1.mp4"); WAIT(sent_n == n + 1); push(s, reply, 9012, 2048); WAIT(job(a).state == DL_DONE);
        app_list(s); k = i ? 36 : 0; if (k) push(s, list, k, k);
        first = dl_closing(s); push(s, list + k, list_n - k, 36); CHECK(app_n == list_n && !memcmp(app, list, list_n));
        push(s, reply, 9012, 2048); CHECK(app_n == list_n);
        for (k = 0, n = (LONG)dl_cameras(c, 32); k < (unsigned)n; k++) if (!strcmp(c[k].did, "close")) CHECK(!c[k].connected && !c[k].listed);     /* although its list came */
        dl_closed(s, first); open_ready(s, "close");
    }
    /* a list that stopped does not let a file through for ever; one that is complete does not replace what the next session got */
    n = sent_n; a = add("close", BASE + 180, L"list3.mp4"); WAIT(sent_n == n + 1); push(s, reply, 9012, 2048); WAIT(job(a).state == DL_DONE);
    app_list(s); push(s, list, 36, 36); first = dl_closing(s); Sleep(200); push(s, reply, 9012, 2048); CHECK(app_n == 36); dl_closed(s, first); open_ready(s, "close");
    { dl_clip clips[8]; BYTE less[28]; memset(less, 0, sizeof less); put(less, 6); put(less + 4, 16); put(less + 12, BASE); put(less + 16, 60); put(less + 20, BASE + 60); put(less + 24, 60);
      app_list(s); first = dl_closing(s); open_ready(other, "close"); app_n = 0; push(s, less, sizeof less, sizeof less); CHECK(app_n == sizeof less && dl_clips("close", clips, 8) == 4); dl_closed(s, first); dl_closed(other, dl_closing(other)); open_ready(s, "close"); }
    dl_closed(s, dl_closing(s)); app_n = 0; push(s, reply, 100, 100); CHECK(app_n == 100);     /* after that it is not ours */
    dl_opened(other, "close", "m", NULL); app_list(other); push(other, list, list_n, 2048); first = dl_closing(other); app_n = 0; push(other, list, list_n, 2048); CHECK(app_n == list_n); dl_closed(other, first);     /* one without downloads never was */

    /* closed sessions do not take the room of others */
    for (i = 0; i < 40; i++) { open_ready(s, "close"); dl_closed(s, dl_closing(s)); }
    make_reply(300, 22); n = sent_n; open_ready(other, "close"); a = add("close", BASE + 180, L"close4.mp4"); WAIT(sent_n == n + 2 && sent[n + 1].s == other); push(other, reply, 312, 312); WAIT(job(a).state == DL_DONE); dl_closed(other, dl_closing(other));
}

static void test_two_sessions(void)
{
    LONG n;
    unsigned a, b;
    open_ready(S4, "four"); open_ready(S5, "four");
    n = sent_n; a = add("four", BASE, L"f1.mp4"); b = add("four", BASE + 60, L"f2.mp4");
    WAIT(sent_n == n + 1); Sleep(50); CHECK(sent_n == n + 1);              /* one file at a time per camera */
    make_reply(300, 10); push(sent[n].s, reply, 312, 2048);
    WAIT(sent_n == n + 2); push(sent[n + 1].s, reply, 312, 2048);
    WAIT(job(b).state == DL_DONE); CHECK(job(a).state == DL_DONE);
    send_result = -1; n = sent_n; a = add("four", BASE, L"f3.mp4");
    /* sending fails: tried again after a pause, and the clip is not given up for it */
    WAIT(sent_n >= n + 5); CHECK(job(a).state == DL_QUEUED); send_result = 0;
    { LONG was = sent_n; WAIT(job(a).state == DL_ACTIVE && sent_n > was); push(sent[sent_n - 1].s, reply, 312, 2048); WAIT(job(a).state == DL_DONE); }
}

static void serve(LONG i) { make_reply(300, 11); push(sent[i].s, reply, 312, 2048); }

static void test_order(void)
{
    LONG n = sent_n; unsigned a = add("four", BASE, L"o1.mp4"), b = add("four", BASE + 60, L"o2.mp4"), c, d;
    WAIT(sent_n == n + 1);
    c = add_first("four", BASE + 120, L"o3.mp4"); d = add_first("four", BASE + 180, L"o4.mp4");
    serve(n); WAIT(sent_n == n + 2); serve(n + 1); WAIT(sent_n == n + 3); serve(n + 2); WAIT(sent_n == n + 4); serve(n + 3);
    WAIT(job(b).state == DL_DONE); CHECK(job(a).state == DL_DONE && job(c).state == DL_DONE && job(d).state == DL_DONE);
    CHECK(sent_start(n) == BASE && sent_start(n + 1) == BASE + 120 && sent_start(n + 2) == BASE + 180 && sent_start(n + 3) == BASE + 60);
}

/* A preview goes before the new recordings, those before the rest; cancelling one leaves the others. */
static void test_preview(void)
{
    LONG n = sent_n; dl_clip k = { BASE + 180, 60 }; unsigned a = add("four", BASE, L"v1.mp4"), b = add("four", BASE + 60, L"v2.mp4"), c, d;
    WAIT(sent_n == n + 1);
    c = add_first("four", BASE + 120, L"v3.mp4"); d = dl_add("four", k, in_dir(L"v4.mp4"), 2, 0);
    dl_cancel(b);
    serve(n); WAIT(sent_n == n + 2); serve(n + 1); WAIT(sent_n == n + 3); serve(n + 2); WAIT(job(c).state == DL_DONE);
    CHECK(sent_start(n + 1) == BASE + 180 && sent_start(n + 2) == BASE + 120 && job(a).state == DL_DONE && job(d).state == DL_DONE && job(b).state == DL_CANCELLED && sent_n == n + 3);
}

/* A preview goes to another folder: it comes although the disk of the downloads is full, and does not stop them. */
static void test_preview_disk(void)
{
    LONG n = sent_n; dl_clip k = { BASE + 60, 60 }; unsigned a, b, c;
    disk_full = 1; disk_free = 0; a = dl_add("four", k, in_dir(L"w1.mp4"), 2, 0);
    WAIT(sent_n == n + 1); serve(n); WAIT(job(a).state == DL_FAILED); CHECK(job(a).error == DL_E_DISK && !dl_paused());
    b = add("four", BASE, L"w2.mp4"); WAIT(dl_paused() == 1 && job(b).state == DL_QUEUED); CHECK(sent_n == n + 1);
    disk_full = 0; c = dl_add("four", k, in_dir(L"w3.mp4"), 2, 0);
    WAIT(sent_n == n + 2); CHECK(sent_start(n + 1) == BASE + 60); serve(n + 1); WAIT(job(c).state == DL_DONE); CHECK(dl_paused() == 1 && job(b).state == DL_QUEUED);
    dl_cancel(0); disk_free = 1000000000; { int w = 800; while (dl_paused() && w--) Sleep(10); } CHECK(!dl_paused());
}

/* The next file is asked for while one is written, so two arrive before the disk is known to be full. */
static LONG two_in_vain(LONG n, unsigned a, unsigned b)
{
    WAIT(sent_n == n + 1); serve(n); WAIT(sent_n == n + 2); serve(n + 1);
    WAIT(job(a).state == DL_QUEUED && job(b).state == DL_QUEUED && dl_paused());
    CHECK(sent_n == n + 2);
    return n + 2;
}

static void test_full_disk(void)
{
    LONG n = sent_n, w = disk_writes; unsigned a, b;
    disk_full = 1;                                         /* although there seems to be space */
    a = add("four", BASE, L"d1.mp4"); b = add("four", BASE + 60, L"d2.mp4"); CHECK(!dl_paused());
    n = two_in_vain(n, a, b); disk_free = 100 * 1024 * 1024;        /* a little, but not enough */
    CHECK(!exists(L"d1.mp4") && !exists(L"d1.mp4.part") && disk_writes == w + 2);
    Sleep(700); CHECK(sent_n == n && disk_writes == w + 2); /* nothing more is asked of the camera */
    /* the reported space is wrong: tried again, but less and less often, and it is never given up */
    disk_free = 1000000000; n = two_in_vain(n, a, b);
    Sleep(250); CHECK(sent_n == n); n = two_in_vain(n, a, b);
    Sleep(600); CHECK(sent_n == n); n = two_in_vain(n, a, b);
    Sleep(1200); CHECK(sent_n == n && job(a).state == DL_QUEUED);
    /* another folder: looked at there and soon, and the files go there */
    disk_full = 0; dl_move(b, in_dir(L"moved2.mp4")); dl_move(a, in_dir(L"moved.mp4")); disk_first[0] = 0; w = GetTickCount();
    WAIT(sent_n == n + 1); CHECK(GetTickCount() - w < 400 && !wcscmp(disk_first, in_dir(L"moved.mp4")) && !dl_paused());
    /* the failed saves do not count as tries: a camera that does not answer now is asked again */
    { LONG i = n + 1; int left = 500;
      while (left-- && (job(a).state != DL_DONE || job(b).state != DL_DONE)) { if (sent_n > i) serve(i++); Sleep(10); } }
    CHECK(job(a).state == DL_DONE && job(b).state == DL_DONE);
    CHECK(exists(L"moved.mp4") && exists(L"moved2.mp4") && !exists(L"d1.mp4") && !exists(L"d2.mp4"));
    CHECK(!dl_move(a, in_dir(L"late.mp4")) && !dl_move(12345678, in_dir(L"late.mp4")) && exists(L"moved.mp4"));     /* it is where it was */
}

/* The folder is changed while a file is being written: it comes to the new place too, and is not said to be there before. */
static void test_move_while_saving(void)
{
    LONG n = sent_n, w = disk_writes; unsigned a = add("four", BASE, L"before.mp4");
    WAIT(sent_n == n + 1); disk_hold = 1; serve(n); WAIT(disk_writes == w + 1);
    CHECK(dl_move(a, in_dir(L"kept.mp4"))); disk_hold = 0;
    WAIT(sent_n == n + 2); CHECK(job(a).state == DL_ACTIVE && !exists(L"kept.mp4")); serve(n + 1);
    WAIT(job(a).state == DL_DONE); CHECK(exists(L"kept.mp4"));
    /* the old drive was full: the new one does not wait for it */
    a = add("four", BASE + 60, L"full1.mp4"); WAIT(sent_n == n + 3); disk_hold = disk_full = 1; w = disk_writes; serve(n + 2); WAIT(disk_writes == w + 1);
    dl_move(a, in_dir(L"full2.mp4")); disk_hold = 0; WAIT(job(a).state == DL_QUEUED || sent_n > n + 3); disk_full = 0; CHECK(!dl_paused());
    WAIT(sent_n == n + 4); serve(n + 3); WAIT(job(a).state == DL_DONE); CHECK(exists(L"full2.mp4") && !exists(L"full1.mp4"));
}

/* The reply to a request that was given up must not be taken for the next clip. */
static void test_late_reply(void)
{
    LONG n; unsigned a, b, size;
    BYTE *want = (BYTE *)malloc(5000);
    open_ready((void *)0x8000, "eight"); n = sent_n; a = add("eight", BASE, L"l1.mp4"); b = add("eight", BASE + 60, L"l2.mp4");
    WAIT(sent_n == n + 1); WAIT(job(a).state == DL_QUEUED && job(a).error == DL_E_NO_REPLY);
    Sleep(100); CHECK(sent_n == n + 1);
    size = make_reply(5000, 21); app_n = 0; push(sent[n].s, reply, 3000, 2048); Sleep(100); CHECK(sent_n == n + 1);
    push(sent[n].s, reply + 3000, size - 3000, 2048); CHECK(app_n == 0);
    WAIT(sent_n == n + 2); make_reply(5000, 22); memcpy(want, reply + 12, 5000); push(sent[n + 1].s, reply, size, 2048);
    WAIT(sent_n == n + 3); make_reply(5000, 23); push(sent[n + 2].s, reply, size, 2048);
    WAIT(job(a).state == DL_DONE && job(b).state == DL_DONE);
    CHECK(same_file(sent_start(n + 1) == BASE ? L"l1.mp4" : L"l2.mp4", want, 5000) && same_file(sent_start(n + 1) == BASE ? L"l2.mp4" : L"l1.mp4", reply + 12, 5000));
    free(want);
}

/* No reply at all: only another connection is safe, or the reply itself, however late it is. */
static void test_stuck(void)
{
    LONG n; unsigned a, b, c, d, size; dl_clip k = { BASE + 180, 60 }; void *s = (void *)0x9000;
    BYTE *want = (BYTE *)malloc(5000);
    open_ready(s, "nine"); n = sent_n; a = add_first("nine", BASE, L"s1.mp4"); b = add("nine", BASE + 60, L"s2.mp4"); c = add_first("nine", BASE + 120, L"s3.mp4");
    WAIT(sent_n == n + 1); CHECK(sent_start(n) == BASE); WAIT(stuck("nine") == 1); CHECK(job(a).state == DL_QUEUED && job(a).error == DL_E_NO_REPLY);
    /* the app still gets its list, and that changes nothing; neither does the end of another file */
    app_list(s); push(s, list, list_n, 2048); CHECK(app_n == list_n && !memcmp(app, list, list_n)); app_n = 0; make_reply(5000, 50); push(s, reply + 2048, 100, 100);
    Sleep(400); CHECK(app_n == 0 && sent_n == n + 2 && sent_cmd(n + 1) == 6 && stuck("nine") == 1);
    /* here it is: thrown away, and the next one is asked for after its end. The one that was not answered goes last */
    size = make_reply(5000, 51); push(s, reply, 3000, 2048); CHECK(app_n == 0 && !stuck("nine")); Sleep(60); CHECK(sent_n == n + 2); push(s, reply + 3000, size - 3000, 2048);
    WAIT(sent_n == n + 3); CHECK(app_n == 0 && sent_start(n + 2) == BASE + 120 && !exists(L"s1.mp4") && !exists(L"s3.mp4")); make_reply(5000, 52); memcpy(want, reply + 12, 5000); push(s, reply, size, 2048);
    WAIT(job(c).state == DL_DONE); CHECK(same_file(L"s3.mp4", want, 5000));
    WAIT(sent_n == n + 4); CHECK(sent_start(n + 3) == BASE + 60); push(s, reply, size, 2048); WAIT(sent_n == n + 5); CHECK(sent_start(n + 4) == BASE); WAIT(job(b).state == DL_DONE);
    /* once more, and now the connection ends: what waits is asked for on the next one */
    WAIT(stuck("nine") == 1); dl_disconnected(s); CHECK(!stuck("nine")); app_list(s); push(s, list, list_n, 2048);
    WAIT(sent_n == n + 7); CHECK(sent_start(n + 6) == BASE); push(s, reply, 1000, 2048); CHECK(job(a).state == DL_ACTIVE);
    WAIT(job(a).state == DL_FAILED); CHECK(job(a).error == DL_E_INCOMPLETE);
    /* once it did answer, it does not have to wait for the others any more */
    n = sent_n; a = add("nine", BASE, L"s4.mp4"); WAIT(sent_n == n + 1); WAIT(stuck("nine") == 1); renew(s, "nine"); WAIT(sent_n == n + 3); push(s, reply, 1000, 2048); WAIT(job(a).state == DL_QUEUED);
    app_list(s); c = add("nine", BASE + 120, L"s9.mp4"); Sleep(150); push(s, list, list_n, 2048); WAIT(sent_n == n + 5); CHECK(sent_start(n + 4) == BASE); push(s, reply, size, 2048); WAIT(sent_n == n + 6); push(s, reply, size, 2048); WAIT(job(a).state == DL_DONE && job(c).state == DL_DONE);
    /* what is saved although it is damaged keeps that, and its name, over a new connection */
    n = sent_n; a = add_keep("nine", BASE, L"s8.mp4"); WAIT(sent_n == n + 1); WAIT(stuck("nine") == 1); renew(s, "nine"); WAIT(sent_n == n + 3); make_reply(5000, 53); put(reply + 4, 3000); push(s, reply, 3012, 2048);
    WAIT(job(a).state == DL_DONE); CHECK(job(a).error == DL_E_DAMAGED && same_file(L"s8-damaged.mp4", reply + 12, 3000) && !exists(L"s8.mp4")); make_reply(5000, 54);
    /* a preview does not go last, and one that is cancelled while it is not answered counts too */
    n = sent_n; b = add("nine", BASE, L"s5.mp4"); WAIT(sent_n == n + 1); d = dl_add("nine", k, in_dir(L"s6.mp4"), 2, 0); dl_cancel(b); WAIT(stuck("nine") == 1); CHECK(sent_n == n + 1);
    b = add("nine", BASE, L"s7.mp4"); renew(s, "nine"); WAIT(sent_n == n + 3); CHECK(sent_start(n + 2) == BASE + 180); WAIT(stuck("nine") == 1); renew(s, "nine"); WAIT(sent_n == n + 5); CHECK(sent_start(n + 4) == BASE + 180);
    push(s, reply, size, 2048); WAIT(sent_n == n + 6); push(s, reply, size, 2048); WAIT(job(b).state == DL_DONE); CHECK(job(d).state == DL_DONE);
    free(want);
}

/* One file cannot hold the camera for ever, however steadily it comes. */
static void test_too_slow(void)
{
    LONG n; unsigned a, b, at; void *s = (void *)0xA000; DWORD t;
    open_ready(s, "ten"); n = sent_n; a = add("ten", BASE, L"t1.mp4"); WAIT(sent_n == n + 1);
    make_reply(40000, 60); for (at = 0; at < 40012; at += 2000) { push(s, reply + at, 40012 - at < 2000 ? 40012 - at : 2000, 2048); Sleep(20); }      /* slow, but not too slow */
    WAIT(job(a).state == DL_DONE); CHECK(same_file(L"t1.mp4", reply + 12, 40000));
    n = sent_n; a = add("ten", BASE + 60, L"t2.mp4"); b = add("ten", BASE + 120, L"t3.mp4"); WAIT(sent_n == n + 1); t = GetTickCount(); make_reply(60000, 61); push(s, reply, 12, 12);
    for (at = 12; at < 60000 && job(a).state == DL_ACTIVE; at += 40) { push(s, reply + at, 40, 40); Sleep(20); }
    t = GetTickCount() - t; CHECK(t > 1400 && t < 2500 && job(a).state == DL_FAILED && job(a).error == DL_E_TOO_SLOW && !dl_hopeless(job(a).error));
    /* the rest is still coming: nothing else is asked for before its end, and neither the app nor the next file gets it */
    app_n = 0; for (n = sent_n, t = 0; t < 20; t++, at += 40) { push(s, reply + at, 40, 40); Sleep(20); } CHECK(app_n == 0 && sent_n == n && !stuck("ten"));
    WAIT(sent_n == n + 1); push(s, reply + at, 40, 40); make_reply(5000, 62); push(s, reply, 5012, 2048); WAIT(job(b).state == DL_DONE); CHECK(same_file(L"t3.mp4", reply + 12, 5000) && !exists(L"t2.mp4"));
    /* the same without a length, and after it was cancelled */
    n = sent_n; a = add("ten", BASE, L"t4.mp4"); b = add("ten", BASE + 60, L"t5.mp4"); WAIT(sent_n == n + 1); make_reply(60000, 63); put(reply + 4, 0); push(s, reply, 12, 12); t = GetTickCount(); dl_cancel(a);
    for (at = 12; at < 60000 && GetTickCount() - t < 1900; at += 40) { push(s, reply + at, 40, 40); Sleep(20); } CHECK(sent_n == n + 1); WAIT(sent_n == n + 2); make_reply(5000, 64); push(s, reply, 5012, 2048); WAIT(job(b).state == DL_DONE);
}

/* A video of that size, as the camera sends it. */
static BYTE *make_big(unsigned size, int declared)
{
    BYTE *p = (BYTE *)calloc(1, size + 12); unsigned k = size - 24;
    put(p, 1); put(p + 4, declared ? size : 0); memcpy(p + 12, "\0\0\0\x18" "ftypisom", 12);
    p[36] = (BYTE)(k >> 24); p[37] = (BYTE)(k >> 16); p[38] = (BYTE)(k >> 8); p[39] = (BYTE)k; memcpy(p + 40, "mdat", 4);
    return p;
}
static unsigned file_size(const WCHAR *name) { WIN32_FILE_ATTRIBUTE_DATA d; return GetFileAttributesExW(in_dir(name), GetFileExInfoStandard, &d) ? d.nFileSizeLow : 0; }

/* The memory for a file: once if its length is known, and not without a limit if it is not. */
static void test_memory(void)
{
    const unsigned MB = 1 << 20; LONG n; unsigned a, i; void *s = (void *)0xB000; BYTE *p;
    static const struct { unsigned size; int declared, fits; } big[] = { { 33 << 20, 1, 1 }, { 32 << 20, 0, 1 }, { (32 << 20) + 1, 0, 0 }, { (128 << 20) + 1, 1, 0 } };
    open_ready(s, "eleven");
    for (i = 0; i < 4; i++) {
        WCHAR name[16]; swprintf(name, 16, L"big%u.mp4", i); n = sent_n; a = add("eleven", BASE, name); WAIT(sent_n == n + 1);
        p = make_big(big[i].size, big[i].declared); grow_calls = 0; grow_most = 0; push(s, p, big[i].size + 12, 2048); free(p);
        WAIT(job(a).state == (big[i].fits ? DL_DONE : DL_FAILED)); CHECK(file_size(name) == (big[i].fits ? big[i].size : 0) && job(a).error == (big[i].fits ? DL_OK : DL_E_TOO_LARGE));
        if (big[i].declared) CHECK(grow_calls == big[i].fits && grow_most == (big[i].fits ? big[i].size + 4 : 0)); else CHECK(grow_most >= 32 * MB && grow_most <= 32 * MB + 4);
    }
    /* there is none now: not the fault of the recording */
    n = sent_n; a = add("eleven", BASE, L"none_left.mp4"); WAIT(sent_n == n + 1); grow_fails = 1; make_reply(5000, 70); push(s, reply, 5012, 2048); WAIT(job(a).state == DL_QUEUED); grow_fails = 0;
    CHECK(job(a).error == DL_E_INCOMPLETE); WAIT(sent_n == n + 2); push(s, reply, 5012, 2048); WAIT(job(a).state == DL_DONE); CHECK(same_file(L"none_left.mp4", reply + 12, 5000));
}

/* 100 MB stay free. The camera is not even asked for what would take some of that. */
static void test_space(void)
{
    const LONGLONG spare = 100 << 20; LONG n; unsigned a, b, c, at; void *s = (void *)0xC000; dl_clip k = { BASE + 180, 60 };
    open_ready(s, "twelve"); n = sent_n; disk_free = spare + (16 << 20) - 1;       /* nothing is known about its files yet */
    a = add("twelve", BASE, L"r\\r1.mp4"); WAIT(dl_paused() == 1); CHECK(sent_n == n && job(a).state == DL_QUEUED && job(a).error == DL_OK && !wcscmp(disk_asked, in_dir(L"r\\r1.mp4")));
    Sleep(500); CHECK(sent_n == n && dl_paused() == 1); disk_free++; WAIT(sent_n == n + 1); CHECK(!dl_paused());        /* goes on by itself */
    make_reply(40000, 80); push(s, reply, 40012, 2048); WAIT(job(a).state == DL_DONE);
    /* now it is: as much as the largest one, and what is still coming counts too */
    disk_free = spare + 40004 - 1; a = add("twelve", BASE, L"r\\r2.mp4"); WAIT(dl_paused() == 1); CHECK(sent_n == n + 1);
    disk_free++; b = add("twelve", BASE + 60, L"r\\r3.mp4"); { int w = 600; while (sent_n == n + 1 && w--) Sleep(5); } CHECK(sent_n == n + 2);
    WAIT(dl_paused() == 1); push(s, reply, 40012, 2048); WAIT(job(a).state == DL_DONE); Sleep(300); CHECK(sent_n == n + 2 && job(b).state == DL_QUEUED);
    /* a preview goes elsewhere */
    c = dl_add("twelve", k, in_dir(L"r\\r4.mp4"), 2, 0); WAIT(sent_n == n + 3); CHECK(sent_start(n + 2) == BASE + 180); push(s, reply, 40012, 2048); WAIT(job(c).state == DL_DONE); CHECK(dl_paused() == 1);
    disk_free = spare + 80008; { int w = 900; while (sent_n == n + 3 && w--) Sleep(5); } CHECK(sent_n == n + 4); push(s, reply, 40012, 2048); WAIT(job(b).state == DL_DONE);
    /* something else fills the disk while the one before is coming */
    disk_free = 1000000000; a = add("twelve", BASE, L"r\\r5.mp4"); b = add("twelve", BASE + 60, L"r\\r6.mp4"); WAIT(sent_n == n + 5); push(s, reply, 2000, 2000); Sleep(60); CHECK(!dl_paused()); disk_free = 0;
    for (at = 2000; at < 30000 && !dl_paused(); at += 200) { push(s, reply + at, 200, 200); Sleep(20); } CHECK(dl_paused() == 1 && at > 2000); push(s, reply + at, 40012 - at, 2048);
    WAIT(job(a).state == DL_DONE); Sleep(300); CHECK(sent_n == n + 5 && job(b).state == DL_QUEUED);
    dl_cancel(0); disk_free = 1000000000; { int w = 900; while (dl_paused() && w--) Sleep(10); } CHECK(!dl_paused());
}

/* The drive is not there: nothing is asked for, nothing is lost. */
static void test_no_drive(void)
{
    LONG n = sent_n; unsigned a, b;
    disk_gone = 1; a = add("four", BASE, L"g1.mp4"); b = add("four", BASE + 60, L"g2.mp4");
    WAIT(dl_paused() == 2); Sleep(500); CHECK(sent_n == n && job(a).state == DL_QUEUED);
    disk_gone = 0; WAIT(sent_n == n + 1); CHECK(!dl_paused());
    disk_gone = 1; serve(n); WAIT(dl_paused() == 2 && job(a).state == DL_QUEUED);      /* it goes away during the transfer */
    if (sent_n == n + 2) serve(n + 1);
    Sleep(300); CHECK(job(b).state == DL_QUEUED); n = sent_n; disk_gone = 0;
    WAIT(sent_n == n + 1); serve(n); WAIT(sent_n == n + 2); serve(n + 1);
    WAIT(job(a).state == DL_DONE && job(b).state == DL_DONE); CHECK(exists(L"g1.mp4") && exists(L"g2.mp4"));
}

/* Lost connections do not use up the tries, but one clip cannot hold up the others for ever. */
static void test_drops(void)
{
    LONG n; int i; void *s = (void *)0x7000; unsigned a;
    dl_opened(s, "seven", "m", NULL); a = add("seven", BASE, L"drop.mp4");
    for (i = 1; i <= 12; i++) {
        app_list(s); n = sent_n; push(s, list, list_n, 2048);
        WAIT(sent_n == n + 1); dl_disconnected(s);
        CHECK(job(a).state == (i < 12 ? DL_QUEUED : DL_FAILED));
    }
    CHECK(job(a).error == DL_E_INCOMPLETE);
}

/* The length that was sent is too small: the video ends in the middle of its data. */
static void test_cut_short(void)
{
    LONG n = sent_n; unsigned a = add("four", BASE, L"cut.mp4");
    WAIT(sent_n == n + 1); make_reply(5000, 24); put(reply + 4, 3000); push(sent[n].s, reply, 3012, 2048);
    WAIT(job(a).state == DL_QUEUED && job(a).error == DL_E_DAMAGED); CHECK(!exists(L"cut.mp4"));
    WAIT(sent_n == n + 2); serve(n + 1); WAIT(job(a).state == DL_DONE);
}

/* All that the camera has of it: it says 3000 bytes, and sends them, but the last part of the video is longer. */
static void serve_cut(LONG i, BYTE seed) { make_reply(5000, seed); put(reply + 4, 3000); push(sent[i].s, reply, 3012, 2048); }

/* Saved although it is damaged, because the user wants it: only this job, and only what really came to its end. */
static void test_keep_damaged(void)
{
    LONG n = sent_n; int i; unsigned a, b;
    a = add("four", BASE, L"k.1\\kd.mp4");                  /* without that, it is given up after three tries, and nothing is saved */
    for (i = 0; i < 3; i++) { WAIT(sent_n == n + i + 1); serve_cut(n + i, 31); }
    WAIT(job(a).state == DL_FAILED); CHECK(job(a).error == DL_E_DAMAGED && !job(a).keep && !exists(L"k.1\\kd.mp4") && !exists(L"k.1\\kd-damaged.mp4"));
    n = sent_n; a = add_keep("four", BASE, L"k.1\\kd.mp4"); b = add("four", BASE + 60, L"k.1\\after.mp4"); WAIT(sent_n == n + 1); CHECK(job(a).keep && !job(b).keep && sent_start(n) == BASE); serve_cut(n, 32);
    WAIT(job(a).state == DL_DONE); CHECK(job(a).error == DL_E_DAMAGED && same_file(L"k.1\\kd-damaged.mp4", reply + 12, 3000) && !exists(L"k.1\\kd.mp4") && !exists(L"k.1\\kd-damaged.mp4.part"));
    WAIT(sent_n == n + 2); serve_cut(n + 1, 33); WAIT(job(b).state == DL_QUEUED && job(b).error == DL_E_DAMAGED); dl_cancel(b); CHECK(!exists(L"k.1\\after-damaged.mp4"));     /* the next one is not kept */
    /* the camera has all of it this time: an ordinary recording */
    n = sent_n; a = add_keep("four", BASE, L"kw.mp4"); WAIT(sent_n == n + 1); serve(n); WAIT(job(a).state == DL_DONE); CHECK(job(a).error == DL_OK && exists(L"kw.mp4") && !exists(L"kw-damaged.mp4"));
    /* the transfer stops early each time, once without a length: nothing is saved */
    n = sent_n; a = add_keep("four", BASE, L"ks.mp4"); WAIT(sent_n == n + 1); make_reply(5000, 34); push(sent[n].s, reply, 3012, 2048);
    WAIT(job(a).state == DL_QUEUED && job(a).error == DL_E_INCOMPLETE); WAIT(sent_n == n + 2); put(reply + 4, 0); push(sent[n + 1].s, reply, 3012, 2048);
    WAIT(sent_n == n + 3); CHECK(job(a).error == DL_OK && job(a).state == DL_ACTIVE); push(sent[n + 2].s, reply, 3012, 2048); WAIT(job(a).state == DL_FAILED); CHECK(job(a).error == DL_E_INCOMPLETE && !exists(L"ks.mp4") && !exists(L"ks-damaged.mp4"));
    /* what is no video is refused all the same */
    n = sent_n; a = add_keep("four", BASE, L"kf.mp4"); WAIT(sent_n == n + 1); make_reply(5000, 35); memcpy(reply + 16, "free", 4); put(reply + 4, 3000); push(sent[n].s, reply, 3012, 2048);
    WAIT(job(a).state == DL_FAILED); CHECK(job(a).error == DL_E_REFUSED && !exists(L"kf.mp4") && !exists(L"kf-damaged.mp4"));
    /* it is there already: that file stays as it is */
    n = sent_n; a = add_keep("four", BASE, L"k.1\\kd.mp4"); WAIT(sent_n == n + 1); serve_cut(n, 36); WAIT(job(a).state == DL_SKIPPED); CHECK(job(a).error == DL_E_DAMAGED && !same_file(L"k.1\\kd-damaged.mp4", reply + 12, 3000) && exists(L"k.1\\kd-damaged.mp4"));
    /* the disk is full, and then it goes to another folder */
    n = sent_n; disk_full = 1; a = add_keep("four", BASE, L"kq.mp4"); WAIT(sent_n == n + 1); serve_cut(n, 37); WAIT(dl_paused() == 1 && job(a).state == DL_QUEUED);
    disk_full = 0; dl_move(a, in_dir(L"km.mp4")); WAIT(sent_n == n + 2); serve_cut(n + 1, 38); WAIT(job(a).state == DL_DONE); CHECK(job(a).error == DL_E_DAMAGED && same_file(L"km-damaged.mp4", reply + 12, 3000) && !exists(L"kq-damaged.mp4") && !exists(L"km.mp4"));
    /* the folder is changed while it is written */
    n = sent_n; { LONG w = disk_writes; a = add_keep("four", BASE, L"kx.mp4"); WAIT(sent_n == n + 1); disk_hold = 1; serve_cut(n, 39); WAIT(disk_writes == w + 1); }
    dl_move(a, in_dir(L"ky.mp4")); disk_hold = 0; WAIT(sent_n == n + 2); serve_cut(n + 1, 40); WAIT(job(a).state == DL_DONE); CHECK(exists(L"ky-damaged.mp4") && job(a).error == DL_E_DAMAGED);
}

/* What failed is forgotten with the later job that was done, but not what failed after that, or for another clip or camera. */
static void test_forget_failed(void)
{
    LONG n; unsigned a, b, c, d, e, f, g;
    n = sent_n; a = add("four", BASE, L"in_the_way.mp4"); WAIT(sent_n == n + 1); serve(n); WAIT(job(a).state == DL_DONE); dl_forget("four", ~0u, ~0u);
    n = sent_n; f = add("one", BASE, L"in_the_way.mp4\\w.mp4"); WAIT(sent_n == n + 1); serve(n); WAIT(job(f).state == DL_FAILED);
    n = sent_n; a = add("four", BASE, L"in_the_way.mp4\\x.mp4"); WAIT(sent_n == n + 1); serve(n); WAIT(job(a).state == DL_FAILED);
    b = add("four", BASE + 60, L"in_the_way.mp4\\y.mp4"); WAIT(sent_n == n + 2); serve(n + 1); WAIT(job(b).state == DL_FAILED);
    c = add("four", BASE, L"z1.mp4"); WAIT(sent_n == n + 3); serve(n + 2); WAIT(job(c).state == DL_DONE);
    d = add("four", BASE + 120, L"z2.mp4"); WAIT(sent_n == n + 4); serve(n + 3); WAIT(job(d).state == DL_DONE);
    e = add("four", BASE + 120, L"in_the_way.mp4\\z.mp4"); WAIT(sent_n == n + 5); serve(n + 4); WAIT(job(e).state == DL_FAILED);
    dl_forget("four", ~0u, c); CHECK(job(a).id && job(c).id);
    dl_forget("four", BASE - 1, ~0u); CHECK(job(a).id && job(c).id);
    dl_forget("four", ~0u, ~0u); CHECK(!job(a).id && !job(c).id && !job(d).id && job(b).state == DL_FAILED && job(e).state == DL_FAILED && job(f).state == DL_FAILED);
    /* one that waits again is not touched */
    n = sent_n; g = add("four", BASE + 60, L"z3.mp4"); WAIT(sent_n == n + 1); dl_forget("four", ~0u, ~0u); CHECK(job(g).state == DL_ACTIVE && job(b).id); serve(n); WAIT(job(g).state == DL_DONE);
    dl_forget("four", ~0u, ~0u); CHECK(!job(g).id && !job(b).id);
}

static void test_bad_lists(void)
{
    BYTE m[12] = {0}; dl_clip k[8]; LONG n = sent_n; unsigned a;
    put(m, 6); put(m + 4, 0x7FFFFFFF);
    app_list(S1); push(S1, m, 12, 12); CHECK(app_n == 12 && dl_clips("one", k, 8) == 4);
    app_list(S1); push(S1, list, 28, 28); CHECK(app_n == 28);              /* a list that stops early still ends */
    a = add("one", BASE, L"after.mp4"); WAIT(sent_n == n + 3); CHECK(sent_cmd(n + 2) == 1);
    CHECK(dl_clips("one", k, 8) == 4);                     /* but does not replace the whole one */
    dl_opened((void *)0x6000, "six", "m", NULL); app_list((void *)0x6000); push((void *)0x6000, list, 28, 28);
    WAIT(dl_clips("six", k, 8) == 2);                      /* it is better than nothing */
    { dl_camera c[32]; unsigned i, all = dl_cameras(c, 32); for (i = 0; i < all && strcmp(c[i].did, "six"); i++) ; CHECK(i < all && c[i].connected && !c[i].listed); }
    dl_cancel(0); CHECK(job(a).state == DL_CANCELLED);
}

/* When the app does not ask for the list (for example in a hidden cell), the module asks for it itself. */
static void test_list_refresh(void)
{
    void *const s = (void *)0xD100, *const other = (void *)0xD200, *const idle = (void *)0xD300;
    BYTE list5[4096]; unsigned list5_n;
    dl_clip clips[8]; dl_camera cams[32];
    LONG n; unsigned a, b, first, i, gen = 0, total;
    /* close earlier sessions so only these talk */
    for (i = 0; i < 6; i++) { void *old[] = { S1, S3, S4, S5, (void *)0x6000, (void *)0x8000 }; dl_closed(old[i], dl_closing(old[i])); }
    for (i = 0; i < 4; i++) { void *old[] = { (void *)0x9000, (void *)0xA000, (void *)0xB000, (void *)0xC000 }; dl_closed(old[i], dl_closing(old[i])); }

    /* a 5-clip list (one new recording) */
    memcpy(list5, list, list_n); put(list5 + 4, (list_n - 12) + 8);
    put(list5 + list_n, BASE + 360); put(list5 + list_n + 4, 60);
    list5_n = list_n + 8;

    test_list_ms = 600;
    /* an opened session without any reply yet is not asked */
    n = sent_n; dl_opened(idle, "noready", "m", NULL); Sleep(750); CHECK(sent_n == n);
    dl_closed(idle, dl_closing(idle));

    /* unanswered own list on a session without any file downloads: late reply is kept from the app, and app_own clears */
    test_list_ms = 1200;
    open_ready(idle, "fresh"); n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    Sleep(400); CHECK(!stuck("fresh") && sent_n == n + 1);
    app_n = 0; push(idle, list, list_n, 2048); CHECK(app_n == 0);
    app_list(idle); CHECK(sent_n == n + 2);
    push(idle, list5, list5_n, 2048); CHECK(app_n == list5_n);
    dl_closed(idle, dl_closing(idle));
    test_list_ms = 600;

    /* hidden cell: no request before the age, then a 4-byte command 6; its reply stays here and updates the clips */
    open_ready(s, "refresh"); n = sent_n; app_n = 0;
    for (i = 0, total = dl_cameras(cams, 32); i < total; i++) if (!strcmp(cams[i].did, "refresh")) gen = cams[i].list;
    Sleep(250); CHECK(sent_n == n);
    WAIT(sent_n == n + 1); CHECK(sent[n].s == s && sent[n].n == 4 && sent_cmd(n) == 6);
    push(s, list5, list5_n, 36);
    CHECK(app_n == 0 && dl_clips("refresh", clips, 8) == 5 && clips[4].start == BASE + 360);
    for (i = 0, total = dl_cameras(cams, 32); i < total; i++) if (!strcmp(cams[i].did, "refresh")) CHECK(cams[i].list == gen + 1 && cams[i].listed);
    /* unchanged list: still refreshes, does not bump list generation */
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent[n].s == s && sent_cmd(n) == 6);
    push(s, list5, list5_n, 2048); CHECK(app_n == 0);
    for (i = 0, total = dl_cameras(cams, 32); i < total; i++) if (!strcmp(cams[i].did, "refresh")) CHECK(cams[i].list == gen + 1);

    /* if the app keeps refreshing on time, the module never asks */
    for (i = 0; i < 3; i++) {
        Sleep(300); n = sent_n; app_list(s); CHECK(sent_n == n + 1 && sent_cmd(n) == 6);
        push(s, list5, list5_n, 2048); CHECK(app_n == list5_n);
    }
    /* while the app's own request is running past list_age, the module does not send another one */
    test_list_ms = 900;
    Sleep(550); n = sent_n; app_list(s); CHECK(sent_n == n + 1);
    for (i = 0; i < 6; i++) { push(s, list5 + i * 12, 12, 12); Sleep(70); }        /* reaches 970 ms > list_age while app reply streams */
    CHECK(sent_n == n + 1);
    push(s, list5 + 72, list5_n - 72, 2048); CHECK(app_n == list5_n);
    Sleep(250); CHECK(sent_n == n + 1);
    test_list_ms = 600;

    /* if the app asks while our own list request is running, it waits in the same queue and gets its reply afterwards */
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    app_list(s); CHECK(sent_n == n + 1);                    /* held back, not sent on top of ours */
    push(s, list, list_n, 36); CHECK(app_n == 0 && dl_clips("refresh", clips, 8) == 4);
    WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 6);
    push(s, list5, list5_n, 2048); CHECK(app_n == list5_n && dl_clips("refresh", clips, 8) == 5);

    /* a partial app list does not reset the timer for a whole list */
    Sleep(250); n = sent_n; app_list(s); push(s, list, 28, 28); CHECK(app_n == 28);
    WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 6);     /* module asks after the original whole list aged out */
    app_n = 0; push(s, list5, list5_n, 2048); CHECK(app_n == 0 && dl_clips("refresh", clips, 8) == 5);

    /* during a file download: never cuts in; goes out between two files, before the next file */
    n = sent_n; a = add("refresh", BASE, L"rf1.mp4"); b = add("refresh", BASE + 60, L"rf2.mp4");
    WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 1 && sent_start(n) == BASE);
    make_reply(5000, 91);
    for (i = 0; i < 28; i++) { push(s, reply + i * 100, 100, 100); Sleep(25); }   /* steady transfer past list_age */
    CHECK(sent_n == n + 1);                                 /* nothing sent mid-file */
    app_n = 0; push(s, reply + 2800, 5012 - 2800, 2048);
    WAIT(job(a).state == DL_DONE);
    WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 6 && sent[n + 1].n == 4);     /* list between the two files */
    Sleep(80); CHECK(sent_n == n + 2);                      /* next file waits for the list reply */
    push(s, list5, list5_n, 2048); CHECK(app_n == 0);
    WAIT(sent_n == n + 3); CHECK(sent_cmd(n + 2) == 1 && sent_start(n + 2) == BASE + 60);
    /* during the second file, the app queues its own list request: that one goes first and our own does not run */
    for (i = 0; i < 28; i++) { push(s, reply + i * 100, 100, 100); Sleep(25); }
    app_list(s); CHECK(sent_n == n + 3);
    push(s, reply + 2800, 5012 - 2800, 2048); WAIT(job(b).state == DL_DONE);
    WAIT(sent_n == n + 4); CHECK(sent_cmd(n + 3) == 6);
    push(s, list5, list5_n, 2048); CHECK(app_n == list5_n);
    Sleep(250); CHECK(sent_n == n + 4);

    /* unanswered list request: clears after T_NO_REPLY, does not mark stuck, does not spam, lets files run, retries after list_age */
    test_list_ms = 1200;
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    Sleep(400); CHECK(!stuck("refresh") && sent_n == n + 1);
    app_n = 0; push(s, list, list_n, 2048); CHECK(app_n == 0);                    /* late list while idle is kept from the app */
    a = add("refresh", BASE + 120, L"rf3.mp4"); WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 1);
    push(s, list, list_n, 2048); CHECK(app_n == 0);                               /* late list while F_ASKED is ignored and kept from app */
    serve(n + 1); WAIT(job(a).state == DL_DONE);
    WAIT(sent_n == n + 3); CHECK(sent_cmd(n + 2) == 6);                           /* tried again after list_age */
    app_n = 0; push(s, list5, list5_n, 2048); CHECK(app_n == 0);
    test_list_ms = 600;

    /* partial reply to our own list request: does not overwrite the whole list and does not tight-loop */
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    app_n = 0; push(s, list, 28, 28); CHECK(app_n == 0);
    Sleep(300); CHECK(dl_clips("refresh", clips, 8) == 5 && sent_n == n + 1);
    WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 6);
    push(s, list5, list5_n, 2048); CHECK(app_n == 0);

    /* send failure: holds for T_RETRY even if the worker wakes early, and succeeds once sending works again */
    send_result = -1; n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    a = add("refresh", BASE + 180, L"rf_hold.mp4"); dl_cancel(a);
    Sleep(20); CHECK(sent_n == n + 1); send_result = 0;
    WAIT(sent_n == n + 2); CHECK(sent_cmd(n + 1) == 6);
    app_n = 0; push(s, list5, list5_n, 2048); CHECK(app_n == 0);

    /* over-large list reply to our own request: kept from the app, keeps the existing whole list, frees the channel after T_IDLE */
    { BYTE huge[12] = {0}; put(huge, 6); put(huge + 4, 0x7FFFFFFF);
      n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
      app_n = 0; push(s, huge, 12, 12); CHECK(app_n == 0 && dl_clips("refresh", clips, 8) == 5);
      Sleep(430); app_list(s); CHECK(sent_n == n + 2);
      push(s, list5, list5_n, 2048); CHECK(app_n == list5_n); }

    /* disconnect while our own list request is in flight: clears app_own so the next app request goes right out */
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    dl_disconnected(s);
    app_list(s); CHECK(sent_n == n + 2);
    push(s, list5, list5_n, 2048); CHECK(app_n == list5_n);

    /* reply arriving while closing: kept from the app, and does not overwrite a newer session's list */
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    first = dl_closing(s);
    dl_opened(other, "refresh", "model", NULL); app_list(other); push(other, list5, list5_n, 2048); CHECK(dl_clips("refresh", clips, 8) == 5);
    app_n = 0; push(s, list, list_n, 36); CHECK(app_n == 0 && dl_clips("refresh", clips, 8) == 5);
    /* closing session never sends another list request */
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent[n].s == other && sent_cmd(n) == 6);
    dl_closed(s, first);
    /* split reply across dl_closing: neither part leaks to the app */
    app_n = 0; push(other, list5, 36, 36); first = dl_closing(other); push(other, list5 + 36, list5_n - 36, 36); CHECK(app_n == 0);
    dl_closed(other, first);

    /* two sessions for the same camera: only one asks, and a whole list resets both */
    open_ready(s, "pair"); open_ready(other, "pair");
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    Sleep(200); CHECK(sent_n == n + 1);
    app_n = 0; push(sent[n].s, list5, list5_n, 2048); CHECK(app_n == 0 && dl_clips("pair", clips, 8) == 5);
    Sleep(250); CHECK(sent_n == n + 1);
    dl_closed(s, dl_closing(s)); dl_closed(other, dl_closing(other));

    /* a session whose initial list stopped early (ready, not listed) gets a whole list on refresh */
    dl_opened(s, "partial", "m", NULL); app_list(s); push(s, list, 28, 28);
    WAIT(dl_clips("partial", clips, 8) == 2);
    n = sent_n; WAIT(sent_n == n + 1); CHECK(sent_cmd(n) == 6);
    app_n = 0; push(s, list5, list5_n, 2048); CHECK(app_n == 0 && dl_clips("partial", clips, 8) == 5);
    for (i = 0, total = dl_cameras(cams, 32); i < total; i++) if (!strcmp(cams[i].did, "partial")) CHECK(cams[i].listed);
    /* stuck session does not send list refreshes */
    n = sent_n; a = add("partial", BASE, L"rf_stuck.mp4"); WAIT(sent_n == n + 1 && sent_cmd(n) == 1);
    WAIT(stuck("partial") == 1); dl_cancel(a);
    n = sent_n; Sleep(750); CHECK(sent_n == n);
    dl_closed(s, dl_closing(s));
    test_list_ms = 100000;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    swprintf(dir, MAX_PATH, L"%hs", argv[1]);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);     /* the times are short: another program must not make a pause in a transfer */
    if (!dl_start(fake_send)) return 2;
    make_list();
    test_list(); test_download(); test_no_length(); test_first_word(); test_existing(); test_failures();
    test_cancel(); test_connections(); test_closing(); test_two_sessions(); test_order(); test_preview(); test_preview_disk(); test_full_disk(); test_move_while_saving(); test_late_reply(); test_stuck(); test_too_slow(); test_memory(); test_space(); test_no_drive(); test_drops(); test_cut_short(); test_keep_damaged(); test_forget_failed(); test_bad_lists(); test_list_refresh();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
