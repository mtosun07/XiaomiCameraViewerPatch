#include "library.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>
#include <algorithm>
#include <cstring>

/* A clip that ended less than this ago may still be open in the camera. */
static const qint64 SETTLE_SECONDS = 120;
static const int RETRY_SECONDS = 30 * 60;                       /* after a failed automatic download */
static const int FOLDER_SECONDS = 60;                           /* between two looks at a folder that cannot be used: on a network drive that can take long */

QSettings &settings()
{
    static QSettings &s = []() -> QSettings & {
        static QSettings own(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings");     /* in %APPDATA% */
        own.setFallbacksEnabled(false);                         /* not from the folder for all accounts, where each of them can write */
        return own;
    }();
    return s;
}

static QString key(const char *group, const QByteArray &did) { return QString("%1/%2").arg(QLatin1String(group), QString::fromUtf8(did)); }

/* ---- files ---- */

QString Library::folder() const
{
    const QString d = settings().value("folder").toString();
    return d.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/Xiaomi Camera" : d;
}
void Library::setFolder(const QString &folder)
{
    stopImport();
    stopJoin();
    settings().setValue("folder", QDir::fromNativeSeparators(folder));
    m_folders.clear();
    m_lookedForPast = false;
    refreshJobs();
    /* what is complete stays where it is, as separate clips */
    for (Group &g : m_groups) {
        g.clips.erase(std::remove_if(g.clips.begin(), g.clips.end(), [&](const Member &m) { return m_saved[g.did].contains(m.clip.start); }), g.clips.end());
        g.again = QDateTime();
        g.error = g.seen = 0;
    }
    m_smallFiles = false;
    noteJoins();
    retarget(true);
}

bool Library::oneFolder() const { return settings().value("one_folder", false).toBool(); }
void Library::setOneFolder(bool on)
{
    if (on == oneFolder()) return;
    settings().setValue("one_folder", on);
    refreshJobs();
    retarget(false);                                        /* what is coming in can be complete at any moment, so it keeps its place */
}

/* New places for the clips in the queue. */
void Library::retarget(bool active)
{
    QHash<QByteArray, dl_camera> by_id;
    for (const dl_camera &c : cameras()) by_id.insert(c.did, c);
    QVector<dl_job> jobs;
    for (const dl_job &j : m_jobs) if ((j.state == DL_QUEUED || (active && j.state == DL_ACTIVE)) && by_id.contains(j.did)) { jobs << j; m_targets.remove(ClipKey(j.did, j.clip.start)); }
    std::sort(jobs.begin(), jobs.end(), [](const dl_job &a, const dl_job &b) { return a.id < b.id; });
    m_saved.clear();
    QVector<ClipKey> late;
    for (const dl_job &j : jobs) if (!dl_move(j.id, reinterpret_cast<const WCHAR *>(nativePath(target(by_id[j.did], j.clip)).utf16()))) late << ClipKey(j.did, j.clip.start);
    /* These ended since the last look, which can be a while ago if the drive is slow. Their files are in the old place, wherever that is. */
    for (const ClipKey &k : late) { m_targets.remove(k); m_saved.remove(k.first); }
}

QString Library::cameraName(const dl_camera &c)
{
    const QString n = QString::fromWCharArray(c.name).trimmed();
    return n.isEmpty() ? QString::fromUtf8(c.model[0] ? c.model : c.did) : n;
}

static QString safeName(QString n)
{
    static const QString bad = "<>:\"/\\|?*";
    static const QStringList reserved = QString("CON PRN AUX NUL COM1 COM2 COM3 COM4 COM5 COM6 COM7 COM8 COM9 "
                                                "LPT1 LPT2 LPT3 LPT4 LPT5 LPT6 LPT7 LPT8 LPT9").split(' ');
    for (QChar &ch : n) if (ch.unicode() < 32 || bad.contains(ch)) ch = '_';
    n = n.left(60);
    while (n.endsWith('.') || n.endsWith(' ')) n.chop(1);
    if (n.isEmpty() || reserved.contains(n.section('.', 0, 0), Qt::CaseInsensitive)) n.prepend('_');
    return n;
}

QString fileId(const QByteArray &did) { return safeName(QString::fromUtf8(did)); }

/* "Name [model ID]". The ID is unique, so cameras never share a folder, whatever their names.
 * An existing folder is found by the ID alone and stays in use when the camera is renamed. */
QString Library::cameraFolder(const dl_camera &c)
{
    QString &name = m_folders[c.did];
    if (!name.isEmpty()) return name;
    const QString end = ' ' + safeName(QString::fromUtf8(c.did)) + ']';
    for (const QString &d : QDir(folder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        if (d.endsWith(end)) return name = d;
    return name = safeName(cameraName(c)) + " [" + safeName(QString::fromUtf8(c.model)) + end;
}

/* The offset from UTC makes the time of day unambiguous when the clocks or the time zone change. */
QString offsetText(const QDateTime &t)
{
    const int minutes = t.offsetFromUtc() / 60;
    return QString("%1%2%3").arg(minutes < 0 ? '-' : '+').arg(qAbs(minutes) / 60, 2, 10, QChar('0')).arg(qAbs(minutes) % 60, 2, 10, QChar('0'));
}
QString Library::path(const dl_camera &c, const dl_clip &clip)
{
    saved(c);
    QString place = m_alone[c.did].value(clip.start);
    if (place.isEmpty()) place = m_damaged[c.did].value(clip.start);
    if (place.isEmpty()) place = m_targets.value(ClipKey(c.did, clip.start));
    if (place.isEmpty()) place = m_importing.value(ClipKey(c.did, clip.start));
    if (place.isEmpty()) place = newPlace(c, clip);
    return folder() + '/' + cameraFolder(c) + '/' + place;
}

/* The path for a clip that is put into the queue. Its place is taken from then on. */
QString Library::target(const dl_camera &c, const dl_clip &clip)
{
    saved(c);
    QString place = m_alone[c.did].value(clip.start);
    if (place.isEmpty()) place = m_importing.value(ClipKey(c.did, clip.start));
    if (place.isEmpty()) { place = newPlace(c, clip); count(c.did, place, 1); }
    m_targets.insert(ClipKey(c.did, clip.start), place);
    return folder() + '/' + cameraFolder(c) + '/' + place;
}

/* A folder of FAT has room for 65,534 entries; a file takes one, and one more for each 13 characters of its name. */
int Library::folderEntries = 60000;
int fatEntries(const QString &name) { return 1 + (name.size() + 12) / 13; }

static QString fileSystemOf(const QString &folder)
{
    QString d = folder;
    while (!QFile::exists(d) && QFileInfo(d).path() != d) d = QFileInfo(d).path();
    return QString::fromLatin1(QStorageInfo(d).fileSystemType());
}
QString (*Library::fileSystem)(const QString &) = fileSystemOf;

QString Library::newPlace(const dl_camera &c, const dl_clip &clip)
{
    const QDateTime t = QDateTime::fromSecsSinceEpoch(clip.start);
    const QString name = t.toString("yyyy-MM-dd_HH-mm-ss") + offsetText(t) + '-' + fileId(c.did) + ".mp4";
    if (!oneFolder()) return t.toString("yyyy-MM-dd") + '/' + name;
    if (!m_fat) return name;
    int n = 0;
    for (const QVector<int> &used = m_entries[c.did]; n < used.size() && used[n] + fatEntries(name) > folderEntries; n++) {}
    return QString("%1/%2").arg(n + 1).arg(name);
}

void Library::count(const QByteArray &did, const QString &place, int sign)
{
    const int slash = place.indexOf('/'), n = place.left(qMax(0, slash)).toInt();
    if (n < 1 || n > 9999 || place.indexOf('/', slash + 1) >= 0) return;      /* another folder, for example that of a day */
    QVector<int> &used = m_entries[did];
    if (used.size() < n) used.resize(n);
    used[n - 1] += sign * fatEntries(place.mid(slash + 1));
}

static const QString DAMAGED = QString::fromWCharArray(DL_DAMAGED);
static QString damagedPlace(const QString &place) { return place.left(place.size() - 4) + DAMAGED + ".mp4"; }      /* as download.c names it */

QSet<DWORD> Library::saved(const dl_camera &c)
{
    static const QRegularExpression form("^(\\d{4}-\\d\\d-\\d\\d_\\d\\d-\\d\\d-\\d\\d)([+-])(\\d\\d)(\\d\\d)(?:-(.+))?\\.mp4$");    /* without the camera ID: from before */
    const QHash<QByteArray, QSet<DWORD>>::const_iterator known = m_saved.constFind(c.did);
    if (known != m_saved.constEnd()) return *known;
    QSet<DWORD> found;
    m_folders.remove(c.did);
    QHash<DWORD, QString> &joined = m_joined[c.did];
    joined.clear();
    QHash<DWORD, QString> &alone = m_alone[c.did], &damaged = m_damaged[c.did];
    alone.clear();
    damaged.clear();
    m_entries.remove(c.did);
    m_fat = oneFolder() && fileSystem(folder()).startsWith("FAT");
    const QString top = folder() + '/' + cameraFolder(c), id = fileId(c.did);
    QFile list(top + "/joined.txt");       /* a line for each joined video: name|start start... */
    QMap<QString, QByteArray> videos;                                   /* a name can come again, after its video was deleted: the last one counts */
    if (list.open(QIODevice::ReadOnly)) for (const QByteArray &line : list.readAll().split('\n')) {
        const int bar = line.indexOf('|');
        if (bar > 0) videos[QString::fromUtf8(line.left(bar))] = line.mid(bar + 1);
    }
    for (auto v = videos.cbegin(); v != videos.cend(); ++v) {
        const QString &name = v.key();
        if (QFileInfo(name).fileName() != name || !name.endsWith(".mp4", Qt::CaseInsensitive) || !QFileInfo(top + '/' + name).isFile()) continue;     /* others can write to the folder too */
        for (const QByteArray &t : v->simplified().split(' ')) if (const DWORD start = t.toUInt()) { joined.insert(start, name); found.insert(start); }
    }
    QDirIterator i(top, QStringList("*.mp4"), QDir::Files, QDirIterator::Subdirectories);
    while (i.hasNext()) {
        const QString place = i.next().mid(top.size() + 1);
        count(c.did, place, 1);
        const QRegularExpressionMatch m = form.match(i.fileName());
        const bool whole = m.capturedLength(5) <= 0 || m.captured(5) == id;
        if (!m.hasMatch() || (!whole && m.captured(5) != id + DAMAGED)) continue;
        const int seconds = (m.captured(3).toInt() * 60 + m.captured(4).toInt()) * 60;
        const QDateTime t = QDateTime::fromString(m.captured(1), "yyyy-MM-dd_HH-mm-ss");
        (whole ? alone : damaged).insert(DWORD(QDateTime(t.date(), t.time(), Qt::OffsetFromUTC, m.captured(2) == "-" ? -seconds : seconds).toSecsSinceEpoch()), place);
    }
    for (auto a = alone.cbegin(); a != alone.cend(); ++a) found.insert(a.key());
    for (auto a = damaged.cbegin(); a != damaged.cend(); ++a) found.insert(a.key());
    for (auto q = m_targets.cbegin(); q != m_targets.cend(); ++q) if (q.key().first == c.did && !alone.contains(q.key().second)) count(c.did, *q, 1);
    for (auto q = m_importing.cbegin(); q != m_importing.cend(); ++q) if (q.key().first == c.did && !alone.contains(q.key().second) && !m_targets.contains(q.key())) count(c.did, *q, 1);
    m_saved.insert(c.did, found);
    m_counts.remove(c.did);
    return found;
}

QSet<DWORD> Library::joined(const dl_camera &c)
{
    saved(c);
    return m_joined.value(c.did).keys().toSet().subtract(m_alone.value(c.did).keys().toSet());
}

/* A whole one, alone or in a joined video, counts more. */
bool Library::isDamaged(const dl_camera &c, DWORD start)
{
    saved(c);
    return m_damaged[c.did].contains(start) && !m_alone[c.did].contains(start) && !m_joined[c.did].contains(start);
}

QSet<DWORD> Library::damaged(const dl_camera &c)
{
    QSet<DWORD> v;
    saved(c);
    const QHash<DWORD, QString> all = m_damaged.value(c.did);
    for (auto i = all.cbegin(); i != all.cend(); ++i) if (isDamaged(c, i.key())) v.insert(i.key());
    return v;
}

QString Library::joinedFile(const dl_camera &c, DWORD start)
{
    if (!saved(c).contains(start)) return QString();
    const QString name = m_joined[c.did].value(start);
    return name.isEmpty() ? name : folder() + '/' + cameraFolder(c) + '/' + name;
}

/* ---- the queue ---- */

QVector<dl_camera> Library::cameras() const
{
    QVector<dl_camera> v(32);
    v.resize(int(qMin(dl_cameras(v.data(), 32), 32u)));
    for (const dl_camera &k : m_known) {
        const QVector<dl_camera>::iterator i = std::find_if(v.begin(), v.end(), [&k](const dl_camera &c) { return !strcmp(c.did, k.did); });
        if (i == v.end()) v << k;
        else if (!i->name[0]) memcpy(i->name, k.name, sizeof k.name);
    }
    std::sort(v.begin(), v.end(), [](const dl_camera &a, const dl_camera &b) {
        const int n = QString::localeAwareCompare(cameraName(a), cameraName(b));
        return n ? n < 0 : strcmp(a.did, b.did) < 0;
    });
    return v;
}

QVector<dl_camera> Library::pastCameras()
{
    static const QRegularExpression form("^(.*) \\[(\\S+) ([^\\]]+)\\]$");     /* see cameraFolder() */
    if (!m_lookedForPast) {
        m_lookedForPast = true;
        m_past.clear();
        for (const QString &d : QDir(folder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QRegularExpressionMatch m = form.match(d);
            dl_camera c = {};
            if (!m.hasMatch()) continue;
            qstrncpy(c.did, m.captured(3).toUtf8(), sizeof c.did);
            qstrncpy(c.model, m.captured(2).toUtf8(), sizeof c.model);
            const QString name = m.captured(1).left(DL_NAME_LEN - 1);
            c.name[name.toWCharArray(c.name)] = 0;
            m_past << c;
        }
    }
    QSet<QString> now;
    for (const dl_camera &c : cameras()) now.insert(fileId(c.did));
    QStringList removed = settings().value("removed_cameras").toStringList();
    const int n = removed.size();
    removed.erase(std::remove_if(removed.begin(), removed.end(), [&](const QString &id) { return now.contains(id); }), removed.end());    /* it is back */
    if (removed.size() != n) settings().setValue("removed_cameras", removed);
    QVector<dl_camera> v;
    for (const dl_camera &c : m_past) if (!now.contains(c.did) && !removed.contains(c.did) && !saved(c).isEmpty()) v << c;
    return v;
}

void Library::removePast(const QByteArray &did)
{
    QStringList removed = settings().value("removed_cameras").toStringList();
    if (!removed.contains(did)) settings().setValue("removed_cameras", removed << QString::fromUtf8(did));
}

QVector<dl_clip> Library::recordings(const dl_camera &c, QSet<DWORD> *unlisted)
{
    QVector<dl_clip> v = clips(c.did);
    *unlisted = saved(c);
    for (const dl_clip &k : v) unlisted->remove(k.start);
    for (DWORD start : *unlisted) v << dl_clip{ start, 0 };
    std::sort(v.begin(), v.end(), [](const dl_clip &a, const dl_clip &b) { return a.start < b.start; });
    m_counts.insert(c.did, Count{ c.list, c.clips, v.size() });
    return v;
}

int Library::recordingCount(const dl_camera &c)
{
    const QSet<DWORD> have = saved(c);
    const auto i = m_counts.constFind(c.did);
    if (i != m_counts.constEnd() && i->list == c.list && i->clips == c.clips) return i->total;
    const QVector<dl_clip> card = clips(c.did);
    QSet<DWORD> unseen = have;
    for (const dl_clip &k : card) unseen.remove(k.start);
    const int total = card.size() + unseen.size();
    m_counts.insert(c.did, Count{ c.list, c.clips, total });
    return total;
}

QVector<dl_clip> Library::clips(const QByteArray &did) const
{
    QVector<dl_clip> v;
    unsigned n = dl_clips(did, nullptr, 0);
    v.resize(int(n));
    n = qMin(n, dl_clips(did, v.data(), n));                /* the list can change in between */
    v.resize(int(n));
    return v;
}

/* By the clock on the wall, also on a day when it is changed. The end does not belong to the range. A clip of unknown
 * length counts with its start only. */
bool Library::inHours(const dl_clip &clip, const QTime &from, const QTime &to, Offsets &offsets)
{
    const int day = 86400, a = from.msecsSinceStartOfDay() / 1000, b = to.msecsSinceStartOfDay() / 1000;
    const auto wall = [&](DWORD t) { return int((qint64(t) + offsets.at(t)) % day); };
    const auto in = [&](int t) { return a < b ? t >= a && t < b : a > b ? t >= a || t < b : t == a; };
    const int first = wall(clip.start);
    if (in(first)) return true;
    return clip.seconds && (in(wall(clip.start + clip.seconds - 1)) || (a - first + day) % day < qint64(clip.seconds));    /* the range can be shorter than the clip */
}

bool Library::inPeriod(const dl_clip &clip, const QDateTime &from, const QDateTime &to, Offsets &offsets)
{
    const qint64 a = from.toSecsSinceEpoch(), b = to.toSecsSinceEpoch();
    const auto wall = [&](DWORD t) { return qint64(t) + offsets.at(t); };
    const auto in = [&](qint64 t) { return a == b ? t == a : t >= a && t < b; };
    const qint64 first = wall(clip.start);
    if (a > b) return false;
    if (in(first)) return true;
    if (!clip.seconds) return false;
    const qint64 last = wall(clip.start + clip.seconds - 1);
    return in(last) || (first < a && last >= b);            /* the range can be shorter than the clip */
}

void Library::refreshJobs()
{
    QVector<dl_job> v(int(dl_jobs(nullptr, 0)));
    v.resize(int(qMin(unsigned(v.size()), dl_jobs(v.data(), unsigned(v.size())))));
    m_jobs.clear();
    m_jobs.reserve(v.size());
    m_running = false;
    for (const dl_job &j : v) {
        if (m_previews.contains(j.id)) { if (j.id == m_preview.id) m_preview = j; continue; }
        m_jobs.insert(ClipKey(j.did, j.clip.start), j);
        if (j.state == DL_QUEUED || j.state == DL_ACTIVE) m_running = true;
    }
    for (auto t = m_targets.begin(); t != m_targets.end(); ) {
        const QByteArray &did = t.key().first;
        const DWORD start = t.key().second;
        const auto j = m_jobs.constFind(t.key());
        const dl_state state = j == m_jobs.constEnd() ? DL_CANCELLED : j->state;
        if (state == DL_QUEUED || state == DL_ACTIVE) { ++t; continue; }
        if (m_saved.contains(did)) {
            if (state == DL_DONE || state == DL_SKIPPED) {
                if (!m_saved[did].contains(start)) { m_saved[did].insert(start); m_counts.remove(did); }
                if (j->error == DL_E_DAMAGED) {
                    const QString place = damagedPlace(*t);
                    count(did, *t, -1);
                    count(did, place, 1);
                    m_damaged[did].insert(start, place);
                } else m_alone[did].insert(start, *t);
            }
            else if (!m_alone[did].contains(start) && !m_importing.contains(t.key())) count(did, *t, -1);
        }
        t = m_targets.erase(t);
    }
}

/* ---- what needs the user ---- */

bool Library::folderThere()
{
    const QString was = m_badFolder, f = folder();
    m_badFolder = QDir().mkpath(f) ? QString() : f;
    m_folderAgain = QDateTime();
    if (m_badFolder != was) m_version++;
    return m_badFolder.isEmpty();
}

Trouble Library::trouble(const QSet<QByteArray> &closed, const QDateTime &now)
{
    Trouble t = {};
    if (!m_badFolder.isEmpty()) {
        if (!m_folderAgain.isValid()) m_folderAgain = now.addSecs(FOLDER_SECONDS);
        if (m_badFolder != folder()) { m_badFolder.clear(); m_version++; }
        else if (now >= m_folderAgain) folderThere();
    }
    t.folder = m_badFolder;
    bool waiting = false;
    for (const dl_job &j : m_jobs) {
        if (j.state == DL_FAILED && !m_failuresSeen.contains(j.id) && !m_alone.value(j.did).contains(j.clip.start)) t.failed << j;    /* it can have come from the card since */
        if (j.state != DL_QUEUED && j.state != DL_ACTIVE) continue;
        waiting = true;
        if (closed.contains(j.did) && !t.cameras.contains(j.did)) t.cameras << j.did;
    }
    std::sort(t.failed.begin(), t.failed.end(), [](const dl_job &a, const dl_job &b) { return a.id > b.id; });
    std::sort(t.cameras.begin(), t.cameras.end());
    if (waiting) t.paused = dl_paused();
    for (Group &g : m_groups) {
        if (!g.error) g.seen = 0;
        if (!t.join && g.error != g.seen) t.join = g.error;
    }
    if (m_exportState.error != m_exportSeen.error) t.exported = m_exportState.error;
    if (m_exportState.missing != m_exportSeen.missing) t.missing = m_exportState.missing;
    return t;
}

void Library::seen()
{
    m_failuresSeen.clear();
    for (const dl_job &j : m_jobs) if (j.state == DL_FAILED) m_failuresSeen.insert(j.id);
    for (Group &g : m_groups) g.seen = g.error;
    m_exportSeen = m_exportState;
}

/* ---- previews ---- */

/* The app runs as administrator, but every program of the user can write to the temporary folder. So the name
 * cannot be foreseen, and a link that leads to another folder is never followed. */
static const QString &previewFolder() { static const QString f = QDir::tempPath() + "/XiaomiCameraViewerPatch-" + QUuid::createUuid().toString(QUuid::Id128); return f; }
static bool isLink(const QString &path) { const DWORD a = GetFileAttributesW(LPCWSTR(nativePath(path).utf16())); return a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_REPARSE_POINT; }
static QString previewPath(const dl_camera &c, const dl_clip &clip) { return previewFolder() + '/' + safeName(QString::fromUtf8(c.did)) + ' ' + QString::number(uint(clip.start)) + ".mp4"; }

void Library::clearPreviews()
{
    static const QRegularExpression form("^XiaomiCameraViewerPatch-[0-9a-f]{32}$");
    const QDir temp(QDir::tempPath());
    for (const QString &name : temp.entryList(QStringList("XiaomiCameraViewerPatch-*"), QDir::Dirs | QDir::NoDotAndDotDot)) {     /* also of a time when the app did not close properly */
        QDir d(temp.filePath(name));
        if (!form.match(name).hasMatch() || isLink(d.path())) continue;
        for (const QString &f : d.entryList(QStringList("*.mp4*"), QDir::Files)) d.remove(f);
        temp.rmdir(name);
    }
}

QString Library::previewFile(const dl_camera &c, const dl_clip &clip)
{
    if (saved(c).contains(clip.start)) { const QString f = path(c, clip); if (QFile::exists(f)) return f; }
    const QString f = previewPath(c, clip);
    return QFile::exists(f) ? f : QString();
}

qint64 Library::previewLimit = qint64(1) << 30;

/* The oldest ones go when there are too many, or when the disk has little space. */
static void trimPreviews()
{
    QDir d(previewFolder());
    qint64 size = 0;
    const QFileInfoList files = d.entryInfoList(QStringList("*.mp4"), QDir::Files, QDir::Time | QDir::Reversed);
    for (const QFileInfo &f : files) size += f.size();
    qint64 missing = qMax(size - Library::previewLimit, (qint64(1) << 30) - QStorageInfo(QDir::tempPath()).bytesAvailable());
    for (const QFileInfo &f : files) if (missing > 0 && d.remove(f.fileName())) missing -= f.size();
}

void Library::cancelPreview()
{
    refreshJobs();
    if (m_preview.id && (m_preview.state == DL_QUEUED || m_preview.state == DL_ACTIVE)) dl_cancel(m_preview.id);
    m_preview = dl_job();
}

void Library::preview(const dl_camera &c, const dl_clip &clip)
{
    if (m_preview.id && (m_preview.state == DL_QUEUED || m_preview.state == DL_ACTIVE)) {
        if (m_preview.clip.start == clip.start && !strcmp(m_preview.did, c.did)) return;
        dl_cancel(m_preview.id);
    }
    m_preview = dl_job();
    const QString file = QDir::toNativeSeparators(previewPath(c, clip));
    if (!QDir().mkpath(previewFolder()) || isLink(previewFolder())) return;
    trimPreviews();
    m_preview.id = dl_add(c.did, clip, reinterpret_cast<const WCHAR *>(file.utf16()), 2, 0);
    if (!m_preview.id) return;
    m_previews.insert(m_preview.id);
    memcpy(m_preview.did, c.did, sizeof m_preview.did);
    m_preview.clip = clip;
}

/* What was fetched for a preview need not be fetched again. */
static bool fromPreview(const dl_camera &c, const dl_clip &clip, const QString &file)
{
    const QString have = previewPath(c, clip), part = file + ".copy";
    if (!QFile::exists(have) || QFile::exists(file) || !QDir().mkpath(QFileInfo(file).path())) return false;
    QFile::remove(part);
    if (QFile::copy(have, part) && !flushFile(part) && QFile::rename(part, file)) return true;
    QFile::remove(part);
    return false;
}

bool Library::add(const dl_camera &c, const dl_clip &clip, bool first, bool keep)
{
    const ClipKey k(c.did, clip.start);
    QHash<ClipKey, dl_job>::const_iterator i = m_jobs.constFind(k);
    if (i != m_jobs.constEnd() && (i->state == DL_QUEUED || i->state == DL_ACTIVE)) return false;
    const QString place = target(c, clip), file = nativePath(place);
    if (fromPreview(c, clip, place)) { m_saved[c.did].insert(clip.start); m_counts.remove(c.did); m_alone[c.did].insert(clip.start, m_targets.take(k)); return false; }
    dl_job j = {};
    j.id = dl_add(c.did, clip, reinterpret_cast<const WCHAR *>(file.utf16()), first, keep);
    if (!j.id) return false;
    if (!m_running) m_batch = j.id;
    m_running = true;
    memcpy(j.did, c.did, sizeof j.did);
    j.clip = clip;
    j.first = first;
    j.keep = keep;
    m_jobs.insert(k, j);
    return true;
}

bool Library::addDamaged(const dl_camera &c, const dl_clip &clip)
{
    dropFromJoins({ ClipKey(c.did, clip.start) });
    return add(c, clip, false, true);
}

/* What the user cancelled or deleted is not downloaded on its own again, also after a restart. */
void Library::leaveOut(const QSet<ClipKey> &clips)
{
    if (autoMode() == AutoOff) return;
    QSet<QByteArray> changed;
    for (const ClipKey &k : clips) if (!leftOut(k.first).contains(k.second)) { m_left[k.first].insert(k.second); changed.insert(k.first); }
    for (const QByteArray &did : changed) storeLeft(did);
}
const QSet<DWORD> &Library::leftOut(const QByteArray &did)
{
    if (!m_left.contains(did)) {
        QSet<DWORD> &s = m_left[did];
        for (const QString &t : settings().value(key("auto_left", did)).toString().split(' ', QString::SkipEmptyParts)) s.insert(t.toUInt());
    }
    return m_left[did];
}
void Library::storeLeft(const QByteArray &did)
{
    QStringList l;
    for (DWORD t : m_left[did]) l << QString::number(t);
    if (l.isEmpty()) settings().remove(key("auto_left", did)); else settings().setValue(key("auto_left", did), l.join(' '));
}

void Library::cancelAll()
{
    refreshJobs();
    QSet<ClipKey> clips;
    for (const dl_job &j : m_jobs) if (j.state == DL_QUEUED || j.state == DL_ACTIVE) clips.insert(ClipKey(j.did, j.clip.start));
    for (const Kept &k : m_kept) clips.insert(ClipKey(k.did, k.clip.start));
    leaveOut(clips);
    dl_cancel(0);
    m_kept.clear();
    stopImport();
    stopJoin();
    m_groups.clear();
    const QVector<Export> exports = m_exports;
    m_exports.clear();
    for (const Export &x : exports) removeFetched(x);
    noteJoins();
    refreshJobs();
    storeQueue();
}

void Library::cancel(const QSet<ClipKey> &clips)
{
    refreshJobs();
    leaveOut(clips);
    dropFromJoins(clips);
    for (const ClipKey &k : clips) {
        const dl_job j = m_jobs.value(k, dl_job());
        if (j.id && (j.state == DL_QUEUED || j.state == DL_ACTIVE)) dl_cancel(j.id);
    }
    m_kept.erase(std::remove_if(m_kept.begin(), m_kept.end(), [&](const Kept &k) { return clips.contains(ClipKey(k.did, k.clip.start)); }), m_kept.end());
    refreshJobs();
    storeQueue();
}

void Library::cancelCamera(const QByteArray &did)
{
    QSet<ClipKey> clips;
    refreshJobs();
    for (const dl_job &j : m_jobs) if (did == j.did && (j.state == DL_QUEUED || j.state == DL_ACTIVE)) clips.insert(ClipKey(did, j.clip.start));
    for (const Kept &k : m_kept) if (did == k.did) clips.insert(ClipKey(did, k.clip.start));
    for (const ClipKey &k : m_joining) if (did == k.first) clips.insert(k);
    cancel(clips);
}

QSet<QByteArray> Library::retryFailed()
{
    QVector<dl_job> failed;
    QSet<QByteArray> dids;
    refreshJobs();
    for (const dl_job &j : m_jobs) if (j.state == DL_FAILED && inBatch(j)) failed << j;
    std::sort(failed.begin(), failed.end(), [](const dl_job &a, const dl_job &b) { return a.id < b.id; });
    for (const dl_camera &c : cameras())
        for (const dl_job &j : failed) if (!strcmp(c.did, j.did)) { m_retry.remove(ClipKey(c.did, j.clip.start)); if (add(c, j.clip, j.first, j.keep)) dids.insert(c.did); }
    storeQueue();
    return dids;
}

/* A camera whose connection was lost is opened again within minutes. */
bool Library::working(const QDateTime &now)
{
    bool left = false;
    if (m_thread || m_import) return true;
    if (dl_paused()) return false;
    QSet<QByteArray> on;
    for (const dl_camera &c : cameras()) if (c.connected) on.insert(c.did);
    for (const dl_job &j : m_jobs) {
        if (j.state != DL_QUEUED && j.state != DL_ACTIVE) continue;
        left = true;
        if (on.contains(j.did)) { m_worked = now; break; }
    }
    return left && m_worked.isValid() && m_worked.secsTo(now) < 10 * 60;
}
bool Library::keepAwake() const { return settings().value("awake", false).toBool(); }
void Library::setKeepAwake(bool on) { settings().setValue("awake", on); }

/* One line for each clip: camera ID, start, length, 1 if it goes first. After that, only if it is saved although it is damaged: 1. */
static QString queueFile() { return QFileInfo(settings().fileName()).path() + "/queue.txt"; }

void Library::loadQueue()
{
    loadJoins();
    QFile f(queueFile());
    if (!f.open(QIODevice::ReadOnly)) return;
    m_stored = f.readAll();
    m_kept.clear();
    for (const QByteArray &line : m_stored.split('\n')) {
        const QList<QByteArray> p = line.trimmed().split(' ');
        if (p.size() != 4 && p.size() != 5) continue;
        const Kept k = { p[0], { DWORD(p[1].toUInt()), DWORD(p[2].toUInt()) }, p[3] == "1", p.value(4) == "1" };
        if (!k.did.isEmpty() && k.did.size() < DL_ID_LEN && k.clip.start) m_kept << k;
    }
}

int Library::resumeQueue()
{
    int added = 0;
    if (m_kept.isEmpty()) return 0;
    refreshJobs();
    for (const dl_camera &c : cameras()) {
        if (std::none_of(m_kept.cbegin(), m_kept.cend(), [&c](const Kept &k) { return k.did == c.did; })) continue;
        const QSet<DWORD> have = saved(c);
        QVector<Kept> rest;
        for (const Kept &k : m_kept) {
            if (k.did != c.did) rest << k;
            else if (!have.contains(k.clip.start) && add(c, k.clip, k.first, k.keep)) added++;
        }
        m_kept = rest;
    }
    return added;
}

void Library::storeQueue()
{
    storeJoins();
    QVector<dl_job> left;
    for (const dl_job &j : m_jobs) if (j.state == DL_QUEUED || j.state == DL_ACTIVE) left << j;
    std::sort(left.begin(), left.end(), [](const dl_job &a, const dl_job &b) { return a.id < b.id; });
    QByteArray text;
    const auto line = [&text](const QByteArray &did, const dl_clip &c, bool first, bool keep) {
        text += did + ' ' + QByteArray::number(uint(c.start)) + ' ' + QByteArray::number(uint(c.seconds)) + (first ? " 1" : " 0") + (keep ? " 1\n" : "\n");
    };
    for (const dl_job &j : left) line(j.did, j.clip, j.first, j.keep);
    for (const Kept &k : m_kept) line(k.did, k.clip, k.first, k.keep);
    if (text == m_stored) return;
    if (text.isEmpty() ? QFile::remove(queueFile()) : [&text] {
            QDir().mkpath(QFileInfo(queueFile()).path());
            QSaveFile f(queueFile());
            return f.open(QIODevice::WriteOnly) && f.write(text) == text.size() && f.commit();
        }()) m_stored = text;
}

/* ---- automatic downloads ---- */

AutoMode Library::autoMode() const { return AutoMode(qBound(0, settings().value("auto/mode", 0).toInt(), 2)); }
QTime Library::autoTime() const { const QTime t = QTime::fromString(settings().value("auto/time").toString(), "HH:mm"); return t.isValid() ? t : QTime(3, 0); }
bool Library::autoOlder() const { return settings().value("auto/older", false).toBool(); }
bool Library::autoCamera(const QByteArray &did) const { return settings().value(key("auto_camera", did), true).toBool(); }

static void startFrom(const QDateTime &now, bool older)
{
    settings().remove("auto_handled");
    settings().remove("auto_left");
    settings().setValue("auto/since", older ? 0u : uint(now.toSecsSinceEpoch()));
    settings().setValue("auto/from", uint(now.toSecsSinceEpoch()));
}

void Library::setAuto(AutoMode mode, const QTime &time, bool older)
{
    const QDateTime now = QDateTime::currentDateTime();
    if ((mode != AutoOff && autoMode() == AutoOff) || older != autoOlder()) { startFrom(now, older); m_left.clear(); }
    if (mode == AutoDaily && (autoMode() != AutoDaily || time != autoTime())) settings().remove("auto_day");
    settings().setValue("auto/mode", int(mode));
    settings().setValue("auto/time", time.toString("HH:mm"));
    settings().setValue("auto/older", older);
}
void Library::setAutoCamera(const QByteArray &did, bool on) { settings().setValue(key("auto_camera", did), on); }

DWORD Library::autoDone(const QByteArray &did) const
{
    const QString k = key("auto_handled", did);
    return settings().contains(k) ? settings().value(k).toUInt() : settings().value("auto/since", 0).toUInt();
}

/* Everything up to the returned time has been dealt with and is not downloaded again,
 * even if the file was moved away since. Clips that could not be fetched are tried
 * again later, unless the camera has no such video. */
DWORD Library::handled(const dl_camera &c, const QVector<dl_clip> &clips)
{
    const QString k = key("auto_handled", c.did);
    const DWORD before = autoDone(c.did);
    DWORD t = before;
    for (const dl_clip &clip : clips) {
        if (clip.start <= t) continue;
        const dl_job j = m_jobs.value(ClipKey(c.did, clip.start), dl_job());
        const bool over = leftOut(c.did).contains(clip.start) || m_joined.value(c.did).contains(clip.start) || m_damaged.value(c.did).contains(clip.start) || (j.id && (j.state == DL_DONE || j.state == DL_SKIPPED || j.state == DL_CANCELLED
                                   || (j.state == DL_FAILED && (dl_hopeless(j.error) || j.keep))));
        if (!over) break;
        t = clip.start;
    }
    if (t != before) {
        settings().setValue(k, uint(t));
        QSet<DWORD> &left = m_left[c.did];
        const int n = left.size();
        for (auto i = left.begin(); i != left.end(); ) if (*i <= t) i = left.erase(i); else ++i;
        if (left.size() != n) storeLeft(c.did);
    }
    return t;
}

bool Library::autoOpen() const { return settings().value("auto/open", false).toBool(); }
void Library::setAutoOpen(bool on) { settings().setValue("auto/open", on); }

bool Library::autoDue(const QByteArray &did, const QDateTime &now) const
{
    const AutoMode mode = autoMode();
    if (mode == AutoOff || !autoOpen() || !autoCamera(did)) return false;
    return mode == AutoAlways || (now.time() >= autoTime() && settings().value(key("auto_day", did)).toString() != now.date().toString(Qt::ISODate));
}

int Library::autoStep(const QDateTime &now)
{
    const AutoMode mode = autoMode();
    int added = 0;
    if (mode == AutoOff) return 0;
    const DWORD from = settings().value("auto/from", 0).toUInt();   /* recordings since then do not wait for older ones */
    const JoinChoice how = joinChoice(true);
    refreshJobs();
    for (const dl_camera &c : cameras()) {
        if (!autoCamera(c.did)) continue;
        const QVector<dl_clip> all = clips(c.did);
        const DWORD done = handled(c, all);
        dl_forget(c.did, done, m_batch);                       /* the app can run for weeks */
        if (mode == AutoDaily) {
            const QString day = now.date().toString(Qt::ISODate), k = key("auto_day", c.did);
            if (!c.listed || now.time() < autoTime() || settings().value(k).toString() == day) continue;
            settings().setValue(k, day);
        }
        for (const dl_clip &clip : all) {
            if (clip.start <= done || qint64(clip.start) + clip.seconds + SETTLE_SECONDS > now.toSecsSinceEpoch()) continue;
            const ClipKey k(c.did, clip.start);
            if (leftOut(c.did).contains(clip.start) || isDamaged(c, clip.start)) continue;
            const dl_job j = m_jobs.value(k, dl_job());
            if (j.id) {                                        /* only what failed for now is added again, after a while */
                if (j.state != DL_FAILED || dl_hopeless(j.error) || j.keep) continue;      /* a damaged one is up to the user */
                QDateTime &t = m_retry[k];
                if (!t.isValid()) t = now.addSecs(RETRY_SECONDS);
                if (now < t) continue;
                m_retry.remove(k);
            }
            const bool here = saved(c).contains(clip.start);
            if (m_joined[c.did].contains(clip.start)) continue;
            if (add(c, clip, clip.start >= from)) added++;
            if (how.period != JoinNone && !m_joining.contains(k)) {
                group(c.did, true, how, clip.start).clips << Member{ clip, !here, 0, QDateTime() };
                m_joining.insert(k);
            }
        }
    }
    return added;
}
