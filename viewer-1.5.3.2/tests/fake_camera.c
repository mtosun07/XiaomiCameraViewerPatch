/* Stands in for libmiss.dll. Every session is a camera that answers list and file requests. */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef void (__cdecl *rdt_cb)(void *, const BYTE *, int, void *);
static rdt_cb g_rdt;
static volatile LONG g_open;
typedef struct { void *s; BYTE m[64]; } req_t;
__declspec(dllexport) DWORD fake_base;                      /* start of the oldest recording */
__declspec(dllexport) DWORD fake_newer;                     /* a full card: so many new ones took the place of the oldest */
__declspec(dllexport) DWORD fake_damaged;                   /* start of one that ends in the middle of its data */
__declspec(dllexport) DWORD fake_refused;                   /* start of one that is not sent */
__declspec(dllexport) void *fake_late;                      /* a part of a file still comes while this session is being closed */

static void push(void *s, const BYTE *d, int n) { int i; for (i = 0; i < n && g_open; i += 2048) { g_rdt(s, d + i, n - i < 2048 ? n - i : 2048, NULL); if (n > 20000) Sleep(2); } }
static DWORD WINAPI answer(void *p)
{
    req_t *r = (req_t *)p; DWORD cmd, start, i, n;
    BYTE *b = (BYTE *)calloc(1, 300000);
    memcpy(&cmd, r->m, 4); memcpy(&start, r->m + 8, 4); Sleep(50);
    if (cmd == 6) {
        n = 300; ((DWORD *)b)[0] = 6; ((DWORD *)b)[1] = n * 8;
        for (i = 0; i < n; i++) { ((DWORD *)b)[3 + i * 2] = fake_base + (i + fake_newer) * 1200; ((DWORD *)b)[4 + i * 2] = 0x13C; }
        push(r->s, b, (int)(12 + n * 8));
    } else if (cmd == 1) {
        n = 200000; ((DWORD *)b)[0] = 1; ((DWORD *)b)[1] = n;
        memcpy(b + 12, "\0\0\0\x18" "ftypisom", 12); memcpy(b + 44, &start, 4);
        if (start == fake_base + 2 * 1200 || start == fake_refused) memcpy(b + 16, "free", 4);  /* this one is not a video */
        if (start == fake_damaged) memcpy(b + 36, "\0\x0f\0\0mdat", 8);
        push(r->s, b, (int)(12 + n));
    }
    free(b); free(r); return 0;
}
int __cdecl f_rpc(int a) { return a + 75; }
int __cdecl f_cmd(void *s, int a) { (void)s; return a + 82; }
int __cdecl f_close(void *s) { static BYTE part[2048]; if (s == fake_late) { memset(part, 0xAB, sizeof part); g_rdt(s, part, sizeof part, NULL); } InterlockedDecrement(&g_open); return 7; }
void *__cdecl f_open(void **dev, void *user) { (void)dev; (void)user; return (void *)(0x1000 * InterlockedIncrement(&g_open)); }
int __cdecl f_send(void *s, const void *d, unsigned n)
{ req_t *r = (req_t *)calloc(1, sizeof *r); r->s = s; memcpy(r->m, d, n < 64 ? n : 64); CloseHandle(CreateThread(NULL, 0, answer, r, 0, NULL)); return 0; }
void __cdecl f_reg(void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h, void *i)
{ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; g_rdt = (rdt_cb)i; }
