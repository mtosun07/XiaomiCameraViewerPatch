#include "install.h"
#include "download.h"
#include <QDir>
#include <QFileInfo>
#include <cstring>

#ifndef INSTALL_WAIT_MS
#define INSTALL_WAIT_MS 200
#endif
static const int TRIES = 5;

LPCWSTR install_lock = L"Global\\XiaomiCameraViewerPatch-install";
HANDLE (WINAPI *install_open)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;
BOOL (WINAPI *install_write)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED) = WriteFile;
BOOL (WINAPI *install_replace)(LPCWSTR, LPCWSTR, LPCWSTR, DWORD, LPVOID, LPVOID) = ReplaceFileW;

static LPCWSTR wide(const QString &s) { return reinterpret_cast<LPCWSTR>(s.utf16()); }

enum Content { Same, Other, Unreadable };

/* In small pieces: there may be hardly any memory left. */
static Content compare(const QString &path, const QByteArray &data)
{
    const HANDLE f = install_open(wide(path), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return Unreadable;
    LARGE_INTEGER size;
    Content c = !GetFileSizeEx(f, &size) ? Unreadable : size.QuadPart == data.size() ? Same : Other;
    char part[16384];
    for (int at = 0; c == Same && at < data.size(); ) {
        const DWORD want = DWORD(qMin(data.size() - at, int(sizeof part)));
        DWORD n = 0;
        if (!ReadFile(f, part, want, &n, nullptr)) c = Unreadable;
        else if (n != want || memcmp(part, data.constData() + at, n)) c = Other;
        at += int(want);
    }
    CloseHandle(f);
    return c;
}

bool same_file(const QString &path, const QByteArray &data) { return compare(path, data) == Same; }

bool install_place_good(const InstallPlace &place)
{
    const QFileInfo module(place.module), exe(place.exe);
    if (place.module.isEmpty() || module.fileName().compare("libmiss.rec", Qt::CaseInsensitive) || module.path().compare(exe.path(), Qt::CaseInsensitive)) return false;
    for (const QString &p : { module.path(), place.module }) {
        const DWORD a = GetFileAttributesW(wide(QDir::toNativeSeparators(p)));
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}

static bool there(const QString &path) { return GetFileAttributesW(wide(path)) != INVALID_FILE_ATTRIBUTES; }
/* true: there is no such file any more */
static bool removed(const QString &path)
{
    if (DeleteFileW(wide(path))) return true;
    const DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

static DWORD write(const QString &path, const QByteArray &data)
{
    const HANDLE f = CreateFileW(wide(path), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD n = 0, e = 0;
    if (!install_write(f, data.constData(), DWORD(data.size()), &n, nullptr)) e = GetLastError();
    else e = int(n) == data.size() ? dl_flush(f) : ERROR_DISK_FULL;
    CloseHandle(f);
    return e;
}

/* One at a time, also if the app runs twice. */
class Lock {
public:
    Lock() : m_mutex(CreateMutexW(nullptr, FALSE, install_lock))
    {
        const DWORD w = m_mutex ? WaitForSingleObject(m_mutex, 0) : WAIT_FAILED;
        m_held = w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
    }
    ~Lock() { if (m_held) ReleaseMutex(m_mutex); if (m_mutex) CloseHandle(m_mutex); }
    bool held() const { return m_held; }
private:
    HANDLE m_mutex;
    bool m_held;
};

InstallResult install_module(const InstallPlace &place, const QByteArray &data)
{
    if (!install_place_good(place) || data.isEmpty()) return InstallFailed;
    const Lock lock;
    if (!lock.held()) return InstallFailed;
    const QString module = QDir::toNativeSeparators(place.module), part = module + ".new", old = module + ".old";
    if (!removed(part)) return InstallFailed;                   /* left by one that was interrupted */
    if (!removed(old)) return InstallWaits;
    if (const DWORD e = write(part, data)) {
        removed(part);
        return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_DISK_QUOTA_EXCEEDED ? InstallNoSpace : InstallFailed;
    }
    if (!same_file(part, data)) { removed(part); return InstallFailed; }

    /* A virus scanner may have one of them open for a moment. */
    for (int i = 0; i < TRIES; i++) {
        if (i) Sleep(INSTALL_WAIT_MS);
        if (install_replace(wide(module), wide(part), wide(old), REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) || !there(module)) break;
    }
    Content c = compare(module, data);
    for (int i = 1; i < TRIES && c == Unreadable && there(module) && there(old); i++) { Sleep(INSTALL_WAIT_MS); c = compare(module, data); }
    if (c == Same) return InstallDone;
    /* It was replaced, but not with what was written, or it cannot be opened now. If it cannot be deleted either, it is what it
     * was a moment ago under its other name, unless somebody has changed it since then. */
    if (there(module) && there(old) && !removed(module)) return c == Other ? InstallDamaged : InstallUnseen;
    /* Windows can fail after it has renamed the old one. */
    if (!there(module) && !MoveFileExW(wide(old), wide(module), 0) && same_file(part, data) && MoveFileExW(wide(part), wide(module), 0)) {
        c = compare(module, data);
        return c == Same ? InstallDone : c == Other ? InstallDamaged : InstallUnseen;
    }
    removed(part);
    return there(module) ? InstallFailed : InstallBroken;
}

InstallResult install_keep(const InstallPlace &place, bool damaged)
{
    const QString module = QDir::toNativeSeparators(place.module), old = module + ".old";
    if (damaged && there(old) && !removed(module)) return InstallDamaged;
    if (there(module)) return InstallDone;
    return MoveFileExW(wide(old), wide(module), 0) ? InstallFailed : InstallBroken;
}
