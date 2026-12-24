/* The part of the library that makes one video of several recordings. */
#include "library.h"
#include "mp4.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStorageInfo>
#include <QThread>
#include <algorithm>
#include <new>

static const int AGAIN_SECONDS = 5 * 60, TRIES = 3;             /* for a clip that did not come, or a file that could not be written */
static const int MOVES = 30;                                    /* a new file can be in use for a moment, by a virus scanner for example */
static const int AWAY_SECONDS = 2 * 86400, AWAKE_SECONDS = 3600;
static const int MAX_MINUTES = 31 * 24 * 60;
static const int REMOVE_MS = 50;                                /* in one step */

qint64 Library::largestFile = 0xFFFFFFFF;                       /* on drives with the FAT file system */

struct JoinedVideo { QString part; QVector<dl_clip> clips; QString name; };

/* Writes the videos next to their final place. What does not fit to the ones before, for example
 * after a change of the picture size, starts another video. */
class JoinThread : public QThread {
public:
    QVector<JoinClip> clips;
    QString folder;
    int minutes = 0;                                            /* at most in one video, if not 0 */
    bool small_files = false;                                   /* the drive has no room for larger ones: several videos */
    bool too_large = false;                                     /* that is what has just been found out */
    QVector<JoinedVideo> done;
    QSet<DWORD> joined;                                         /* for collect() */
    int moves = 0;
    QString bad;                                                /* the joined video that a clip could not be taken out of */
    int error = 0;                                              /* of Windows */
    std::atomic<int> percent{ 0 };
    std::atomic<bool> stop{ false };

protected:
    void run() override
    {
        try { write(); }
        catch (const std::bad_alloc &) { fail(ERROR_NOT_ENOUGH_MEMORY); }
    }

private:
    std::unique_ptr<Mp4Parts> parts;                            /* the joined video that the last clip was taken out of */
    QString parts_file;
    std::unique_ptr<Mp4Writer> w;                               /* writes the last one of "done" */

    bool openParts(const QString &file)
    {
        if (parts && parts_file == file) return true;
        parts.reset(new Mp4Parts);
        parts_file = file;
        if (parts->open(file)) return true;
        const int e = parts->error;
        parts.reset();
        error = e ? e : ERROR_FILE_CORRUPT;
        bad = file;
        return false;
    }

    bool read(Mp4File &f, const JoinClip &c)
    {
        try {
            if (!c.inside) return f.open(c.file, stop);
            if (openParts(c.file) && parts->read(c.clip.start, &f, stop)) return true;
            if (!f.error) f.error = error ? error : ERROR_FILE_CORRUPT;     /* there is no other file of it */
            if (!stop) bad = c.file;
        } catch (const std::bad_alloc &) { if (c.inside) f.error = ERROR_NOT_ENOUGH_MEMORY; }
        return false;
    }

    void write()
    {
        qint64 size = 0;
        for (const JoinClip &c : clips) {
            if (c.inside && !openParts(c.file)) return;
            size += c.inside ? qint64(parts->bytes(c.clip.start)) : QFileInfo(c.file).size();
        }
        const QStorageInfo disk(folder);
        if (disk.isValid() && disk.bytesAvailable() < size + (qint64(100) << 20)) { error = ERROR_DISK_FULL; return; }
        for (const QString &f : QDir(folder).entryList(QStringList("joining-*.part"), QDir::Files)) QFile::remove(folder + '/' + f);     /* the app was closed meanwhile */

        Mp4File before;
        int last = -1;                                          /* the clip of that file */
        double seconds = 0;                                     /* of the video so far */
        for (int i = 0; i < clips.size() && !stop; i++) {
            percent = i * 100 / clips.size();
            Mp4File f;
            if (!read(f, clips[i])) {
                if (!f.error) continue;                         /* it stays a file of its own */
                fail(f.error);
                return;
            }
            const double length = double(f.tracks[0].length()) / f.tracks[0].scale;
            if (!clips[i].clip.seconds) clips[i].clip.seconds = DWORD(length + 0.5);
            const bool room = !w || w->room(f, Library::largestFile), fits = last >= 0 && mp4_alike(before, f) && !(w && w->full()) && (room || !small_files) && (!minutes || seconds + length <= minutes * 60);
            seconds = fits ? seconds + length : length;
            if (w && !fits && !finish()) return;
            if (!w && fits) {
                w.reset(new Mp4Writer);
                done << JoinedVideo{ folder + "/joining-" + QString::number(uint(clips[last].clip.start)) + ".part", { clips[last].clip }, QString() };
                if (!w->open(done.last().part) || !w->add(before, stop, clips[last].clip.start)) { fail(w->error()); return; }
            }
            if (w) {
                if (!w->add(f, stop, clips[i].clip.start)) { too_large = !room; fail(w->error()); return; }
                done.last().clips << clips[i].clip;
            }
            before = f;
            last = i;
        }
        if (w) finish();
    }

    bool finish()
    {
        const bool room = w->room(Mp4File(), Library::largestFile);
        if (stop || !w->finish(done.last().clips[0].start, stop)) { too_large = !room; fail(w->error()); return false; }
        w.reset();
        return true;
    }

    void fail(int why)                                          /* the videos before this one are complete */
    {
        error = why;
        if (!w) return;
        w->close();
        w.reset();
        QFile::remove(done.last().part);
        done.removeLast();
    }
};

/* ---- what belongs together ---- */

JoinChoice Library::joinChoice(bool automatic) const
{
    const QString k = automatic ? "join/auto" : "join/manual";
    JoinChoice c = { JoinPeriod(qBound(0, settings().value(k, 0).toInt(), automatic ? int(JoinMinutes) : int(JoinLength))), qBound(2, settings().value(k + "_minutes", 0).toInt(), MAX_MINUTES) };
    return c;
}
void Library::setJoinChoice(bool automatic, const JoinChoice &how)
{
    const QString k = automatic ? "join/auto" : "join/manual";
    settings().setValue(k, int(how.period));
    if (how.period == JoinMinutes) settings().setValue(k + "_minutes", how.minutes);
}

/* A clip belongs to the period in which it begins, by the clock on the wall. */
Library::Bucket Library::bucket(const JoinChoice &how, DWORD start)
{
    static DWORD quarter = 0;                                   /* the offset changes at a quarter of an hour, if at all; asking for it is slow */
    static int offset = 0;
    if (start / 900 != quarter) { quarter = start / 900; offset = QDateTime::fromSecsSinceEpoch(start).offsetFromUtc(); }
    return bucket(how, start, offset);
}

Library::Bucket Library::bucket(const JoinChoice &how, DWORD start, int offset)
{
    const qint64 wall = qint64(start) + offset;
    const QDate day = QDate(1970, 1, 1).addDays(wall / 86400);
    switch (how.period) {
    case JoinHour:    return Bucket(offset, wall / 3600);
    case JoinDay:     return Bucket(0, day.toJulianDay());
    case JoinMonth:   return Bucket(0, day.year() * 12 + day.month());
    case JoinMinutes: return Bucket(offset, wall / (60 * qMax(1, how.minutes)));
    default:          return Bucket(0, 0);
    }
}

/* When the offset is the same at both ends of a day, it is not asked for again on that day. */
int Library::Offsets::at(DWORD start)
{
    const auto ask = [](qint64 t) { return QDateTime::fromSecsSinceEpoch(t).offsetFromUtc(); };
    if (start / 86400 != day) {
        day = start / 86400;
        offset = ask(day * 86400);
        same = offset == ask((day + 1) * 86400);
    }
    return same ? offset : ask(start);
}

int Library::groupEnd(const QVector<dl_clip> &clips, int first, const JoinChoice &how, Offsets &offsets)
{
    int end = first + 1;
    if (how.period == JoinLength) {
        for (qint64 seconds = clips[first].seconds; end < clips.size() && (seconds += clips[end].seconds) <= LENGTH_MINUTES * 60; end++) {}
        return end;
    }
    const auto of = [&](int i) { return bucket(how, clips[i].start, offsets.at(clips[i].start)); };
    const Bucket b = of(first);
    while (end < clips.size() && of(end) == b) end++;
    return end;
}

QVector<dl_clip> Library::notJoined(const QByteArray &did, QVector<dl_clip> clips) const
{
    const QHash<DWORD, QString> joined = m_joined.value(did), alone = m_alone.value(did), damaged = m_damaged.value(did);
    clips.erase(std::remove_if(clips.begin(), clips.end(), [&](const dl_clip &k) { return joined.contains(k.start) || (damaged.contains(k.start) && !alone.contains(k.start)) || inJoin(ClipKey(did, k.start)); }), clips.end());
    std::sort(clips.begin(), clips.end(), [](const dl_clip &a, const dl_clip &b) { return a.start < b.start; });
    return clips;
}

JoinPlan Library::planned(const dl_camera &c, const QVector<dl_clip> &clips, const JoinChoice &how)
{
    JoinPlan p = {};
    saved(c);
    const QVector<dl_clip> all = notJoined(c.did, clips);
    Offsets offsets = { -1, false, 0 };
    for (int i = 0, end; i < all.size(); i = end) {
        end = groupEnd(all, i, how, offsets);
        if (end - i < 2) { p.alone++; continue; }
        qint64 seconds = 0;
        for (int k = i; k < end; k++) seconds += all[k].seconds;
        p.clips += end - i;
        p.videos++;
        p.seconds = qMax(p.seconds, seconds);
    }
    return p;
}

Library::Group &Library::group(const QByteArray &did, bool automatic, const JoinChoice &how, DWORD start)
{
    const Bucket b = bucket(how, start);
    if (automatic) for (Group &g : m_groups) if (g.automatic && g.did == did && g.how == how && g.bucket == b) return g;
    m_groups << Group{ ++m_lastGroup, did, automatic, how, b, {}, QDateTime(), 0, 0, 0 };
    return m_groups.last();
}

void Library::noteJoins()
{
    m_groups.erase(std::remove_if(m_groups.begin(), m_groups.end(), [](const Group &g) { return g.clips.isEmpty(); }), m_groups.end());
    m_joining.clear();
    for (const Group &g : m_groups) for (const Member &m : g.clips) m_joining.insert(ClipKey(g.did, m.clip.start));
    m_version++;
}

int Library::join(const dl_camera &c, QVector<dl_clip> clips, const JoinChoice &how)
{
    int added = 0;
    Offsets offsets = { -1, false, 0 };
    refreshJobs();
    const QSet<DWORD> here = saved(c);
    const auto coming = [&](const dl_clip &k) { const dl_job j = m_jobs.value(ClipKey(c.did, k.start), dl_job()); return j.id && (j.state == DL_QUEUED || j.state == DL_ACTIVE); };
    clips = notJoined(c.did, clips);
    for (int i = 0, end; i < clips.size(); i = end) {
        end = groupEnd(clips, i, how, offsets);
        QVector<Member> v;
        for (int k = i; k < end; k++) {
            const bool is_here = here.contains(clips[k].start);
            v << Member{ clips[k], !is_here && !coming(clips[k]), 0, QDateTime() };
            if (!is_here && add(c, clips[k])) added++;
        }
        if (v.size() > 1) group(c.did, false, how, clips[i].start).clips = v;
    }
    noteJoins();
    return added;
}

void Library::keepAlone(const QSet<ClipKey> &clips)
{
    for (Group &g : m_groups) for (Member &m : g.clips) if (m.own && clips.contains(ClipKey(g.did, m.clip.start))) m.own = false;
    for (Export &x : m_exports) for (const JoinClip &k : x.clips) if (clips.contains(ClipKey(x.camera.did, k.clip.start))) x.own.remove(k.clip.start);
}

void Library::dropFromJoins(const QSet<ClipKey> &clips)
{
    bool any = false;
    for (const ClipKey &k : clips) any = any || inJoin(k);
    if (!any) return;
    for (Group &g : m_groups) {
        const int n = g.clips.size();
        g.clips.erase(std::remove_if(g.clips.begin(), g.clips.end(), [&](const Member &m) { return clips.contains(ClipKey(g.did, m.clip.start)); }), g.clips.end());
        if (n != g.clips.size() && m_thread && g.id == m_threadGroup) stopJoin();
    }
    noteJoins();
}

/* ---- the work ---- */

Library::~Library() { stopImport(); stopJoin(); }

void Library::stopJoin()
{
    if (!m_thread) return;
    m_thread->stop = true;
    m_thread->wait();
    for (const JoinedVideo &v : m_thread->done) QFile::remove(v.part);
    delete m_thread;
    m_thread = nullptr;
    m_version++;
}

Library::JoinState Library::joinState() const
{
    JoinState s = { m_groups.size(), -1, QByteArray(), 0, 0, 0, m_exports.size(), 0 };
    for (const Export &x : m_exports) for (DWORD t : x.fetched) if (!m_alone.value(x.camera.did).contains(t)) s.fetching++;
    for (const Group &g : m_groups) if (!s.error) s.error = g.error;
    if (m_thread && !m_threadGroup) {
        s.percent = m_percent;
        s.did = m_exports.first().camera.did;
        s.first = m_exports.first().clips.first().clip.start;
        s.last = m_exports.first().clips.last().clip.start + m_exports.first().clips.last().clip.seconds;
    } else if (m_thread) for (const Group &g : m_groups) if (g.id == m_threadGroup) {
        s.waiting--;
        s.percent = m_percent;
        s.did = g.did;
        s.first = g.clips.first().clip.start;
        s.last = g.clips.last().clip.start + g.clips.last().clip.seconds;
    }
    return s;
}

/* An automatic one waits until its period is over and the camera's list has nothing more for it. */
bool Library::periodOver(const Group &g, const dl_camera &c, const QDateTime &now)
{
    if (autoMode() == AutoOff || !autoCamera(g.did) || !(joinChoice(true) == g.how)) return true;
    const DWORD last = g.clips.last().clip.start, done = autoDone(g.did);
    const QVector<dl_clip> all = clips(g.did);
    if (bucket(g.how, DWORD(now.toSecsSinceEpoch())) == g.bucket) return false;
    if (all.isEmpty() || all.last().start <= last || bucket(g.how, all.last().start) == g.bucket) return qint64(last) + AWAY_SECONDS < now.toSecsSinceEpoch() && m_awake.secsTo(now) >= AWAKE_SECONDS;     /* the camera is away, not the computer */
    const QSet<DWORD> here = saved(c);
    for (const dl_clip &k : all) {
        const ClipKey key(g.did, k.start);
        if (k.start > done && bucket(g.how, k.start) == g.bucket && !inJoin(key) && !here.contains(k.start) && !leftOut(g.did).contains(k.start) && !m_jobs.contains(key)) return false;
    }
    return true;
}

bool Library::lookAtGroup(Group &g, const dl_camera &c, const QDateTime &now)
{
    const QSet<DWORD> here = saved(c);
    const QHash<DWORD, QString> joined = m_joined[g.did];
    bool pending = false, there = false;
    QHash<QString, bool> videos;                                /* by name: it is really here */
    QHash<QString, bool> good;                                  /* and it can hold the clips */
    QElapsedTimer time;
    time.start();
    QVector<Member> rest;
    rest.reserve(g.clips.size());
    const auto earlier = [](const Member &a, const Member &b) { return a.clip.start < b.clip.start; };
    if (!std::is_sorted(g.clips.cbegin(), g.clips.cend(), earlier)) std::sort(g.clips.begin(), g.clips.end(), earlier);
    for (Member &m : g.clips) {
        if (isDamaged(c, m.clip.start)) continue;               /* the others go without it, and its file stays */
        const dl_job j = m_jobs.value(ClipKey(g.did, m.clip.start), dl_job());
        if (j.id && j.state == DL_SKIPPED) m.own = false;       /* the file was there already, although nobody knew: the drive was away, for example */
        if (joined.contains(m.clip.start)) {                    /* done: only what was downloaded for it goes */
            const QString file = path(c, m.clip), video = joined[m.clip.start];
            if (m.own && !videos.contains(video)) videos[video] = QFile::exists(joinedFile(c, m.clip.start));
            if (m.own && !videos[video]) { m_saved.remove(g.did); return false; }     /* gone again */
            if (m.own && !good.contains(video)) {
                qint64 size = 0;
                for (const Member &k : g.clips) if (joined.value(k.clip.start) == video) size += QFileInfo(path(c, k.clip)).size();
                good[video] = QFileInfo(joinedFile(c, m.clip.start)).size() >= size / 2 && mp4_whole(joinedFile(c, m.clip.start));
            }
            if (m.own && !good[video]) m.own = false;           /* never remove the only copy */
            if (!m.own || (time.elapsed() < REMOVE_MS && (!QFile::exists(file) || QFile::remove(file)))) {
                if (m.own) { const QString place = m_alone[g.did].take(m.clip.start); if (!place.isEmpty()) count(g.did, place, -1); QDir().rmdir(QFileInfo(file).path()); }
                continue;
            }
            pending = true;                                     /* it is open somewhere, or there are many */
        } else if (!here.contains(m.clip.start)) {
            if (!there && !(there = QDir().mkpath(folder()))) {     /* the drive is away: nothing is known about the files */
                g.again = now.addSecs(AGAIN_SECONDS);
                g.error = ERROR_PATH_NOT_FOUND;
                m_saved.remove(g.did);
                m_version++;
                return false;
            }
            if (j.id && j.state != DL_QUEUED && j.state != DL_ACTIVE && (j.state != DL_FAILED || dl_hopeless(j.error))) continue;
            if (!j.id || j.state == DL_FAILED) {
                if (j.id && !m.again.isValid()) m.again = now.addSecs(AGAIN_SECONDS);
                else if (!j.id || now >= m.again) {
                    if (m.tries++ >= TRIES) continue;           /* the others go without it */
                    m.again = QDateTime();
                    add(c, m.clip, g.automatic);
                }
            }
            pending = true;
        }
        rest << m;
    }
    if (rest.size() != g.clips.size()) m_version++;
    g.clips = rest;
    return !pending && !rest.isEmpty();
}

/* Of the period of an automatic one, also what is here from before. */
void Library::addFromBefore(Group &g, const dl_camera &c)
{
    saved(c);
    const QHash<DWORD, QString> &alone = m_alone[g.did];
    const QSet<DWORD> &left = leftOut(g.did);
    const QHash<DWORD, QString> &joined = m_joined[g.did];
    for (const dl_clip &k : clips(g.did))
        if (alone.contains(k.start) && !joined.contains(k.start) && !left.contains(k.start) && !inJoin(ClipKey(g.did, k.start)) && bucket(g.how, k.start) == g.bucket) g.clips << Member{ k, false, 0, QDateTime() };
    std::sort(g.clips.begin(), g.clips.end(), [](const Member &a, const Member &b) { return a.clip.start < b.clip.start; });
}

void Library::joinStep(const QDateTime &now)
{
    if (!m_awake.isValid() || qAbs(m_lastStep.secsTo(now)) > 600) m_awake = now;    /* the app was started, or the computer slept */
    m_lastStep = now;
    if (m_thread) {
        if (!m_thread->isFinished()) {
            if (m_percent != m_thread->percent) { m_percent = m_thread->percent; m_version++; }
            return;
        }
        if (!(m_threadGroup ? collect(now) : collectExport())) return;
    }
    if (nextExport()) { startExport(); return; }
    if (m_groups.isEmpty()) return;
    refreshJobs();
    const int before = m_joining.size();
    int left = 0;
    for (const dl_camera &c : cameras()) for (Group &g : m_groups) {
        if (m_thread || g.did != c.did || (g.again.isValid() && now < g.again) || !lookAtGroup(g, c, now) || (g.automatic && !periodOver(g, c, now))) continue;
        if (g.automatic) addFromBefore(g, c);
        if (g.clips.size() < 2) { g.clips.clear(); continue; }
        m_thread = new JoinThread;
        m_thread->folder = folder() + '/' + cameraFolder(c);
        m_thread->small_files = m_smallFiles;
        for (const Member &m : g.clips) m_thread->clips << JoinClip{ path(c, m.clip), m.clip, false };
        m_threadGroup = g.id;
        m_percent = 0;
        m_thread->start(QThread::LowPriority);
    }
    for (const Group &g : m_groups) left += g.clips.size();
    if (left != before) noteJoins();
    else if (m_thread) m_version++;
}

QString nativePath(const QString &path)
{
    const QString p = QDir::toNativeSeparators(path);
    return p.size() < 240 ? p : p.startsWith("\\\\") ? "\\\\?\\UNC" + p.mid(1) : "\\\\?\\" + p;
}

/* ---- videos in a place that the user chose ---- */

JoinPlan Library::exportPlan(QVector<dl_clip> clips, const JoinChoice &how, bool *known)
{
    JoinPlan p = {};
    Offsets offsets = { -1, false, 0 };
    std::sort(clips.begin(), clips.end(), [](const dl_clip &a, const dl_clip &b) { return a.start < b.start; });
    *known = std::all_of(clips.cbegin(), clips.cend(), [](const dl_clip &k) { return k.seconds > 0; });
    for (int i = 0, end; i < clips.size(); i = end) {
        end = groupEnd(clips, i, how, offsets);
        if (end - i < 2) { p.alone++; continue; }
        qint64 seconds = 0;
        for (int k = i; k < end; k++) seconds += clips[k].seconds;
        p.clips += end - i;
        p.videos++;
        p.seconds = qMax(p.seconds, seconds);
    }
    return p;
}

static QString stamp(qint64 t) { const QDateTime d = QDateTime::fromSecsSinceEpoch(t); return d.toString("yyyy-MM-dd_HH-mm-ss") + offsetText(d); }
static QString videoName(const dl_clip &first, const dl_clip &last, const QString &id) { return stamp(first.start) + " - " + stamp(qint64(last.start) + last.seconds) + '-' + id; }
QString Library::exportName(const dl_camera &c, const dl_clip &first, const dl_clip &last) { return videoName(first, last, fileId(c.did)) + ".mp4"; }

QString Library::freeName(const QString &folder, const QString &name)
{
    QString n = name;
    for (int i = 2; QFile::exists(folder + '/' + n); i++) n = name.left(name.size() - 4) + " (" + QString::number(i) + ").mp4";
    return n;
}

QString Library::exportFolder(const dl_camera &c, const dl_clip &first)
{
    const QString place = QFileInfo(path(c, first)).path(), top = QFileInfo(place).path();
    int n = QFileInfo(place).fileName().toInt();
    if (!m_fat || n < 1 || n > 9999 || top != folder() + '/' + cameraFolder(c)) return place;
    const QVector<int> used = m_entries.value(c.did);
    while (n <= used.size() && used[n - 1] + fatEntries(exportName(c, first, first)) > folderEntries) n++;
    const QString d = top + '/' + QString::number(n);
    return QDir().mkpath(d) ? d : place;
}

/* A file of its own, or the joined video. */
JoinClip Library::source(const dl_camera &c, const dl_clip &clip)
{
    const bool inside = joined(c).contains(clip.start);
    return JoinClip{ inside ? joinedFile(c, clip.start) : path(c, clip), clip, inside };
}

QSet<DWORD> Library::outside(const dl_camera &c, const QVector<dl_clip> &clips)
{
    QHash<QString, std::shared_ptr<Mp4Parts>> videos;
    const QSet<DWORD> inside = joined(c);
    QSet<DWORD> n;
    for (const dl_clip &k : clips) {
        if (!inside.contains(k.start)) continue;
        const QString file = joinedFile(c, k.start);
        std::shared_ptr<Mp4Parts> &p = videos[file];
        if (!p) { p = std::make_shared<Mp4Parts>(); p->open(file); }
        if (!p->has(k.start)) n.insert(k.start);
    }
    return n;
}

bool Library::exportJoined(const dl_camera &c, QVector<dl_clip> clips, const JoinChoice &how, const QString &target, bool folder)
{
    Offsets offsets = { -1, false, 0 };
    clips.erase(std::remove_if(clips.begin(), clips.end(), [&](const dl_clip &k) { return isDamaged(c, k.start); }), clips.end());
    std::sort(clips.begin(), clips.end(), [](const dl_clip &a, const dl_clip &b) { return a.start < b.start; });
    if (!folder) for (const dl_clip &k : clips) if (!QDir::cleanPath(source(c, k).file).compare(QDir::cleanPath(target), Qt::CaseInsensitive)) return false;
    forgetExport();
    const QSet<DWORD> again = outside(c, clips);
    refreshJobs();
    for (int i = 0, end; i < clips.size(); i = end) {
        end = how.period == JoinLength ? clips.size() : groupEnd(clips, i, how, offsets);     /* the thread knows the real lengths */
        if (end - i < 2) { m_exportState.alone++; continue; }
        Export x = { c, {}, how.period == JoinLength ? int(LENGTH_MINUTES) : 0, folder ? target : QFileInfo(target).path(), folder ? QString() : target, fileId(c.did), false, {}, {} };
        for (int k = i; k < end; k++) {
            x.clips << source(c, clips[k]);
            if (!again.contains(clips[k].start)) continue;
            x.fetched.insert(clips[k].start);
            add(c, clips[k], true);
        }
        x.own = x.fetched;
        m_exports << x;
    }
    m_version++;
    return true;
}

/* The joined video still has them. */
void Library::removeFetched(const Export &x)
{
    const QByteArray did = x.camera.did;
    saved(x.camera);
    for (DWORD t : x.own) {
        bool wanted = false;
        for (Export &o : m_exports) for (const JoinClip &k : o.clips) if (did == o.camera.did && k.clip.start == t && !k.inside) { wanted = true; o.own.insert(t); }
        if (wanted) continue;
        const dl_job j = m_jobs.value(ClipKey(did, t), dl_job());
        if (j.id && (j.state == DL_QUEUED || j.state == DL_ACTIVE)) dl_cancel(j.id);
        const QString place = m_alone[did].value(t), video = joinedFile(x.camera, t), file = path(x.camera, dl_clip{ t, 0 });
        if (place.isEmpty() || video.isEmpty() || !QFileInfo(video).isFile() || !QFile::remove(file)) continue;
        m_alone[did].remove(t);
        count(did, place, -1);
        QDir().rmdir(QFileInfo(file).path());
    }
    refreshJobs();
}

bool Library::nextExport()
{
    if (m_exports.isEmpty()) return false;
    refreshJobs();
    for (int i = 0; i < m_exports.size(); i++) {
        const QByteArray did = m_exports[i].camera.did;
        saved(m_exports[i].camera);
        int waiting = 0, missing = 0;
        for (DWORD t : m_exports[i].fetched) {
            if (m_alone[did].contains(t)) continue;
            const dl_job j = m_jobs.value(ClipKey(did, t), dl_job());
            if (j.id && (j.state == DL_QUEUED || j.state == DL_ACTIVE)) waiting++; else missing++;
        }
        if (missing) {
            m_exportState.missing += missing;
            removeFetched(m_exports.takeAt(i--));
            m_version++;
        } else if (!waiting) {
            m_exports.move(i, 0);
            return true;
        }
    }
    return false;
}

void Library::startExport()
{
    Export &x = m_exports.first();
    for (JoinClip &k : x.clips) if (x.fetched.contains(k.clip.start)) { k.file = path(x.camera, k.clip); k.inside = false; }
    m_thread = new JoinThread;
    m_thread->folder = x.folder;
    m_thread->clips = x.clips;
    m_thread->minutes = x.minutes;
    m_thread->small_files = x.small_files;
    m_threadGroup = 0;
    m_percent = 0;
    m_thread->start(QThread::LowPriority);
    m_version++;
}

bool Library::collectExport()
{
    Export &x = m_exports.first();
    if (!m_thread->bad.isEmpty()) {                             /* the camera may still have what is in there */
        QSet<DWORD> card;
        QVector<dl_clip> again;
        for (const dl_clip &k : clips(x.camera.did)) card.insert(k.start);
        bool all = true;
        for (const JoinClip &k : x.clips) if (k.inside && k.file == m_thread->bad) { again << k.clip; all = all && card.contains(k.clip.start); }
        if (all && !again.isEmpty()) {
            for (const JoinedVideo &v : m_thread->done) QFile::remove(v.part);
            delete m_thread;
            m_thread = nullptr;
            refreshJobs();
            for (JoinClip &k : x.clips) for (const dl_clip &a : again) if (a.start == k.clip.start) k.inside = false;
            for (const dl_clip &k : again) { x.fetched.insert(k.start); x.own.insert(k.start); add(x.camera, k, true); }
            m_version++;
            return true;
        }
    }
    if (m_thread->too_large && !x.small_files) {                /* at once again, as several */
        for (const JoinedVideo &v : m_thread->done) QFile::remove(v.part);
        x.small_files = true;
        delete m_thread;
        m_thread = nullptr;
        return true;
    }
    while (!m_thread->done.isEmpty()) {
        JoinedVideo &v = m_thread->done.first();
        const QString base = videoName(v.clips.first(), v.clips.last(), x.id);
        QString name = x.file;
        if (name.isEmpty()) name = x.folder + '/' + freeName(x.folder, base + ".mp4");
        /* A video of that name can have been here before. What the list says of it is not true for this one. */
        int unlisted = 0;
        QFile list(x.folder + "/joined.txt");
        if (list.exists() && !m_thread->moves) {
            const QByteArray line = '\n' + QFileInfo(name).fileName().toUtf8() + "|\n";
            if (!list.open(QIODevice::Append) || list.write(line) != line.size() || !list.flush()) unlisted = file_error(list);
            list.close();
            m_saved.remove(x.camera.did);
        }
        if (unlisted) { m_thread->error = unlisted; QFile::remove(v.part); }
        else if (!MoveFileExW(LPCWSTR(nativePath(v.part).utf16()), LPCWSTR(nativePath(name).utf16()), x.file.isEmpty() ? 0 : MOVEFILE_REPLACE_EXISTING)) {
            const DWORD e = GetLastError();
            if ((e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_ACCESS_DENIED) && ++m_thread->moves < MOVES) return false;
            m_thread->error = int(e);
            QFile::remove(v.part);
        } else {
            m_exportState.videos++;
            for (const dl_clip &k : v.clips) m_thread->joined.insert(k.start);
        }
        x.file.clear();                                         /* it was for the first one; the others get names of their own */
        m_thread->done.removeFirst();
    }
    if (m_thread->error) m_exportState.error = m_thread->error;
    m_exportState.alone += x.clips.size() - m_thread->joined.size();
    const Export over = m_exports.takeFirst();
    delete m_thread;
    m_thread = nullptr;
    removeFetched(over);
    m_version++;
    return true;
}

/* First the list, then the name: a list without its file is ignored, and clips are only removed when both are there. */
bool Library::collect(const QDateTime &now)
{
    QString id;
    for (const Group &g : m_groups) if (g.id == m_threadGroup) id = fileId(g.did);
    while (!m_thread->done.isEmpty()) {
        JoinedVideo &v = m_thread->done.first();
        const QString base = videoName(v.clips.first(), v.clips.last(), id);
        int error = 0;
        if (v.name.isEmpty()) {
            v.name = freeName(m_thread->folder, base + ".mp4");
            QByteArray line = '\n' + v.name.toUtf8() + '|';
            for (const dl_clip &k : v.clips) line += QByteArray::number(uint(k.start)) + ' ';
            line += '\n';
            QFile list(m_thread->folder + "/joined.txt");
            if (!list.open(QIODevice::Append) || list.write(line) != line.size() || !list.flush()) error = file_error(list);
        }
        if (!error && !MoveFileExW(LPCWSTR(nativePath(v.part).utf16()), LPCWSTR(nativePath(m_thread->folder + '/' + v.name).utf16()), 0)) {   /* never a copy: it would take long, and could be cut off */
            const DWORD e = GetLastError();
            if ((e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_ACCESS_DENIED) && ++m_thread->moves < MOVES) return false;
            error = int(e);
        }
        if (!error) for (const Group &g : m_groups) if (g.id == m_threadGroup) for (const dl_clip &k : v.clips) { m_joined[g.did].insert(k.start, v.name); m_thread->joined.insert(k.start); }
        if (error) { m_thread->error = error; QFile::remove(v.part); }
        m_thread->done.removeFirst();
    }
    for (Group &g : m_groups) {
        if (g.id != m_threadGroup) continue;
        if (m_thread->too_large && !m_smallFiles) { m_smallFiles = true; m_thread->error = 0; }     /* at once again, as several */
        else if (m_thread->error) {
            g.again = now.addSecs(AGAIN_SECONDS << qMin(g.fails++, 6));     /* it can be a lot to write each time */
            m_saved.remove(g.did);                              /* the files may be gone */
        } else g.clips.erase(std::remove_if(g.clips.begin(), g.clips.end(), [&](const Member &m) { return !m_thread->joined.contains(m.clip.start); }), g.clips.end());     /* these stay files of their own */
        g.error = m_thread->error;
    }
    delete m_thread;
    m_thread = nullptr;
    noteJoins();
    return true;
}

/* ---- for the next time the app runs ---- */

/* "g", camera ID, automatic, period, minutes; then a line for each clip: "c", start, length, own. */
static QString joinsFile() { return QFileInfo(settings().fileName()).path() + "/joins.txt"; }

void Library::loadJoins()
{
    QFile f(joinsFile());
    if (!f.open(QIODevice::ReadOnly)) return;
    m_storedJoins = f.readAll();
    m_groups.clear();
    QSet<ClipKey> all;
    for (const QByteArray &line : m_storedJoins.split('\n')) {
        const QList<QByteArray> p = line.trimmed().split(' ');
        if (p.size() == 5 && p[0] == "g" && !p[1].isEmpty() && p[1].size() < DL_ID_LEN)
            m_groups << Group{ ++m_lastGroup, p[1], p[2] == "1", { JoinPeriod(qBound(0, p[3].toInt(), int(JoinLength))), qBound(2, p[4].toInt(), MAX_MINUTES) }, Bucket(), {}, QDateTime(), 0, 0, 0 };
        else if (p.size() == 4 && p[0] == "c" && p[1].toUInt() && !m_groups.isEmpty() && !all.contains(ClipKey(m_groups.last().did, p[1].toUInt()))) {
            all.insert(ClipKey(m_groups.last().did, p[1].toUInt()));
            m_groups.last().clips << Member{ { DWORD(p[1].toUInt()), DWORD(p[2].toUInt()) }, p[3] == "1", 0, QDateTime() };
        }
    }
    for (Group &g : m_groups) if (!g.clips.isEmpty()) g.bucket = bucket(g.how, g.clips.first().clip.start);
    noteJoins();
}

void Library::storeJoins()
{
    QByteArray text;
    for (const Group &g : m_groups) {
        text += "g " + g.did + (g.automatic ? " 1 " : " 0 ") + QByteArray::number(int(g.how.period)) + ' ' + QByteArray::number(g.how.minutes) + '\n';
        for (const Member &m : g.clips) text += "c " + QByteArray::number(uint(m.clip.start)) + ' ' + QByteArray::number(uint(m.clip.seconds)) + (m.own ? " 1\n" : " 0\n");
    }
    if (text == m_storedJoins) return;
    if (text.isEmpty()) { if (QFile::remove(joinsFile())) m_storedJoins = text; return; }
    QDir().mkpath(QFileInfo(joinsFile()).path());
    QSaveFile f(joinsFile());
    if (f.open(QIODevice::WriteOnly) && f.write(text) == text.size() && f.commit()) m_storedJoins = text;
}
