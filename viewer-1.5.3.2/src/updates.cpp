#include "updates.h"
#include "library.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <new>

static const int START_SECONDS = 15, RETRY_SECONDS = 30 * 60, DAY_SECONDS = 24 * 3600, CHECK_SECONDS = 30, LOAD_SECONDS = 5 * 60, FOLDERS = 100;
static const char *const OFTEN[] = { "start", "daily", "weekly", "off" };

static QString value(const char *name) { return settings().value(QString("update/") + name).toString(); }
static void setValue(const char *name, const QString &v) { settings().setValue(QString("update/") + name, v); }

BOOL (WINAPI *Updates::writeFile)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED) = WriteFile;

Updates::Updates(const UpdateSource &source, QObject *parent, const QString &viewer, const QString &patch) : QObject(parent), m_source(source), m_viewer(viewer), m_patch(patch), m_net(nullptr) {}

void Updates::stop()
{
    keep();
    m_net.stop();
    m_doing = Nothing;
    m_termsPending = false;
    m_termsActiveHash.clear();
}

/* ---- when ---- */

/* After a change of the clock a time can be ahead. It does not keep anything waiting then. */
static bool passed(const QDateTime &since, const QDateTime &now, int seconds) { return !since.isValid() || since > now || since.secsTo(now) >= seconds; }

Updates::Often Updates::often() const
{
    if (!settings().contains("update/check")) return AtStart;
    const QString v = value("check");
    for (int i = AtStart; i < Off; i++) if (v == OFTEN[i]) return Often(i);
    return Off;                                                 /* also for a word that is not known */
}

void Updates::setOften(Often often)
{
    setValue("check", OFTEN[often]);
    m_retry = QDateTime();
    m_chosen = true;
    m_version++;
}

bool Updates::asked() const { return value("asked") == "1"; }
bool Updates::noticeNeeded() const { return m_source.valid && !m_noticed && !asked() && often() != Off; }
void Updates::accept() { setValue("asked", "1"); }
void Updates::windowClosed()
{
    if (m_chosen) accept();
    m_chosen = false;
}

void Updates::shown(const QDateTime &now) { if (!m_shown.isValid()) m_shown = now; }

void Updates::step(const QDateTime &now)
{
    keep();
    const Often how = often();
    if (how == Off || !asked() || m_doing != Nothing || !m_shown.isValid() || !passed(m_shown, now, START_SECONDS)) return;
    const bool again = m_retry.isValid() && passed(m_retry, now, RETRY_SECONDS);
    if (again || (how == AtStart ? !m_looked : passed(lastCheck(), now, how == Daily ? DAY_SECONDS : 7 * DAY_SECONDS))) look(now, true, again);
}

bool Updates::checkNow(const QDateTime &now)
{
    if (m_doing != Nothing) return false;
    m_termsFailed.clear();
    accept();
    look(now, false, false);
    return m_doing == Checks;
}

bool Updates::pressed(const QDateTime &now) { return available() && !informed() && often() != Off && asked() && checkNow(now); }

/* ---- a check ---- */

/* The time is written before the request, so that one that ends the app is not made again and again. */
void Updates::look(const QDateTime &now, bool automatic, bool again)
{
    if (!m_source.valid) return;
    Net::Request r;
    r.address = m_source.info;
    r.limit = INFO_LIMIT;
    r.seconds = CHECK_SECONDS;
    m_retry = QDateTime();
    m_looked = true;
    setValue("last", update_date_text(now));
    if (m_net.get(r, [this, now, automatic, again](const Net::Answer &a) { checked(a, now, again || !automatic); })) {
        m_doing = Checks;
        m_check = Checking;
    } else m_check = NoConnection;
    m_version++;
}

void Updates::checked(const Net::Answer &a, const QDateTime &now, bool again)
{
    m_doing = Nothing;
    m_version++;
    switch (a.error) {
    case Net::None: {
        UpdateInfo info;
        InfoResult r = InfoInvalid;
        try { r = read_update_info(a.body, m_source.keys, update_date(value("date")), now, &info); }
        catch (const std::bad_alloc &) {}
        m_check = r == InfoGood ? Checked : r == InfoNotVerified ? NotVerified : r == InfoNewFormat ? NewFormat : r == InfoOld ? OldInfo : NotReadable;
        if (r == InfoNotVerified) m_info = UpdateInfo();        /* nothing is offered while somebody may have changed the files there */
        if (r != InfoGood) break;
        m_info = info;
        setValue("date", update_date_text(info.date));
        /* One that was withdrawn is not remembered as a later version. */
        QStringList still;
        const QStringList before = value("told").split(' ', QString::SkipEmptyParts);
        for (const UpdateEntry &e : offers().entries) if (before.contains(e.viewer + '-' + e.patch)) still << e.viewer + '-' + e.patch;
        if (still != before) setValue("told", still.join(' '));
        break;
    }
    case Net::NotSecure: m_check = NotSecure; break;
    case Net::BadStatus: m_check = a.status == 404 || a.status == 429 || a.status >= 500 ? NoConnection : NotReadable; break;
    case Net::Redirected: case Net::WrongSize: case Net::BadAddress: m_check = NotReadable; break;
    default: m_check = NoConnection;
    }
    if (!again && (m_check == NoConnection || m_check == NotSecure)) m_retry = now;     /* once */
    if (m_download.state == Loading) {                          /* it has waited for this */
        if (m_download.install) {
            const Save no = m_check == NoConnection ? SaveNoConnection : m_check == NotSecure ? SaveNotSecure : m_check != Checked ? NotConfirmed : NotOffered;
            for (const UpdateEntry &e : offers().entries) m_confirmed |= m_check == Checked && e.viewer == m_download.entry.viewer && e.patch == m_download.entry.patch && e.module == m_download.entry.module && e.terms == m_download.entry.terms && canInstall(e);
            if (!m_confirmed) { end(no); return; }
        }
        load();
    } else if (m_termsPending) startTerms();
}

QDateTime Updates::lastCheck() const { return update_date(value("last")); }
QDateTime Updates::infoDate() const { return informed() ? m_info.date : update_date(value("date")); }
UpdateOffers Updates::offers() const { return update_offers(m_info, m_viewer, latest()); }

/* ---- what the user is told ---- */

bool Updates::available() const
{
    if (informed()) return !offers().entries.isEmpty();
    for (const QString &t : value("told").split(' ', QString::SkipEmptyParts)) {
        const int d = compare_versions(t.section('-', 0, 0), m_viewer);
        if (d > 0 || (!d && compare_versions(t.section('-', 1), latest()) > 0)) return true;
    }
    return false;
}

QVector<UpdateEntry> Updates::news() const
{
    const QStringList before = value("told").split(' ', QString::SkipEmptyParts);
    QVector<UpdateEntry> n;
    for (const UpdateEntry &e : offers().entries) if (!before.contains(e.viewer + '-' + e.patch)) n << e;
    return n;
}

void Updates::told()
{
    QStringList l;
    for (const UpdateEntry &e : offers().entries) l << e.viewer + '-' + e.patch;
    setValue("told", l.join(' '));
}

/* ---- the package ---- */

/* The app can run with the account of an administrator whose password was typed in. */
bool Updates::ownDownloads()
{
    DWORD id = 0, n = 0;
    alignas(TOKEN_USER) BYTE mine[256], other[256];
    HANDLE token = nullptr, process = nullptr;
    GetWindowThreadProcessId(GetShellWindow(), &id);
    if (!id) return true;                                       /* there is no desktop that could open it */
    bool ok = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) && GetTokenInformation(token, TokenUser, mine, sizeof mine, &n);
    if (token) CloseHandle(token);
    token = nullptr;
    /* That of another account may be closed to this one, which is an answer, too. */
    ok = ok && (process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)) != nullptr && OpenProcessToken(process, TOKEN_QUERY, &token) && GetTokenInformation(token, TokenUser, other, sizeof other, &n)
        && EqualSid(reinterpret_cast<TOKEN_USER *>(mine)->User.Sid, reinterpret_cast<TOKEN_USER *>(other)->User.Sid);
    if (token) CloseHandle(token);
    if (process) CloseHandle(process);
    return ok;
}

static LPCWSTR wide(const QString &s) { return reinterpret_cast<LPCWSTR>(s.utf16()); }

/* The mark of a file from the internet, as a browser sets it. Not every drive can keep it. The file itself is open, with the right to delete it. */
static void mark(const QString &path)
{
    static const char ZONE[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    const HANDLE f = CreateFileW(wide(path + ":Zone.Identifier"), GENERIC_WRITE, FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD n;
    WriteFile(f, ZONE, sizeof ZONE - 1, &n, nullptr);
    CloseHandle(f);
}

/* Only a file that is not there yet, and a link in its place is not followed. Nobody else can open it before it has its mark, and nothing is left of it after an error. */
static DWORD write(const QString &path, const QByteArray &data)
{
    const HANDLE f = CreateFileW(wide(path), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return GetLastError();
    mark(path);
    DWORD n = 0, e = 0;
    if (!Updates::writeFile(f, data.constData(), DWORD(data.size()), &n, nullptr)) e = GetLastError();
    else e = int(n) == data.size() ? dl_flush(f) : ERROR_DISK_FULL;
    if (e) {
        FILE_DISPOSITION_INFO gone = { TRUE };
        SetFileInformationByHandle(f, FileDispositionInfo, &gone, sizeof gone);
    }
    CloseHandle(f);
    return e;
}

/* <folder>\<name>\<name>.zip. If another file has that name, the inner folder gets a number. */
static DWORD save(const QString &folder, const QString &name, const QByteArray &data, QString *file)
{
    QDir().mkpath(folder);
    for (int i = 1; i < FOLDERS; i++) {
        const QString inner = folder + '/' + QFileInfo(name).completeBaseName() + (i > 1 ? QString(" (%1)").arg(i) : QString()), path = nativePath(inner + '/' + name);
        const bool made = CreateDirectoryW(wide(nativePath(inner)), nullptr);
        DWORD e = made ? 0 : GetLastError();
        if (e == ERROR_ALREADY_EXISTS) e = QFileInfo(inner).isDir() ? 0 : ERROR_FILE_EXISTS;
        *file = inner + '/' + name;
        if (!e && !made && same_file(path, data)) return 0;
        if (!e) e = write(path, data);
        if (!e) return 0;
        if (made) RemoveDirectoryW(wide(nativePath(inner)));
        if (e != ERROR_FILE_EXISTS && e != ERROR_ALREADY_EXISTS) return e;
    }
    return ERROR_FILE_EXISTS;
}

bool Updates::begin(const UpdateEntry &entry, const QString &folder)
{
    if (m_download.state == Loading || !m_source.valid) return false;
    m_folder = folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : QDir::fromNativeSeparators(folder);
    m_download = Download();
    m_download.entry = entry;
    m_download.size = entry.size;
    m_download.state = Loading;
    m_version++;
    if (m_doing == Nothing) load();
    return true;
}

/* ---- putting it in place ---- */

bool Updates::canInstall(const UpdateEntry &entry) const
{
    const UpdateEntry::Direct &d = entry.direct;
    if (!m_source.valid || !m_installed.isEmpty() || m_broken || d.from.isEmpty() || entry.viewer != m_viewer || compare_versions(m_patch, d.from) < 0 || compare_versions(entry.patch, m_patch) <= 0 || !install_place_good(m_place)) return false;
    if (m_exe.isEmpty()) m_exe = update_sha256_file(m_place.exe);
    return m_exe == d.exe;
}

bool Updates::install(const UpdateEntry &entry, const QDateTime &now)
{
    if (m_download.state == Loading || !canInstall(entry)) return false;
    m_download = Download();
    m_download.entry = entry;
    m_download.install = true;
    m_download.size = entry.direct.size;
    m_download.state = Loading;
    m_confirmed = false;
    m_asked = now;
    m_version++;
    if (m_doing == Nothing) next(now);
    return true;
}

/* The download that the user waits for, when nothing else is on its way. */
void Updates::next(const QDateTime &now)
{
    if (!m_download.install || m_confirmed) { load(); return; }
    look(now, false, false);
    if (m_doing != Checks) end(SaveNoConnection);
}

void Updates::put(const QByteArray &data)
{
    InstallResult r = InstallFailed;
    try { r = install_module(m_place, data); }
    catch (const std::bad_alloc &) {}
    m_damaged = r == InstallDamaged;
    m_broken = r == InstallBroken || m_damaged;
    const bool done = r == InstallDone || r == InstallUnseen;
    m_unseen = r == InstallUnseen ? m_download.entry.module : QByteArray();
    if (done) {
        m_installed = m_download.entry.patch;
        setValue("installed", m_installed);
    }
    end(done ? Installed : r == InstallWaits ? InstallAfterStart : r == InstallNoSpace ? SaveNoSpace : NotInstalled);
}

/* Until the app ends. */
void Updates::keep()
{
    if (m_installed.isEmpty() && !m_broken) return;
    if (!m_unseen.isEmpty()) {
        const QByteArray now = update_sha256_file(m_place.module);
        m_damaged = !now.isEmpty() && now != m_unseen;
        if (!now.isEmpty()) m_unseen.clear();
    }
    const InstallResult r = install_keep(m_place, m_damaged);
    if (r == InstallDone && !m_broken) return;
    const bool before = m_broken;
    m_damaged = r == InstallDamaged;
    m_broken = r == InstallBroken || m_damaged;
    if (m_broken && before) return;
    m_unseen.clear();
    m_installed.clear();
    setValue("installed", QString());
    m_download.state = NotInstalled;
    m_version++;
}

QString Updates::installedBefore() const { return m_installed.isEmpty() && value("installed") == m_patch ? m_patch : QString(); }
void Updates::installedTold() { if (m_installed.isEmpty()) settings().remove("update/installed"); }

void Updates::load()
{
    Net::Request r;
    r.address = m_download.install ? m_source.moduleAddress(m_download.entry) : m_source.packageAddress(m_download.entry);
    r.size = m_download.size;
    r.seconds = LOAD_SECONDS;
    r.redirects = m_source.redirects;
    if (m_net.get(r, [this](const Net::Answer &a) { loaded(a); }, [this](int bytes) { m_download.bytes = bytes; m_version++; })) m_doing = Loads;
    else end(SaveNoConnection);
}

void Updates::cancel()
{
    if (m_download.state != Loading) return;
    if (m_doing == Loads) m_net.cancel();
    else end(SaveCancelled);                                    /* it was still waiting for a check */
}

void Updates::loaded(const Net::Answer &a)
{
    m_doing = Nothing;
    switch (a.error) {
    case Net::None: break;
    case Net::Cancelled: end(SaveCancelled); return;
    case Net::NotSecure: end(SaveNotSecure); return;
    case Net::WrongSize: case Net::Redirected: end(SaveNotExpected); return;
    default: end(SaveNoConnection); return;
    }
    if (update_sha256(a.body) != (m_download.install ? m_download.entry.module : m_download.entry.sha256)) { end(SaveNotExpected); return; }
    if (m_download.install) { put(a.body); return; }
    QString file;
    DWORD e = ERROR_NOT_ENOUGH_MEMORY;
    try { e = save(m_folder, m_source.packageName(m_download.entry), a.body, &file); }
    catch (const std::bad_alloc &) {}
    if (!e) end(Saved, file);
    else end(e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_DISK_QUOTA_EXCEEDED ? SaveNoSpace : SaveNotWritten, m_folder);
}

void Updates::end(Save state, const QString &file)
{
    m_download.state = state;
    m_download.file = file;
    m_version++;
    if (m_doing == Nothing && m_termsPending) startTerms();
}

/* ---- user agreement ---- */

Updates::Terms Updates::terms(const UpdateEntry &entry, const QString &language, const QByteArray &embedded) const
{
    if (entry.terms.isEmpty()) return { TermsLocal, QString::fromUtf8(embedded) };
    const QByteArray expected = entry.terms.value(language);
    if (expected.isEmpty()) return { TermsFailed, QString() };
    if (!embedded.isEmpty() && update_sha256(embedded) == expected) return { TermsLocal, QString::fromUtf8(embedded) };
    const QMap<QByteArray, QString>::const_iterator it = m_termsCache.constFind(expected);
    if (it != m_termsCache.constEnd()) return { TermsReady, it.value() };
    if ((m_doing == TermsLoad && m_termsActiveHash == expected) || (m_termsPending && m_termsWantHash == expected)) return { TermsLoading, QString() };
    if (m_termsFailed.contains(expected)) return { TermsFailed, QString() };
    return { TermsNeeded, QString() };
}

bool Updates::loadTerms(const UpdateEntry &entry, const QString &language, const QByteArray &embedded)
{
    if (entry.terms.isEmpty()) return false;
    const QByteArray expected = entry.terms.value(language);
    if (expected.isEmpty() || (!embedded.isEmpty() && update_sha256(embedded) == expected) || m_termsCache.contains(expected)) return false;
    if ((m_doing == TermsLoad && m_termsActiveHash == expected) || (m_termsPending && m_termsWantHash == expected)) return true;
    const QString address = m_source.valid ? m_source.termsAddress(entry, language) : QString();
    if (address.isEmpty()) {
        m_termsFailed.insert(expected);
        m_version++;
        return false;
    }
    m_termsFailed.remove(expected);
    m_termsWantAddress = address;
    m_termsWantHash = expected;
    m_termsPending = true;
    m_version++;
    if (m_doing == Nothing) startTerms();
    else if (m_doing == TermsLoad) m_net.cancel();
    return true;
}

void Updates::startTerms()
{
    m_termsPending = false;
    Net::Request r;
    r.address = m_termsWantAddress;
    r.limit = INFO_LIMIT;
    r.seconds = CHECK_SECONDS;
    const QByteArray expected = m_termsWantHash;
    m_termsActiveHash = expected;
    if (m_net.get(r, [this, expected](const Net::Answer &a) { termsLoaded(a, expected); })) {
        m_doing = TermsLoad;
    } else {
        m_termsActiveHash.clear();
        m_termsFailed.insert(expected);
    }
    m_version++;
}

void Updates::termsLoaded(const Net::Answer &a, const QByteArray &expected)
{
    m_doing = Nothing;
    m_termsActiveHash.clear();
    if (a.error == Net::None && !a.body.isEmpty() && update_sha256(a.body) == expected) {
        m_termsCache.insert(expected, QString::fromUtf8(a.body));
        m_termsFailed.remove(expected);
    } else if (!(m_termsPending && m_termsWantHash != expected)) {
        m_termsFailed.insert(expected);
    }
    m_version++;
    if (m_download.state == Loading) next(m_asked);
    else if (m_termsPending) startTerms();
}
