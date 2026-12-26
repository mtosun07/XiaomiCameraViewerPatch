/* Loaded by the patched EXE in place of libmiss.dll, under the name libmiss.rec.
 * libmiss.dll stays where it is and does the work; this file passes the six
 * functions on that the EXE uses, and lets download.c follow the file channel.
 */
#define WIN32_LEAN_AND_MEAN
#include "download.h"
#include "window.h"

typedef void *(__cdecl *open_fn)(void **dev, void *user);
typedef int   (__cdecl *close_fn)(void *session);
typedef void  (__cdecl *register_fn)(void *, void *, void *, void *, void *, void *, void *, void *, void *);
typedef int   (__cdecl *disconnect_cb)(void *session, int error, void *user);
typedef void  (__cdecl *rdt_cb)(void *session, const BYTE *data, int len, void *user);

static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
static int g_enabled;
static open_fn o_open;
static close_fn o_close;
static dl_send_fn o_send;
static register_fn o_register;
static disconnect_cb o_on_disconnect;
static rdt_cb o_on_rdt;

static BOOL CALLBACK init(PINIT_ONCE once, void *arg, void **ctx)
{
    HMODULE real = GetModuleHandleW(L"libmiss.dll");       /* loaded, see x_rpc */
    (void)once; (void)arg; (void)ctx;
    if (real) {
        o_close    = (close_fn)GetProcAddress(real, (LPCSTR)79);
        o_open     = (open_fn)GetProcAddress(real, (LPCSTR)80);
        o_send     = (dl_send_fn)GetProcAddress(real, (LPCSTR)85);
        o_register = (register_fn)GetProcAddress(real, (LPCSTR)93);
    }
    g_enabled = o_send && dl_start(o_send);
    return TRUE;
}
static void ensure(void) { InitOnceExecuteOnce(&g_once, init, NULL, NULL); }

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, void *reserved)
{
    (void)reserved;
    if (why == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(self); window_register(self); }
    return TRUE;
}

/* ---- callbacks from libmiss.dll ---- */

static void __cdecl on_rdt(void *session, const BYTE *data, int len, void *user)
{
    if (g_enabled && len > 0 && dl_received(session, data, (unsigned)len)) return;
    if (o_on_rdt) o_on_rdt(session, data, len, user);
}

static int __cdecl on_disconnect(void *session, int error, void *user)
{
    if (g_enabled) dl_disconnected(session);
    return o_on_disconnect ? o_on_disconnect(session, error, user) : 0;
}

/* ---- exports ---- */

/* Two functions are passed on untouched, whatever their arguments are.
   Importing them also makes Windows load libmiss.dll before this module. */
__declspec(dllimport) void __cdecl real_rpc(void);
__declspec(dllimport) void __cdecl real_cmd(void);
__declspec(naked) void __cdecl x_rpc(void) { __asm jmp dword ptr real_rpc }
__declspec(naked) void __cdecl x_cmd(void) { __asm jmp dword ptr real_cmd }

/* The name of the camera is not among the arguments. The only caller, 0x4C381B in
 * the EXE, has its client object in [ebp-10h]. The object has the arguments at +48h
 * and the device at +68h; the device has its ID at +2Ch and its name at +38h. */
static const WCHAR *camera_name(void **dev, const BYTE *return_to, const BYTE *caller, WCHAR *out)
{
    const BYTE *client, *device;
    if (return_to != (const BYTE *)GetModuleHandleW(NULL) + 0xC3820) return NULL;
    client = *(const BYTE *const *)(caller - 0x10);
    if (!client || *(void **const *)(client + 0x48) != dev) return NULL;
    device = *(const BYTE *const *)(client + 0x68);
    return device && window_read_name(device + 0x2C, device + 0x38, (const char *)dev[0], out, DL_NAME_LEN) ? out : NULL;
}

static void *__cdecl open_session(void **dev, void *user, const BYTE *return_to, const BYTE *caller)
{
    void *session;
    WCHAR name[DL_NAME_LEN];
    ensure();
    if (!o_open) return NULL;
    session = o_open(dev, user);
    if (g_enabled && session && dev && dev[0])
        dl_opened(session, (const char *)dev[0], (const char *)dev[2], camera_name(dev, return_to, caller, name));
    return session;
}

__declspec(naked) void __cdecl x_open(void)
{
    __asm {
        push ebp                    /* frame of the caller */
        push dword ptr [esp+4]      /* return address */
        push dword ptr [esp+10h]    /* user */
        push dword ptr [esp+10h]    /* dev */
        call open_session
        add  esp, 10h
        ret
    }
}

int __cdecl x_close(void *session)
{
    unsigned n = 0;
    int r;
    ensure();
    if (!o_close) return -1;
    if (g_enabled) n = dl_closing(session);
    r = o_close(session);                                  /* what arrives meanwhile still goes to on_rdt */
    if (g_enabled) dl_closed(session, n);
    return r;
}

int __cdecl x_rdt_send(void *session, const void *data, unsigned len)
{
    ensure();
    if (!o_send) return -1;
    return g_enabled ? dl_app_send(session, data, len) : o_send(session, data, len);
}

void __cdecl x_register(void *rpc, void *connect, void *disconnect, void *video, void *audio,
                        void *error, void *cmd, void *statistics, void *rdt)
{
    ensure();
    if (!o_register) return;
    o_on_disconnect = (disconnect_cb)disconnect;
    o_on_rdt = (rdt_cb)rdt;
    o_register(rpc, connect, (void *)on_disconnect, video, audio, error, cmd, statistics, (void *)on_rdt);
}
