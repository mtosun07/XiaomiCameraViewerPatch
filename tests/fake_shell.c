/* The desktop of Windows, as far as src/open_file.cpp uses it: notes what is to be started there. */
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <initguid.h>
#include <exdisp.h>
#include <servprov.h>
#include <shldisp.h>
#include <shlobj.h>

int shell_away;                                                 /* there is no desktop */
WCHAR shell_file[1024], shell_arguments[1024];

static HRESULT STDMETHODCALLTYPE query(void *self, REFIID id, void **out);
static ULONG STDMETHODCALLTYPE count(void *self) { (void)self; return 1; }

static HRESULT STDMETHODCALLTYPE find(IShellWindows *self, VARIANT *place, VARIANT *root, int kind, long *hwnd, int options, IDispatch **out)
{ (void)root; (void)hwnd; return place->lVal == CSIDL_DESKTOP && kind == SWC_DESKTOP && options == SWFO_NEEDDISPATCH ? query(self, &IID_IDispatch, (void **)out) : S_FALSE; }
static HRESULT STDMETHODCALLTYPE service(IServiceProvider *self, REFGUID what, REFIID id, void **out) { (void)what; return query(self, id, out); }
static HRESULT STDMETHODCALLTYPE view(IShellBrowser *self, IShellView **out) { return query(self, &IID_IShellView, (void **)out); }
static HRESULT STDMETHODCALLTYPE item(IShellView *self, UINT which, REFIID id, void **out) { return which == SVGIO_BACKGROUND ? query(self, id, out) : E_FAIL; }
static HRESULT STDMETHODCALLTYPE application(IShellFolderViewDual *self, IDispatch **out) { return query(self, &IID_IDispatch, (void **)out); }
static HRESULT STDMETHODCALLTYPE start(IShellDispatch2 *self, BSTR file, VARIANT arguments, VARIANT folder, VARIANT verb, VARIANT show)
{
    (void)self; (void)folder; (void)verb; (void)show;
    lstrcpynW(shell_file, file, 1024);
    lstrcpynW(shell_arguments, arguments.vt == VT_BSTR ? arguments.bstrVal : L"", 1024);
    return S_OK;
}

static IShellWindowsVtbl windows_v = { (void *)query, (void *)count, (void *)count };
static IServiceProviderVtbl services_v = { (void *)query, (void *)count, (void *)count, service };
static IShellBrowserVtbl browser_v = { (void *)query, (void *)count, (void *)count };
static IShellViewVtbl view_v = { (void *)query, (void *)count, (void *)count };
static IShellFolderViewDualVtbl folder_v = { (void *)query, (void *)count, (void *)count };
static IShellDispatch2Vtbl shell_v = { (void *)query, (void *)count, (void *)count };
static IShellWindows windows = { &windows_v };
static IServiceProvider services = { &services_v };
static IShellBrowser browser = { &browser_v };
static IShellView shell_view = { &view_v };
static IShellFolderViewDual folder = { &folder_v };
static IShellDispatch2 shell = { &shell_v };

static HRESULT STDMETHODCALLTYPE query(void *self, REFIID id, void **out)
{
    *out = IsEqualIID(id, &IID_IShellWindows) || IsEqualIID(id, &IID_IDispatch) || IsEqualIID(id, &IID_IUnknown) ? (void *)&windows
         : IsEqualIID(id, &IID_IServiceProvider) ? (void *)&services : IsEqualIID(id, &IID_IShellBrowser) ? (void *)&browser
         : IsEqualIID(id, &IID_IShellView) ? (void *)&shell_view : IsEqualIID(id, &IID_IShellFolderViewDual) ? (void *)&folder
         : IsEqualIID(id, &IID_IShellDispatch2) ? (void *)&shell : NULL;
    (void)self;
    return *out ? S_OK : E_NOINTERFACE;
}

/* In place of the function of Windows. */
HRESULT WINAPI fake_create(REFCLSID what, IUnknown *outer, DWORD where, REFIID id, void **out)
{
    (void)outer; (void)where;
    windows_v.FindWindowSW = find; browser_v.QueryActiveShellView = view; view_v.GetItemObject = item;
    folder_v.get_Application = application; shell_v.ShellExecute = start;
    *out = NULL;
    return shell_away || !IsEqualCLSID(what, &CLSID_ShellWindows) ? E_FAIL : query(NULL, id, out);
}
