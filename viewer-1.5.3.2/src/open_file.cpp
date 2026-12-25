#include "open_file.h"
#include <windows.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <QDir>
#include <QFileInfo>
#include <QWidget>

using Microsoft::WRL::ComPtr;

/* The desktop belongs to the Explorer that runs with the rights of the user, and opens the file there. */
static bool openFromDesktop(const QString &path, const QString &arguments = QString())
{
    ComPtr<IShellWindows> windows;
    ComPtr<IDispatch> desktop, background, application;
    ComPtr<IServiceProvider> services;
    ComPtr<IShellBrowser> browser;
    ComPtr<IShellView> view;
    ComPtr<IShellFolderViewDual> folder;
    ComPtr<IShellDispatch2> shell;
    VARIANT place = {}, empty = {}, with = {};
    long hwnd = 0;

    place.vt = VT_I4;
    place.lVal = CSIDL_DESKTOP;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)))
        || windows->FindWindowSW(&place, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desktop) != S_OK
        || FAILED(desktop.As(&services))
        || FAILED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser)))
        || FAILED(browser->QueryActiveShellView(&view))
        || FAILED(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&background)))
        || FAILED(background.As(&folder))
        || FAILED(folder->get_Application(&application))
        || FAILED(application.As(&shell))) return false;
    AllowSetForegroundWindow(ASFW_ANY);
    const BSTR file = SysAllocString(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()));
    if (!arguments.isEmpty()) {
        with.vt = VT_BSTR;
        with.bstrVal = SysAllocString(reinterpret_cast<const wchar_t *>(arguments.utf16()));
    }
    const HRESULT r = file && (with.vt == VT_EMPTY || with.bstrVal) ? shell->ShellExecute(file, with, empty, empty, empty) : E_OUTOFMEMORY;
    SysFreeString(file);
    VariantClear(&with);
    return SUCCEEDED(r);
}

static bool isVideo(const QString &path) { return QFileInfo(path).isFile() && path.endsWith(".mp4", Qt::CaseInsensitive); }

/* Not opened here if that fails: the player would run as administrator. */
bool open_file(const QString &path)
{
    return (QFileInfo(path).isDir() || isVideo(path)) && openFromDesktop(path);
}

/* The Explorer takes everything behind the comma as the path. It needs the quotation marks, because a path can have
 * commas too. With a path that is too long for it, it would show another folder. */
static bool selectFile(const QString &path)
{
    const QString native = QDir::toNativeSeparators(path);
    wchar_t windows[MAX_PATH];
    const UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
    if (!n || n >= MAX_PATH || native.size() >= MAX_PATH) return false;
    return openFromDesktop(QString::fromWCharArray(windows) + "\\explorer.exe", "/select,\"" + native + '"');
}

bool show_in_folder(const QString &path) { return isVideo(path) && selectFile(path); }

bool show_package(const QString &path)
{
    const QFileInfo f(path);
    return f.isFile() && f.fileName().startsWith("XiaomiCameraViewerPatch-") && path.endsWith(".zip") && selectFile(path);
}

bool recycle_files(const QStringList &files, QWidget *window)
{
    QString list;                                               /* each one ends with a zero, and so does the list */
    for (const QString &f : files) list += QDir::toNativeSeparators(f) + QChar(0);
    if (list.isEmpty()) return true;
    SHFILEOPSTRUCTW op = {};
    op.hwnd = reinterpret_cast<HWND>(window->winId());
    op.wFunc = FO_DELETE;
    op.pFrom = reinterpret_cast<const wchar_t *>(list.utf16());
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    return !SHFileOperationW(&op) && !op.fAnyOperationsAborted;
}
