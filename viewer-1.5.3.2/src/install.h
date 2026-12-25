/* Puts a new libmiss.rec in the place of the one that is running. Windows lets a module that is loaded be renamed, but
 * not be deleted or written. The app takes the new one at its next start. Knows nothing of the network or a window. */
#ifndef INSTALL_H
#define INSTALL_H
#include <QByteArray>
#include <QString>
#include <windows.h>

/* The files in use. */
struct InstallPlace { QString exe, module; };

/* The module is libmiss.rec beside this EXE, and neither it nor the folder is a link. */
bool install_place_good(const InstallPlace &place);

enum InstallResult {
    InstallDone,
    InstallUnseen,                                              /* the new one is in place, but it cannot be opened now, so nobody knows whether it was changed since then */
    InstallWaits,                                               /* the one that was replaced before is still in use, here or in another window of the app */
    InstallNoSpace,
    InstallFailed,                                              /* the old one is still there */
    InstallBroken,                                              /* there is none now, and the old one could not be put back */
    InstallDamaged                                              /* the new one is there, but was changed, and cannot be taken away now */
};
/* data: checked by the caller. The old one stays as libmiss.rec.old until the next time. */
InstallResult install_module(const InstallPlace &place, const QByteArray &data);

/* A virus scanner can take the new one away later, and without any the app does not start. Then the old one is put back.
 * damaged: after InstallDamaged. InstallDone: the module is there; InstallFailed: it is the old one again. */
InstallResult install_keep(const InstallPlace &place, bool damaged = false);

bool same_file(const QString &path, const QByteArray &data);    /* a link is not followed */

/* For the tests, which run at the same time. */
extern LPCWSTR install_lock;
extern HANDLE (WINAPI *install_open)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);     /* to compare a file */
extern BOOL (WINAPI *install_write)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
extern BOOL (WINAPI *install_replace)(LPCWSTR, LPCWSTR, LPCWSTR, DWORD, LPVOID, LPVOID);
#endif
