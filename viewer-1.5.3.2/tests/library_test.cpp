/* Checks src/library.cpp with a made-up camera. Usage: library_test <empty folder> */
#include <QElapsedTimer>
#include "../src/library.h"
#include "../src/mp4.h"
#include "low_memory.h"
#include "make_mp4.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QDirIterator>
#include <QFileInfo>
#include <QThread>
#include <cstdio>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

/* ---- stands in for download.c ---- */
static QVector<dl_camera> cams;
static QHash<QByteArray, QVector<dl_clip>> lists;
static QVector<dl_job> queue;
static QVector<QString> paths;
unsigned dl_cameras(dl_camera *o, unsigned n) { for (unsigned i = 0; i < n && i < unsigned(cams.size()); i++) o[i] = cams[i]; return unsigned(cams.size()); }
unsigned dl_clips(const char *d, dl_clip *o, unsigned n) { const QVector<dl_clip> &l = lists[d]; for (unsigned i = 0; i < n && i < unsigned(l.size()); i++) o[i] = l[i]; return unsigned(l.size()); }
unsigned dl_jobs(dl_job *o, unsigned n) { for (unsigned i = 0; i < n && i < unsigned(queue.size()); i++) o[i] = queue[i]; return unsigned(queue.size()); }
void dl_cancel(unsigned id) { for (dl_job &j : queue) if (j.state == DL_QUEUED && (!id || j.id == id)) j.state = DL_CANCELLED; }
static int paused; int dl_paused() { return paused; }
static QVector<QPair<QByteArray, DWORD>> forgotten; static unsigned forgot_before;
void dl_forget(const char *d, DWORD s, unsigned b) { forgotten << qMakePair(QByteArray(d), s); forgot_before = b; }
static QVector<unsigned> ends;                                  /* these jobs end just before they get another target: their files are written to the old one */
int dl_move(unsigned id, const WCHAR *p)
{
    dl_job &j = queue[int(id) - 1];
    if (ends.contains(id)) { j.state = DL_DONE; QString old = paths[int(id) - 1]; if (j.keep) { j.error = DL_E_DAMAGED; old.insert(old.size() - 4, "-damaged"); } QDir().mkpath(QFileInfo(old).path()); QFile f(old); f.open(QIODevice::WriteOnly); }
    if (j.state != DL_QUEUED && j.state != DL_ACTIVE) return 0;
    paths[int(id) - 1] = QString::fromWCharArray(p);
    return 1;
}
unsigned dl_add(const char *d, dl_clip c, const WCHAR *p, int first, int keep)
{
    dl_job j = {}; j.id = unsigned(queue.size()) + 1; strcpy(j.did, d); j.clip = c; j.first = first; j.keep = keep;
    queue << j; paths << QString::fromWCharArray(p); return j.id;
}

static dl_camera camera(const char *did, const wchar_t *name, bool connected = true)
{ dl_camera c = {}; strcpy(c.did, did); strcpy(c.model, "some.model"); wcscpy(c.name, name); c.connected = connected; return c; }
static void setClips(const char *did, const QVector<DWORD> &starts)
{
    lists[did].clear();
    for (DWORD s : starts) lists[did] << dl_clip{ s, 60 };
    for (dl_camera &c : cams) if (!strcmp(c.did, did)) c.clips = unsigned(starts.size());
}
static void finish(dl_state s, dl_error e = DL_OK) { for (dl_job &j : queue) if (j.state == DL_QUEUED) { j.state = s; j.error = e; } }
static void restart() { queue.clear(); paths.clear(); }    /* the app was closed and opened again */
static QDateTime at(DWORD t) { return QDateTime::fromSecsSinceEpoch(t); }

/* The same instant everywhere; the text depends on the time zone of this computer. At the end is the camera ID. */
static QString stamp(DWORD start, const char *did = nullptr)
{
    const QDateTime t = at(start); const int m = t.offsetFromUtc() / 60;
    return t.toString("yyyy-MM-dd/yyyy-MM-dd_HH-mm-ss") + QString::asprintf("%c%02d%02d-%s.mp4", m < 0 ? '-' : '+', qAbs(m) / 60, qAbs(m) % 60, did ? did : cams[0].did);
}
static void touch(const QString &path) { QDir().mkpath(QFileInfo(path).path()); QFile f(path); CHECK(f.open(QIODevice::WriteOnly)); }

static void names(const QString &dir)
{
    Library l;
    l.setFolder(dir);
    const dl_clip k = { DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 8, 9)).toSecsSinceEpoch()), 60 };
    CHECK(l.path(camera("101", L"Ye\x015Fil Kap\x0131"), k) == dir + QString::fromUtf8("/Ye\xC5\x9Fil Kap\xC4\xB1 [some.model 101]/") + stamp(k.start, "101"));
    /* one name for two cameras; an ID that ends like another; a foreign folder with the bare name */
    QDir().mkpath(dir + "/Door"); QDir().mkpath(dir + "/Door [some.model 1101]");
    CHECK(l.path(camera("1101", L"Door"), k).startsWith(dir + "/Door [some.model 1101]/"));
    CHECK(l.path(camera("102", L"Door"), k).startsWith(dir + "/Door [some.model 102]/"));
    CHECK(l.path(camera("103", L"DOOR"), k).startsWith(dir + "/DOOR [some.model 103]/"));
    { Library m; CHECK(m.path(camera("101", L"Other"), k).startsWith(dir + "/Other [some.model 101]/")); }   /* nothing saved yet */
    /* files are there: the folder stays, whether the camera or the folder was renamed */
    touch(l.path(camera("102", L"Door"), k));
    { Library m; CHECK(m.path(camera("102", L"Renamed"), k).startsWith(dir + "/Door [some.model 102]/")); }
    CHECK(QDir(dir).rename("Door [some.model 102]", "Mine [some.model 102]")); l.lookAgain(); CHECK(l.saved(camera("102", L"Door")).contains(k.start));
    CHECK(l.path(camera("102", L"Door"), k).startsWith(dir + "/Mine [some.model 102]/"));
    CHECK(l.path(camera("104", L"..\\..\\Windows/a:b"), k).startsWith(dir + "/.._.._Windows_a_b [some.model 104]/"));
    CHECK(l.path(camera("105", L"CON"), k).startsWith(dir + "/_CON [some.model 105]/"));
    CHECK(l.path(camera("..\\106", L"x"), k).startsWith(dir + "/x [some.model .._106]/"));
    CHECK(l.path(camera("107", L"  "), k).startsWith(dir + "/some.model [some.model 107]/"));
}

static void savedFiles(const QString &dir)
{
    Library l;
    const dl_camera c = camera("201", L"Saved"), other = camera("202", L"Saved");
    const dl_clip a = { 1790000000, 60 }, b = { 1790000060, 60 };
    touch(l.path(c, a)); touch(l.path(c, b) + ".part"); l.lookAgain();
    CHECK(l.saved(c) == QSet<DWORD>({ a.start }) && l.saved(other).isEmpty());
    /* written in another time zone: the same clip is known, and one with the same time of day is another clip */
    const QString day = dir + "/Saved [some.model 201]/x/";
    touch(day + at(1790003600).toOffsetFromUtc(-5 * 3600 - 1800).toString("yyyy-MM-dd_HH-mm-ss") + "-0530.mp4");
    touch(day + "holiday.mp4"); touch(day + "2026-12-05_07-08-09.mp4");
    l.lookAgain(); CHECK(l.saved(c) == QSet<DWORD>({ a.start, 1790003600u }));
    /* what is downloaded meanwhile is known without another look, and a deleted file is missed by the next one */
    l.add(c, b); l.refreshJobs(); touch(l.path(c, b)); finish(DL_DONE); l.refreshJobs(); CHECK(l.saved(c).size() == 3 && l.saved(c).contains(b.start));
    QFile::remove(l.path(c, b)); l.lookAgain(); CHECK(l.saved(c).size() == 2); l.refreshJobs(); CHECK(l.saved(c).size() == 2);
    restart();
}

static void queueing()
{
    Library l;
    const dl_camera c = camera("q1", L"Queue");
    const dl_clip k = { 1790000000, 60 };
    CHECK(l.add(c, k) && !l.add(c, k) && queue.size() == 1);
    CHECK(paths[0].endsWith(".mp4") && !paths[0].contains('/'));
    { const QString was = l.folder(); restart(); Library m; m.setFolder("C:/" + QString(200, 'd')); m.add(c, k); CHECK(paths[0].startsWith("\\\\?\\C:\\")); m.cancelAll(); restart(); m.setFolder(was); l.refreshJobs(); l.add(c, k); }     /* longer than Windows allows otherwise */
    { const QString was = l.folder(); restart(); Library m; m.setFolder("C:/" + QString(175, 'd')); m.add(c, k); const int n = paths[0].remove("\\\\?\\").size(); CHECK(n > 239 && n < 248 && queue.size() == 1); restart(); m.add(c, { k.start + 60, 60 }); CHECK(paths[0].startsWith("\\\\?\\C:\\")); m.cancelAll(); restart(); m.setFolder(was); l.refreshJobs(); l.add(c, k); }     /* with what is put at the end of the name it would be too long */
    finish(DL_FAILED, DL_E_NO_REPLY); l.refreshJobs();
    CHECK(l.add(c, k) && queue.size() == 2);               /* a failed one can be asked for again */
    CHECK(!l.inBatch(queue[0]) && l.inBatch(queue[1]));    /* ... and counts from there */
    l.refreshJobs(); CHECK(l.add(c, { 1790000060, 60 }) && l.inBatch(queue[1]) && l.inBatch(queue[2]));
    restart();
}

/* The folder is changed while a recording comes: it counts where its file really is. */
static void folderChanged(const QString &dir)
{
    const DWORD h = 1790000000; cams = { camera("m1", L"Move") }; const dl_camera c = cams[0]; const auto clip = [&](int i) { return dl_clip{ h + DWORD(i) * 60, 60 }; }; const auto in = [](const QString &p) { return QDir::fromNativeSeparators(p); };
    const QString one = dir + "/move1", two = dir + "/move2"; restart(); Library l; l.setFolder(one);
    for (int i = 0; i < 4; i++) l.add(c, clip(i)); l.addDamaged(c, clip(4)); queue[0].state = queue[1].state = queue[4].state = DL_ACTIVE; const QStringList before = paths.toList();
    ends = { 1, 5 }; l.setFolder(two); ends.clear();             /* the first and the damaged one end meanwhile, the second is still coming */
    CHECK(paths[0] == before[0] && paths[4] == before[4]); for (int i : { 1, 2, 3 }) CHECK(in(paths[i]).startsWith(two + "/"));
    for (int again = 0; again < 2; again++) { l.saved(c); l.refreshJobs(); CHECK(l.saved(c).isEmpty() && l.damaged(c).isEmpty() && !QFile::exists(l.path(c, clip(0))) && l.path(c, clip(0)).startsWith(two + "/")); }
    touch(in(paths[1])); queue[1].state = DL_DONE; l.refreshJobs(); CHECK(l.saved(c) == QSet<DWORD>{ clip(1).start } && l.path(c, clip(1)) == in(paths[1]) && QFile::exists(in(paths[1])));
    l.lookAgain(); CHECK(l.saved(c) == QSet<DWORD>{ clip(1).start });
    { Library m; m.setFolder(one); CHECK(m.saved(c) == QSet<DWORD>({ clip(0).start, clip(4).start }) && m.damaged(c) == QSet<DWORD>{ clip(4).start }); m.setFolder(two); }
    /* the folders of a camera are arranged in another way: the file that has just come is found in its place */
    ends = { 3 }; l.setOneFolder(true); ends.clear(); l.refreshJobs(); CHECK(in(paths[2]).contains("/" + stamp(clip(2).start)) && l.saved(c).contains(clip(2).start) && l.path(c, clip(2)) == in(paths[2]) && QFile::exists(l.path(c, clip(2))));
    CHECK(!in(paths[3]).contains("/" + stamp(clip(3).start)) && !l.saved(c).contains(clip(3).start)); l.setOneFolder(false); l.cancelAll(); restart();
}

static void keptQueue(const QString &dir)
{
    const dl_clip a = { 1790000000, 60 }, b = { 1790000060, 59 }, c = { 1790000120, 60 }, d = { 1790000180, 60 };
    const QString file = dir + "/config/XiaomiCameraViewerPatch/queue.txt";
    cams = { camera("k1", L"Kept"), camera("k2", L"Kept two") };
    {
        Library l; l.loadQueue(); CHECK(l.waitingForCamera() == 0 && l.resumeQueue() == 0);
        l.add(cams[0], a); l.add(cams[0], b); l.add(cams[0], c, true); l.add(cams[1], d);
        queue[0].state = DL_DONE; l.refreshJobs(); l.storeQueue(); CHECK(QFile::exists(file));
    }
    /* the app starts again; the second camera is not known yet, and one file was saved after the last look */
    restart(); cams = { camera("k1", L"Kept") };
    {
        Library l; l.loadQueue(); touch(l.path(cams[0], b)); l.lookAgain();
        CHECK(l.waitingForCamera() == 3 && l.resumeQueue() == 1 && queue.size() == 1 && l.waitingForCamera() == 1);
        CHECK(queue[0].clip.start == c.start && queue[0].clip.seconds == 60 && queue[0].first && !strcmp(queue[0].did, "k1") && l.inBatch(queue[0]));
        l.storeQueue();
    }
    { Library l; l.loadQueue(); QFile::copy(file, file + ".copy"); l.cancelAll(); CHECK(l.waitingForCamera() == 0 && !QFile::exists(file)); QFile::rename(file + ".copy", file); }
    restart(); cams << camera("k2", L"Kept two");
    {
        Library l; l.loadQueue(); CHECK(l.resumeQueue() == 2 && l.resumeQueue() == 0 && !queue[1].first && queue[1].clip.start == d.start);
        /* another folder: what waits goes there */
        finish(DL_DONE); queue[1].state = DL_QUEUED; const QString old = paths[0];
        l.setFolder(dir + "/elsewhere"); CHECK(paths[0] == old && paths[1].startsWith(QDir::toNativeSeparators(dir + "/elsewhere/Kept two [")));
        l.setFolder(dir);
        l.cancelAll(); CHECK(!QFile::exists(file) && queue[1].state == DL_CANCELLED);
    }
    restart(); QFile f(file); CHECK(f.open(QIODevice::WriteOnly)); f.write("k1 x 60 0\n\nk1 1790000000\nk1 1790000240 60 0\r\n" + QByteArray(100, '9') + " 1790000000 60 0\n"); f.close();
    { Library l; l.loadQueue(); CHECK(l.waitingForCamera() == 1 && l.resumeQueue() == 1 && queue[0].clip.start == 1790000240); l.cancelAll(); }
    restart();
}

static void automatic()
{
    Library l;
    const DWORD now = DWORD(QDateTime::currentSecsSinceEpoch());
    cams = { camera("a1", L"One"), camera("a2", L"Two") };
    setClips("a1", { now - 1000, now - 900 }); setClips("a2", { now - 1000 });
    CHECK(l.autoStep(at(now)) == 0);                       /* off to begin with */
    l.setAuto(AutoAlways, QTime(3, 0), false);
    CHECK(l.autoStep(at(now)) == 0);                       /* nothing that was there before */
    l.setAutoCamera("a2", false);
    setClips("a1", { now - 1000, now - 900, now + 10, now + 70 }); setClips("a2", { now - 1000, now + 10 });
    CHECK(l.autoStep(at(now + 189)) == 0);                 /* 60 s long, 120 s to settle */
    CHECK(l.autoStep(at(now + 190)) == 1 && queue[0].clip.start == now + 10 && queue[0].first && !strcmp(queue[0].did, "a1"));
    CHECK(l.autoStep(at(now + 191)) == 0);                 /* not twice */
    finish(DL_DONE); CHECK(l.autoStep(at(now + 250)) == 1 && queue[1].clip.start == now + 70);
    restart();                                             /* closed before the second one was there */
    CHECK(l.autoStep(at(now + 260)) == 1 && queue[0].clip.start == now + 70);
    forgotten.clear(); finish(DL_FAILED, DL_E_INCOMPLETE); CHECK(l.autoStep(at(now + 270)) == 0);
    CHECK(forgotten.size() == 1 && forgotten[0] == qMakePair(QByteArray("a1"), DWORD(now + 10)) && forgot_before == queue[0].id);   /* of a2 nothing is known */
    CHECK(l.autoStep(at(now + 2069)) == 0 && l.autoStep(at(now + 2070)) == 1 && queue.last().clip.start == now + 70 && l.autoStep(at(now + 2080)) == 0);   /* tried again after half an hour */
    restart(); CHECK(l.autoStep(at(now + 280)) == 1);      /* tried again after a restart */
    finish(DL_FAILED, DL_E_DAMAGED); l.autoStep(at(now + 290));
    restart(); CHECK(l.autoStep(at(now + 300)) == 0);      /* but not if the camera does not have it */

    l.setAuto(AutoAlways, QTime(3, 0), true);              /* now the older ones too */
    CHECK(l.autoStep(at(now + 300)) == 4);
    for (const dl_job &j : queue) CHECK(!!j.first == (j.clip.start >= now));   /* only the new ones go first */
    restart(); l.setAuto(AutoOff, QTime(3, 0), true); CHECK(l.autoStep(at(now + 300)) == 0);
}

static void daily()
{
    Library l;
    const QDate d = QDate::currentDate();
    const QDateTime t0(d, QTime(12, 0));
    const DWORD s = DWORD(t0.toSecsSinceEpoch());
    cams = { camera("d1", L"Daily", false) };
    setClips("d1", { s - 5000, s - 4000 });
    l.setAuto(AutoDaily, QTime(12, 30), true);
    CHECK(l.autoStep(t0) == 0);                            /* too early */
    CHECK(!l.autoDue("d1", t0.addSecs(1800))); l.setAutoOpen(true);
    CHECK(!l.autoDue("d1", t0) && l.autoDue("d1", t0.addSecs(1800)));
    CHECK(l.autoStep(t0.addSecs(1800)) == 0);              /* not connected yet: waits */
    cams[0].connected = 1;
    CHECK(l.autoStep(t0.addSecs(1800)) == 0);              /* the list is still that of the last connection */
    cams[0].listed = 1;
    CHECK(l.autoStep(t0.addSecs(3600)) == 2 && !l.autoDue("d1", t0.addSecs(3600)) && l.autoDue("d1", t0.addDays(1).addSecs(1800)));
    finish(DL_DONE); setClips("d1", { s - 5000, s - 4000, s + 3700 });
    CHECK(l.autoStep(t0.addSecs(7200)) == 0);              /* once a day */
    CHECK(l.autoStep(t0.addDays(1)) == 0);
    CHECK(l.autoStep(t0.addDays(1).addSecs(1800)) == 1 && queue.last().clip.start == s + 3700);
}

static const DWORD now = 1790000000;

static void previews(const QString &dir)
{
    Library l;
    l.setFolder(dir + "/previews"); restart();
    cams = { camera("p1", L"Pre") }; setClips("p1", { now, now + 60, now + 120 });
    const dl_camera c = cams[0]; const dl_clip a = { now, 60 }, b = { now + 60, 60 };
    CHECK(l.previewFile(c, a).isEmpty() && !l.previewJob().id);
    l.preview(c, a); l.preview(c, a);
    CHECK(queue.size() == 1 && queue[0].first == 2 && l.previewJob().id == 1 && paths[0].startsWith(QDir::toNativeSeparators(dir + "/temp/")));
    l.refreshJobs(); CHECK(l.jobs().isEmpty());                 /* not a download */
    l.preview(c, b); CHECK(queue.size() == 2 && queue[0].state == DL_CANCELLED && l.previewJob().clip.start == b.start);
    { QFile f(paths[1]); f.open(QIODevice::WriteOnly); f.write("video"); }
    finish(DL_DONE); l.refreshJobs(); CHECK(l.previewJob().state == DL_DONE && l.jobs().isEmpty() && !l.saved(c).contains(b.start));
    CHECK(QDir::toNativeSeparators(l.previewFile(c, b)) == paths[1]);
    /* a download takes the file that is there; the other one is asked for */
    { dl_camera c2 = c; setClips("p1", { now, now + 120 }); c2.clips = 2; c2.list = 1;
      CHECK(l.recordingCount(c2) == 2);
      CHECK(!l.add(c2, b) && queue.size() == 2 && l.saved(c2).contains(b.start) && l.previewFile(c2, b) == l.path(c2, b));
      QSet<DWORD> u; CHECK(l.recordingCount(c2) == 3 && l.recordings(c2, &u).size() == 3);
      setClips("p1", { now, now + 60, now + 120 }); }
    { QFile f(l.path(c, b)); CHECK(f.open(QIODevice::ReadOnly) && f.readAll() == "video"); }
    CHECK(l.add(c, a) && queue.size() == 3);
    /* cancelled: nothing is left of it, and it can be asked for again */
    l.preview(c, { now + 120, 60 }); l.cancelPreview(); CHECK(queue.last().state == DL_CANCELLED && !l.previewJob().id && l.jobs().size() == 1);
    l.preview(c, { now + 120, 60 }); CHECK(queue.size() == 5 && queue.last().state == DL_QUEUED && l.previewJob().id == 5); l.cancelPreview();
    /* they are kept, but not without end: the oldest goes first */
    { const auto name = [&](int i) { return QFileInfo(paths[1]).path() + QString("/p1 %1.mp4").arg(i); };
      for (int i = 1; i <= 3; i++) { QFile f(name(i)); f.open(QIODevice::WriteOnly); f.write(QByteArray(1000, 'x')); f.setFileTime(QDateTime::currentDateTime().addSecs(-1000 * i), QFileDevice::FileModificationTime); }
      const qint64 was = Library::previewLimit; Library::previewLimit = 2100; l.preview(c, { now + 120, 60 }); Library::previewLimit = was; l.cancelPreview();
      CHECK(QFile::exists(name(1)) && QFile::exists(name(2)) && !QFile::exists(name(3)) && QFile::exists(paths[1])); }
    /* the name cannot be foreseen. What a crash left is removed, but nothing behind a link, or in a folder of another name */
    const QString own = QFileInfo(paths[1]).path(), base = dir + "/temp/XiaomiCameraViewerPatch-", left = base + QString(32, '1'), link = base + QString(32, '2'), other = base + "mine", target = dir + "/linked";
    CHECK(QFileInfo(own).fileName().size() == 24 + 32);
    for (const QString &f : { left + "/a.mp4", left + "/b.mp4.part", other + "/c.mp4", target + "/d.mp4" }) touch(f);
    CHECK(!system(qPrintable("mklink /J \"" + QDir::toNativeSeparators(link) + "\" \"" + QDir::toNativeSeparators(target) + "\" >nul")));
    Library::clearPreviews(); CHECK(!QFile::exists(paths[1]) && !QFile::exists(own) && !QFile::exists(left) && QFile::exists(other + "/c.mp4") && QFile::exists(target + "/d.mp4") && QFile::exists(l.path(c, b)));
    CHECK(QDir().rmdir(link));
}

static void choices(const QString &dir)
{
    Library l;
    l.setFolder(dir + "/choices"); restart(); QFile::remove(dir + "/config/XiaomiCameraViewerPatch/queue.txt");
    cams = { camera("q1", L"One"), camera("q2", L"Two", false) };
    QVector<dl_clip> k; for (DWORD i = 0; i < 4; i++) k << dl_clip{ now + i * 60, 60 };
    const auto states = [] { QString s; for (const dl_job &j : queue) s += QString::number(j.state); return s; };
    const QDateTime t = at(now);
    CHECK(!l.working(t));
    for (int i = 0; i < 3; i++) l.add(cams[0], k[i]);
    l.add(cams[1], k[3]);
    l.cancel({ ClipKey("q1", k[1].start), ClipKey("q2", k[0].start) }); CHECK(states() == "0400");
    CHECK(l.working(t));
    /* the connection is lost: opened again soon, but the computer does not wait for ever */
    cams[0].connected = 0; CHECK(l.working(t.addSecs(599)) && !l.working(t.addSecs(601))); cams[0].connected = 1;
    CHECK(l.working(t.addSecs(700))); paused = 1; CHECK(!l.working(t.addSecs(701))); paused = 0;
    l.cancelCamera("q1"); CHECK(states() == "4440" && l.working(t.addSecs(1299)) && !l.working(t.addSecs(1300)));  /* the other camera is not connected */
    /* only what failed, once, in its order */
    l.cancelAll(); restart(); l.refreshJobs();
    for (int i = 0; i < 4; i++) l.add(cams[i == 3], k[i], i == 2);
    queue[0].state = DL_FAILED; queue[1].state = DL_DONE; queue[2].state = DL_FAILED; queue[3].state = DL_FAILED;
    CHECK(l.retryFailed() == QSet<QByteArray>({ "q1", "q2" }) && queue.size() == 7 && queue[4].clip.start == k[0].start && queue[5].clip.start == k[2].start && queue[5].first == 1 && !strcmp(queue[6].did, "q2"));
    CHECK(l.retryFailed().isEmpty() && queue.size() == 7);
    /* also what still waits for its camera from the last time */
    l.cancelAll(); { QFile f(dir + "/config/XiaomiCameraViewerPatch/queue.txt"); CHECK(f.open(QIODevice::WriteOnly)); f.write("z1 100 60 0\nz1 200 60 0\nz2 100 60 0\n"); }
    l.loadQueue(); l.cancel({ ClipKey("z1", 100) }); CHECK(l.waitingForCamera() == 2); l.cancelCamera("z1"); CHECK(l.waitingForCamera() == 1); l.cancelAll();
    /* what was cancelled or deleted does not come back on its own, also after a restart; the rest does */
    {
        restart(); setClips("q1", { now, now + 60, now + 120, now + 180 }); cams[1].connected = 1; cams[1].clips = 0;
        for (const dl_camera &c : cams) CHECK(c.connected);
        l.setAuto(AutoOff, QTime(3, 0), true); l.leaveOut({ ClipKey("q1", now) });      /* nothing is automatic: not kept */
        l.setAuto(AutoAlways, QTime(3, 0), true);
        const QDateTime later = at(now + 1000);
        CHECK(l.autoStep(later) == 4); l.cancel({ ClipKey("q1", now + 60) }); l.leaveOut({ ClipKey("q1", now + 180) });
        restart(); { Library m; m.setFolder(dir + "/choices"); CHECK(m.autoStep(later) == 2 && queue[0].clip.start == now && queue[1].clip.start == now + 120);
            finish(DL_DONE); CHECK(m.autoStep(later) == 0); m.refreshJobs(); }
        restart(); setClips("q1", { now, now + 60, now + 120, now + 180, now + 240 });
        { Library m; m.setFolder(dir + "/choices"); CHECK(m.autoStep(later) == 1 && queue[0].clip.start == now + 240); m.cancelAll(); }
        restart(); { Library m; m.setFolder(dir + "/choices"); CHECK(m.autoStep(later) == 0 && !settings().contains("auto_left/q1")); }
        l.setAuto(AutoOff, QTime(3, 0), false);
    }
    CHECK(!l.keepAwake()); l.setKeepAwake(true); CHECK(l.keepAwake());
}

/* ---- joined videos ---- */

static void put(const QString &path, int clip, int height = 1080) { QDir().mkpath(QFileInfo(path).path()); QFile f(path); CHECK(f.open(QIODevice::WriteOnly)); Kind k; k.height = height; f.write(plainMp4(clip, k)); }
static void arrive(int height = 1080) { for (dl_job &j : queue) if (j.state == DL_QUEUED) { put(paths[int(j.id) - 1], int(j.clip.start / 60 % 100), height); j.state = DL_DONE; } }
static QElapsedTimer started() { QElapsedTimer t; t.start(); return t; }
/* The milliseconds that this thread has worked: unlike the time of the clock they do not depend on what else runs. */
static qint64 worked() { FILETIME c, e, k, u; GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u); return (((qint64(k.dwHighDateTime) << 32) | k.dwLowDateTime) + ((qint64(u.dwHighDateTime) << 32) | u.dwLowDateTime)) / 10000; }
static bool step(Library &l, const QDateTime &t)                 /* until nothing is written any more */
{
    QElapsedTimer passed; passed.start();                       /* a video is written through to the disk, which can take long on a busy computer */
    for (int quiet = 0; quiet < 3 && passed.elapsed() < 60000; ) { l.joinStep(t); if (l.joinState().percent < 0) quiet++; else { quiet = 0; QThread::msleep(5); } }
    return l.joinState().percent < 0;
}
static QStringList videos(const QString &dir)                   /* below the camera's folder */
{
    QStringList v; const QString root = dir + '/' + QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).value(0);
    QDirIterator i(root, { "*.mp4", "*.part" }, QDir::Files, QDirIterator::Subdirectories); while (i.hasNext()) v << i.next().mid(root.size() + 1);
    v.sort(); return v;
}
static const std::atomic<bool> go_on{ false };
static int pictures(const QString &file) { Mp4File f; return f.open(file, go_on) ? f.tracks[0].samples.size() : -1; }
static QString whole(DWORD from, DWORD to) { return stamp(from).section('/', 1).section('-', 0, -2) + " - " + stamp(to).section('/', 1); }

static void joins(const QString &dir)
{
    const QString d = dir + "/joins", states = dir + "/config/XiaomiCameraViewerPatch/joins.txt";
    const DWORD h = DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 0)).toSecsSinceEpoch());
    const QDateTime t = at(h + 86400);
    const auto clip = [&](int minute) { return dl_clip{ h + DWORD(minute) * 60, 60 }; };
    restart(); cams = { camera("j1", L"Join") }; const dl_camera c = cams[0];
    Library l; l.setFolder(d);
    CHECK(l.joinChoice(false).period == JoinNone && l.joinChoice(true).period == JoinNone);
    l.setJoinChoice(false, { JoinMinutes, 90 }); CHECK(l.joinChoice(false) == (JoinChoice{ JoinMinutes, 90 }) && l.joinChoice(true).period == JoinNone);

    /* two hours, given in any order; one clip was downloaded for itself before, and one is alone in its hour */
    put(l.path(c, clip(1)), 1); l.lookAgain();
    CHECK(l.join(c, { clip(125), clip(62), clip(61), clip(2), clip(1), clip(0) }, { JoinHour, 0 }) == 5 && queue.size() == 5 && queue[0].clip.start == h && queue[4].clip.start == h + 125 * 60);
    CHECK(l.joinState().waiting == 2 && l.inJoin(ClipKey("j1", h)) && !l.inJoin(ClipKey("j1", h + 125 * 60)));
    CHECK(l.join(c, { clip(0), clip(1) }, { JoinDay, 0 }) == 0 && l.joinState().waiting == 2);     /* not twice */
    CHECK(step(l, t) && l.joinState().waiting == 2 && videos(d).size() == 1);  /* nothing is complete */
    queue[1].state = DL_ACTIVE; arrive(); CHECK(step(l, t));
    const QString second = whole(h + 61 * 60, h + 63 * 60), first = whole(h, h + 180);
    CHECK(l.joinState().waiting == 1 && videos(d).contains(second) && !videos(d).contains(first) && !videos(d).contains(stamp(h + 61 * 60)));
    CHECK(l.saved(c).contains(h + 61 * 60) && l.joined(c) == QSet<DWORD>({ h + 61 * 60, h + 62 * 60 }));
    queue[1].state = DL_QUEUED; arrive(); CHECK(step(l, t) && l.joinState().waiting == 0 && !l.joinState().error);
    CHECK(videos(d) == QStringList({ first, second, stamp(h + 60), stamp(h + 125 * 60) }) || videos(d).toSet() == QSet<QString>({ first, second, stamp(h + 60), stamp(h + 125 * 60) }));
    { Mp4File f; CHECK(f.open(l.joinedFile(c, h), go_on) && f.tracks[0].samples.size() == 120); const Mp4Sample &s = f.tracks[0].samples[40]; CHECK(f.data.mid(int(s.offset), int(s.size)) == one('V', 1, 0)); }
    CHECK(l.joined(c).size() == 4 && !l.joined(c).contains(h + 60) && l.joinedFile(c, h + 60).endsWith(first) && l.joinedFile(c, h + 125 * 60).isEmpty());
    /* known after a restart; missed when the video is deleted; the clips are not joined again */
    { Library m; CHECK(m.saved(c).size() == 6 && m.joined(c).size() == 4 && m.join(c, { clip(0), clip(2) }, { JoinDay, 0 }) == 0 && m.joinState().waiting == 0); }
    CHECK(QFile::remove(l.joinedFile(c, h + 61 * 60))); l.lookAgain(); CHECK(l.saved(c) == QSet<DWORD>({ h, h + 60, h + 120, h + 125 * 60 }));

    /* the app is closed while clips are missing: goes on the next time, also with those that were lost from the queue */
    restart(); l.join(c, { clip(61), clip(62), clip(63) }, { JoinAll, 0 }); queue[1].state = DL_FAILED; queue[1].error = DL_E_NO_REPLY; arrive(); l.refreshJobs(); l.storeQueue(); CHECK(QFile::exists(states));
    restart();
    { Library m; m.loadQueue(); CHECK(m.joinState().waiting == 1); m.joinStep(t); CHECK(queue.size() == 1 && queue[0].clip.start == h + 62 * 60); arrive(); CHECK(step(m, t) && m.joinState().waiting == 0 && videos(d).contains(whole(h + 61 * 60, h + 64 * 60)) && !videos(d).contains(stamp(h + 62 * 60))); m.storeQueue(); CHECK(!QFile::exists(states)); }

    /* one that does not come: tried again some times, then the others go without it; one that the camera has no more: at once */
    l.lookAgain(); restart(); l.join(c, { clip(180), clip(181), clip(182), clip(183) }, { JoinDay, 0 });
    queue[1].state = queue[2].state = DL_FAILED; queue[1].error = DL_E_REFUSED; queue[2].error = DL_E_INCOMPLETE; arrive();
    QDateTime later = t; int tries = 0;
    for (int i = 0; i < 30 && l.joinState().waiting; i++) { step(l, later); for (dl_job &j : queue) if (j.state == DL_QUEUED) { tries++; j.state = DL_FAILED; j.error = DL_E_INCOMPLETE; } if (!i) CHECK(!tries); later = later.addSecs(100); }
    CHECK(tries == 3 && l.joinState().waiting == 0 && videos(d).contains(whole(h + 180 * 60, h + 184 * 60)) && l.joined(c).contains(h + 183 * 60) && !l.saved(c).contains(h + 181 * 60));

    /* another picture size starts another video; what is not a video stays */
    restart(); QVector<dl_clip> many; for (int i = 240; i < 246; i++) many << clip(i);
    l.join(c, many, { JoinDay, 0 }); for (int i = 0; i < 3; i++) { put(paths[i], i); queue[i].state = DL_DONE; } arrive(720);
    touch(paths[4]); l.refreshJobs(); CHECK(step(l, t));
    CHECK(videos(d).contains(whole(h + 240 * 60, h + 243 * 60)) && videos(d).contains(whole(h + 243 * 60, h + 246 * 60)) && videos(d).contains(stamp(h + 244 * 60)) && !videos(d).contains(stamp(h + 245 * 60)) && l.joinState().waiting == 0);
    CHECK(pictures(l.joinedFile(c, h + 240 * 60)) == 120 && pictures(l.joinedFile(c, h + 243 * 60)) == 80);

    /* cancelled: what is here stays as it is */
    restart(); l.join(c, { clip(300), clip(301), clip(302) }, { JoinDay, 0 }); queue[2].state = DL_ACTIVE; arrive(); l.refreshJobs(); queue[2].state = DL_QUEUED;
    l.cancel({ ClipKey("j1", h + 302 * 60) }); CHECK(!l.inJoin(ClipKey("j1", h + 302 * 60)) && l.joinState().waiting == 1);
    l.cancelAll(); CHECK(l.joinState().waiting == 0 && step(l, t) && videos(d).contains(stamp(h + 300 * 60)));
    /* also while it is written; nothing half remains */
    l.join(c, { clip(300), clip(301) }, { JoinDay, 0 }); CHECK(queue.size() == 3 && l.joinState().waiting == 1); l.joinStep(t); CHECK(l.joinState().percent >= 0 && l.joinState().last == h + 302 * 60); l.cancelCamera("j1");
    CHECK(l.joinState().percent < 0 && l.joinState().waiting == 0 && videos(d).filter(".part").isEmpty() && videos(d).contains(stamp(h + 301 * 60)));

    /* a file that is open cannot be removed yet: later */
    l.setFolder(dir + "/joins2"); restart(); l.join(c, { clip(0), clip(1) }, { JoinHour, 0 }); arrive();
    { QFile f(QDir::fromNativeSeparators(paths[1])); CHECK(f.open(QIODevice::ReadOnly)); step(l, t); CHECK(l.joinState().waiting == 1 && videos(dir + "/joins2").size() == 2); }
    step(l, t); CHECK(l.joinState().waiting == 0 && videos(dir + "/joins2") == QStringList(whole(h, h + 120)));
    CHECK(QDir(dir + "/joins2/Join [some.model j1]").entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());   /* no empty day is left */
    /* another folder: what is complete stays separate, the rest goes on there */
    restart(); l.join(c, { clip(10), clip(11), clip(12), clip(13) }, { JoinHour, 0 }); queue[2].state = queue[3].state = DL_ACTIVE; arrive(); l.refreshJobs(); queue[2].state = queue[3].state = DL_QUEUED;
    l.setFolder(dir + "/joins3"); arrive(); step(l, t); CHECK(videos(dir + "/joins3") == QStringList(whole(h + 12 * 60, h + 14 * 60)) && videos(dir + "/joins2").contains(stamp(h + 10 * 60)));
    /* the same after a restart, when there are no jobs any more */
    restart(); l.join(c, { clip(70), clip(71), clip(72), clip(73) }, { JoinHour, 0 }); queue[2].state = queue[3].state = DL_ACTIVE; arrive(); l.refreshJobs(); step(l, t); restart();
    l.setFolder(dir + "/joins2"); l.joinStep(t); CHECK(queue.size() == 2 && queue[0].clip.start == h + 72 * 60); l.cancelAll(); l.setFolder(dir + "/joins3");
    /* one is taken away while it is written: starts again without it */
    restart(); l.join(c, { clip(80), clip(81), clip(82) }, { JoinHour, 0 }); arrive(); l.refreshJobs(); l.joinStep(t); CHECK(l.joinState().percent >= 0);
    l.dropFromJoins({ ClipKey("j1", h + 80 * 60) }); CHECK(l.joinState().percent < 0 && l.joinState().waiting == 1 && step(l, t) && videos(dir + "/joins3").contains(whole(h + 81 * 60, h + 83 * 60)) && l.saved(c).contains(h + 80 * 60) && !l.joined(c).contains(h + 80 * 60));
    /* a list that says something else than the names of videos here */
    { QFile f(dir + "/joins3/Join [some.model j1]/joined.txt"); CHECK(f.open(QIODevice::Append)); f.write("\n../../joins2|1 2\n|3\nmissing.mp4|4 5\nx"); }
    l.lookAgain(); CHECK(l.saved(c).size() == 7);
    /* others can write to the folder: a double click must not start a program, or open a folder */
    { const QString top = dir + "/joins3/Join [some.model j1]"; touch(top + "/run.cmd"); QDir().mkpath(top + "/sub.mp4"); QFile f(top + "/joined.txt"); CHECK(f.open(QIODevice::Append)); f.write("\nrun.cmd|11\n..|12\nsub.mp4|13\njoined.txt|14\n"); }
    l.lookAgain(); CHECK(l.saved(c).size() == 7 && l.joinedFile(c, 11).isEmpty() && l.joinedFile(c, 13).isEmpty());
    /* the list says that clips are in a video, but that is damaged, or far too small: the clips are the only copy */
    for (const QByteArray &video : { QByteArray(100000, 'x'), box("ftyp", "mp42") + box("moov", "") }) {
        restart(); l.setFolder(dir + "/joins4"); l.join(c, { clip(0), clip(1) }, { JoinHour, 0 }); arrive(); l.refreshJobs();
        const QString top = dir + "/joins4/Join [some.model j1]"; { QFile v(top + "/v.mp4"), f(top + "/joined.txt"); CHECK(v.open(QIODevice::WriteOnly) && f.open(QIODevice::WriteOnly)); v.write(video); f.write("v.mp4|" + QByteArray::number(uint(h)) + ' ' + QByteArray::number(uint(h + 60)) + '\n'); }
        l.lookAgain(); step(l, t); CHECK(l.joinState().waiting == 0 && videos(dir + "/joins4").contains(stamp(h)) && videos(dir + "/joins4").contains(stamp(h + 60)));
        CHECK(QDir(dir + "/joins4").removeRecursively());
    }
    /* names that look like places in a text */
    for (const wchar_t *n : { L"A %1", L"B %2" }) {
        cams = { camera("j1", n) }; restart(); l.setFolder(dir + "/joins5 " + QString::fromWCharArray(n).left(1)); l.join(cams[0], { clip(0), clip(1) }, { JoinHour, 0 }); arrive();
        CHECK(step(l, t) && !l.joinState().error && l.joined(cams[0]).size() == 2);
    }
    cams = { c };
    restart();
}

/* Saved although the camera has only a part of it. The files are good ones here, so nothing but the name keeps them out of a joined video. */
static void damagedOnes(const QString &dir)
{
    const DWORD h = DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 0)).toSecsSinceEpoch()); const QDateTime t = at(h + 86400); const char id[] = "f123456789";
    const auto clip = [&](int minute) { return dl_clip{ h + DWORD(minute) * 60, 60 }; };
    const auto key = [&](int minute) { return ClipKey(id, h + DWORD(minute) * 60); };
    const auto marked = [](const QString &path) { return path.left(path.size() - 4) + "-damaged.mp4"; };
    const auto damage = [&](dl_job &j) { put(marked(QDir::fromNativeSeparators(paths[int(j.id) - 1])), int(j.clip.start / 60 % 100)); j.state = DL_DONE; j.error = DL_E_DAMAGED; };
    const JoinChoice all = { JoinAll, 0 }; const QString queue_file = dir + "/config/XiaomiCameraViewerPatch/queue.txt";
    restart(); cams = { camera(id, L"Cut") }; const dl_camera c = cams[0];
    for (const bool one_folder : { false, true }) {
        restart(); const QString d = dir + (one_folder ? "/damaged-one" : "/damaged-days"), top = d + "/Cut [some.model f123456789]/", name = one_folder ? stamp(h + 60).section('/', 1) : stamp(h + 60);
        Library l; l.setFolder(d); l.setOneFolder(one_folder);
        /* it fails, and comes again for the user: in the same place, with another name */
        CHECK(l.add(c, clip(1)) && !queue[0].keep); finish(DL_FAILED, DL_E_DAMAGED); l.refreshJobs(); CHECK(l.addDamaged(c, clip(1)) && !l.addDamaged(c, clip(1)) && queue.size() == 2 && queue[1].keep == 1 && !queue[1].first && paths[1] == paths[0]);
        CHECK(!l.saved(c).contains(h + 60) && l.damaged(c).isEmpty()); damage(queue[1]); l.refreshJobs();
        CHECK(l.saved(c) == QSet<DWORD>({ h + 60 }) && l.damaged(c) == QSet<DWORD>({ h + 60 }) && l.path(c, clip(1)) == top + marked(name) && l.previewFile(c, clip(1)) == top + marked(name));
        /* it is not in the summary, and does not go into a joined video */
        for (int i : { 0, 2, 3 }) l.add(c, clip(i)); arrive(); l.refreshJobs(); CHECK(l.saved(c).size() == 4 && l.damaged(c).size() == 1);
        const QVector<dl_clip> four = { clip(0), clip(1), clip(2), clip(3) }; const JoinPlan p = l.planned(c, four, all); CHECK(p.videos == 1 && p.clips == 3 && p.alone == 0 && p.seconds == 180 && l.planned(c, { clip(1) }, all).alone == 0);
        const int asked = queue.size(); CHECK(l.exportJoined(c, { clip(0), clip(1), clip(2) }, all, d + "/out.mp4", false)); for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.joinState().exports); ) { l.joinStep(t); QThread::msleep(2); }
        CHECK(pictures(d + "/out.mp4") == 80 && l.exportState().videos == 1 && l.exportState().alone == 0); CHECK(l.exportJoined(c, { clip(0), clip(1) }, all, d + "/none.mp4", false) && !l.joinState().exports && l.exportState().alone == 1); QFile::remove(d + "/out.mp4");
        CHECK(l.join(c, four, all) == 0 && queue.size() == asked && l.inJoin(key(0)) && !l.inJoin(key(1))); CHECK(step(l, t) && l.joinedFile(c, h) == l.joinedFile(c, h + 120) && l.joinedFile(c, h) == l.joinedFile(c, h + 180) && l.joinedFile(c, h + 60).isEmpty() && pictures(l.joinedFile(c, h)) == 120 && pictures(l.path(c, clip(1))) == 40 && l.damaged(c).size() == 1);
        /* known after another look, and to another library, also when the camera has lost it since; not a name that is only alike */
        put(top + marked(stamp(h + 600, "other")), 1); put(top + stamp(h + 660).replace(".mp4", "-damaged2.mp4"), 1); put(top + stamp(h + 720).replace(".mp4", "-Damaged.mp4"), 1); l.lookAgain(); setClips(id, { h });
        for (int again = 0; again < 2; again++) { Library m, &x = again ? m : l; QSet<DWORD> unlisted; CHECK(x.saved(c).size() == 4 && x.damaged(c) == QSet<DWORD>({ h + 60 }) && x.path(c, clip(1)) == top + marked(name)); x.recordings(c, &unlisted); CHECK(unlisted.contains(h + 60)); }
        CHECK(l.notHere(c, Card{ d, { CardClip{ h + 60, 100, d, 0, 0 }, CardClip{ h + 240, 100, d, 0, 0 } }, 0 }).size() == 1);
        /* a whole one counts more: beside it, or in a joined video */
        put(top + name, 1); l.lookAgain(); CHECK(l.damaged(c).isEmpty() && l.path(c, clip(1)) == top + name && l.planned(c, { clip(1), clip(9) }, all).clips == 2); QFile::remove(top + name); l.lookAgain(); CHECK(l.damaged(c).size() == 1);
        { QFile f(top + "joined.txt"); CHECK(f.open(QIODevice::ReadWrite)); const QByteArray was = f.readAll(); QByteArray more = was; more.replace(QByteArray::number(uint(h)) + ' ', QByteArray::number(uint(h)) + ' ' + QByteArray::number(uint(h + 60)) + ' '); f.seek(0); f.write(more); f.flush(); l.lookAgain(); CHECK(l.damaged(c).isEmpty() && l.joined(c).contains(h + 60)); f.resize(0); f.seek(0); f.write(was); }
        l.lookAgain(); CHECK(QFile::remove(l.path(c, clip(1)))); l.lookAgain(); CHECK(l.saved(c).size() == 3 && l.damaged(c).isEmpty() && l.path(c, clip(1)) == top + name);     /* deleted */
        /* the camera sends all of it this time: a recording like any other */
        restart(); l.addDamaged(c, clip(5)); arrive(); l.refreshJobs(); CHECK(l.saved(c).contains(h + 300) && l.damaged(c).isEmpty() && l.path(c, clip(5)).endsWith("-f123456789.mp4"));
        l.setOneFolder(false);
    }
    /* what waits to be joined: the others go without it, whether it is taken out at once or found as a file later. That file stays */
    { restart(); const QString d = dir + "/damaged-joins"; Library l; l.setFolder(d); l.join(c, { clip(0), clip(1), clip(2) }, all); queue[1].state = DL_FAILED; queue[1].error = DL_E_DAMAGED; l.refreshJobs(); CHECK(l.inJoin(key(1)) && l.addDamaged(c, clip(1)) && !l.inJoin(key(1)) && l.inJoin(key(2)));
      queue[3].state = DL_ACTIVE; arrive(); CHECK(step(l, t) && l.joinState().waiting == 0 && pictures(l.joinedFile(c, h)) == 80); damage(queue[3]); l.refreshJobs(); CHECK(step(l, t) && l.damaged(c).size() == 1);
      restart(); l.join(c, { clip(10), clip(11), clip(12) }, all); put(marked(QDir::fromNativeSeparators(paths[1])), 11); queue[1].state = DL_CANCELLED; arrive(); l.lookAgain(); CHECK(step(l, t) && l.joinState().waiting == 0 && pictures(l.joinedFile(c, h + 600)) == 80 && QFile::exists(l.path(c, clip(11))) && l.damaged(c).size() == 2); }
    /* the longer name counts in a folder of FAT, at once and after another look */
    { restart(); const auto real = Library::fileSystem; const int many = Library::folderEntries; Library::folderEntries = 16; Library::fileSystem = [](const QString &) { return QString("FAT32"); };
      Library l; l.setFolder(dir + "/damaged-fat"); l.setOneFolder(true); l.lookAgain(); l.addDamaged(c, clip(0)); l.add(c, clip(1)); l.add(c, clip(2)); CHECK(l.path(c, clip(3)).contains("]/1/")); damage(queue[0]); arrive(); l.refreshJobs(); for (int again = 0; again < 2; again++, l.lookAgain()) { CHECK(l.path(c, clip(3)).contains("]/2/") && l.path(c, clip(0)).contains("]/1/")); Library::folderEntries = 17; CHECK(l.path(c, clip(3)).contains("]/1/")); Library::folderEntries = 16; }
      Library::fileSystem = real; Library::folderEntries = many; l.setOneFolder(false); }
    /* the queue keeps it for the next time, also while its camera is not known; the lines of the others are as they always were */
    { restart(); cams << camera("f2", L"Yard"); Library l; l.setFolder(dir + "/damaged-queue"); l.add(c, clip(0), true); l.addDamaged(c, clip(1)); l.addDamaged(cams[1], clip(2)); l.add(c, clip(3)); l.storeQueue(); QFile f(queue_file); CHECK(f.open(QIODevice::ReadOnly));
      const QByteArray a = QByteArray(id) + ' ' + QByteArray::number(uint(h)) + " 60 1\n", b = QByteArray(id) + ' ' + QByteArray::number(uint(h + 60)) + " 60 0 1\n", away = "f2 " + QByteArray::number(uint(h + 120)) + " 60 0 1\n", last = QByteArray(id) + ' ' + QByteArray::number(uint(h + 180)) + " 60 0\n"; CHECK(f.readAll() == a + b + away + last); }
    { restart(); cams = { c }; Library l; l.loadQueue(); CHECK(l.resumeQueue() == 3 && l.waitingForCamera() == 1 && queue[0].first && !queue[0].keep && queue[1].clip.start == h + 60 && queue[1].keep == 1 && !queue[1].first && !queue[2].keep); queue[0].state = DL_DONE; l.refreshJobs(); l.storeQueue(); }
    { restart(); cams << camera("f2", L"Yard"); Library l; l.loadQueue(); CHECK(l.resumeQueue() == 3 && queue[0].keep == 1 && !queue[1].keep && !strcmp(queue[2].did, "f2") && queue[2].keep == 1);
      l.setFolder(dir + "/damaged-queue2"); CHECK(queue[0].keep == 1 && paths[0].contains("damaged-queue2") && !paths[0].contains("-damaged.mp4"));
      finish(DL_FAILED, DL_E_NO_REPLY); CHECK(l.retryFailed().size() == 2 && queue.size() == 6 && queue[3].keep == 1 && !queue[4].keep && queue[5].keep == 1); l.cancelAll(); }
    { restart(); cams = { c }; { QFile f(queue_file); CHECK(f.open(QIODevice::WriteOnly)); f.write(QByteArray(id) + " 1790000000 60 0\n" + id + " 1790000060 60 1\r\n" + id + " 1790000120 60 0 0\n" + id + " 1790000180 60 0 1 1\n"); } Library l; l.loadQueue(); CHECK(l.resumeQueue() == 3 && !queue[0].keep && !queue[1].keep && queue[1].first && !queue[2].keep); l.cancelAll(); }
    /* the automatic downloads leave it alone, also when they begin anew with the older ones; so they do when the user wanted it and it did not come */
    { restart(); Library l; l.setFolder(dir + "/damaged-auto"); setClips(id, { h, h + 60, h + 120, h + 180 }); l.addDamaged(c, clip(1)); damage(queue[0]); l.refreshJobs(); restart(); l.setAuto(AutoAlways, QTime(3, 0), true); l.setJoinChoice(true, { JoinDay, 0 });
      const auto starts = [] { QSet<DWORD> s; for (const dl_job &j : queue) s.insert(j.clip.start); return s; }; Library m; CHECK(m.autoStep(t) == 3 && starts() == QSet<DWORD>({ h, h + 120, h + 180 }) && !m.inJoin(key(1)) && m.inJoin(key(2)));
      finish(DL_DONE); m.autoStep(t); CHECK(queue.size() == 3 && settings().value("auto_handled/f123456789").toUInt() == h + 180); m.cancelAll(); l.setJoinChoice(true, { JoinNone, 0 });
      restart(); setClips(id, { h + 240, h + 300, h + 360 }); Library x; x.addDamaged(c, clip(4)); x.add(c, clip(5)); x.addDamaged(c, clip(6)); finish(DL_FAILED, DL_E_INCOMPLETE); x.autoStep(t); x.autoStep(t.addSecs(1801)); CHECK(queue.size() == 4 && queue[3].clip.start == h + 300 && !queue[3].keep && settings().value("auto_handled/f123456789").toUInt() == h + 240); x.cancelAll(); x.setAuto(AutoOff, QTime(3, 0), false); }
    restart(); lists.clear();
}

/* What must not cost a recording, or go on for ever. */
static void joinsInTrouble(const QString &dir)
{
    const QString top = dir + "/trouble", d = top + "/clips", cam = d + "/Join [some.model j2]";
    const DWORD h = DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 0)).toSecsSinceEpoch());
    const QDateTime t = at(h + 86400);
    const auto clip = [&](int minute) { return dl_clip{ h + DWORD(minute) * 60, 60 }; };
    const auto open = [](const QString &file, DWORD share) { return CreateFileW(LPCWSTR(QDir::toNativeSeparators(file).utf16()), GENERIC_READ | GENERIC_WRITE, share, nullptr, OPEN_EXISTING, 0, nullptr); };
    const JoinChoice day = { JoinDay, 0 };
    restart(); cams = { camera("j2", L"Join") }; const dl_camera c = cams[0];
    Library l; l.setFolder(d);

    /* a video that was deleted and made again without one of its clips: that clip is not in it */
    l.join(c, { clip(0), clip(1), clip(2) }, day); arrive(); CHECK(step(l, t) && l.joined(c).size() == 3 && QFile::remove(l.joinedFile(c, h))); l.lookAgain();
    restart(); l.join(c, { clip(0), clip(2) }, day); arrive(); step(l, t); l.lookAgain();
    CHECK(l.saved(c) == QSet<DWORD>({ h, h + 120 }) && pictures(l.joinedFile(c, h)) == 80);
    CHECK(l.add(c, clip(1))); arrive(); l.lookAgain(); CHECK(step(l, t) && videos(d).contains(stamp(h + 60)) && !l.joined(c).contains(h + 60));

    /* asked for as a separate clip too: it stays */
    restart(); l.join(c, { clip(10), clip(11), clip(12) }, day); l.keepAlone({ ClipKey("j2", h + 660) }); arrive(); step(l, t);
    CHECK(l.joinState().waiting == 0 && videos(d).contains(stamp(h + 660)) && !videos(d).contains(stamp(h + 600)) && pictures(l.joinedFile(c, h + 660)) == 120);

    /* one was there all the time, but the drive was away when the library looked: it is not removed */
    restart(); l.join(c, { clip(15), clip(16) }, day); put(l.path(c, clip(15)), 15); queue[0].state = DL_SKIPPED; arrive(); CHECK(step(l, t) && videos(d).contains(stamp(h + 900)) && !videos(d).contains(stamp(h + 960)));
    /* a clip that is in use: not left out, but later */
    restart(); l.join(c, { clip(20), clip(21), clip(22) }, day); arrive(); HANDLE x = open(paths[1], 0); CHECK(x != INVALID_HANDLE_VALUE && step(l, t)); CloseHandle(x);
    CHECK(l.joinState().waiting == 1 && l.joinState().error && videos(d).filter(".part").isEmpty() && videos(d).contains(stamp(h + 1200)));
    CHECK(step(l, t.addSecs(200)) && l.joinState().waiting == 1 && step(l, t.addSecs(301)) && l.joinState().waiting == 0 && !l.joinState().error && pictures(l.joinedFile(c, h + 1200)) == 120);

    /* a clip that was deleted meanwhile: the others go without it */
    restart(); l.join(c, { clip(25), clip(26), clip(27) }, day); arrive(); l.refreshJobs(); CHECK(QFile::remove(paths[1]) && step(l, t) && l.joinState().waiting == 1);
    CHECK(step(l, t.addSecs(301)) && l.joinState().waiting == 0 && pictures(l.joinedFile(c, h + 1500)) == 80);

    /* the drive is away: before it is looked at, and while the files are read */
    restart(); l.join(c, { clip(30), clip(31) }, day); arrive(); l.refreshJobs();
    CHECK(QDir().rename(top, top + "-away")); touch(top); CHECK(step(l, t) && l.joinState().waiting == 1 && l.joinState().error);
    for (int i = 1; i < 9; i++) CHECK(step(l, t.addSecs(i * 7000)) && l.joinState().waiting == 1);
    CHECK(QFile::remove(top) && QDir().rename(top + "-away", top) && step(l, t.addSecs(100000)) && l.joinState().waiting == 0 && pictures(l.joinedFile(c, h + 1800)) == 80);

    /* the new file is in use, by a virus scanner for example: no copy is made, and it gets its name a moment later */
    restart(); l.join(c, { clip(40), clip(41) }, day); arrive(); l.refreshJobs(); l.joinStep(t);
    const QString part = cam + "/joining-" + QString::number(h + 2400) + ".part"; x = INVALID_HANDLE_VALUE;
    for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (x == INVALID_HANDLE_VALUE); ) { x = open(part, FILE_SHARE_READ | FILE_SHARE_WRITE); if (x == INVALID_HANDLE_VALUE) QThread::msleep(1); }
    CHECK(x != INVALID_HANDLE_VALUE); QThread::msleep(300); for (int i = 0; i < 5; i++) l.joinStep(t);
    CHECK(l.joinState().percent >= 0 && !videos(d).contains(whole(h + 2400, h + 2520)) && QFile::exists(part)); CloseHandle(x);
    CHECK(step(l, t) && l.joinState().waiting == 0 && videos(d).contains(whole(h + 2400, h + 2520)) && !videos(d).contains(stamp(h + 2400)));
    { QFile f(cam + "/joined.txt"); CHECK(f.open(QIODevice::ReadOnly) && f.readAll().count(whole(h + 2400, h + 2520).toUtf8()) == 1); }
    /* for good: given up, and tried less and less often */
    restart(); l.join(c, { clip(50), clip(51) }, day); arrive(); const QString other = cam + "/joining-" + QString::number(h + 3000) + ".part"; touch(other); x = open(other, FILE_SHARE_READ | FILE_SHARE_WRITE);
    CHECK(step(l, t) && l.joinState().waiting == 1 && l.joinState().error && videos(d).contains(stamp(h + 3000)));
    CHECK(step(l, t.addSecs(301)) && l.joinState().error); CloseHandle(x);
    CHECK(step(l, t.addSecs(700)) && l.joinState().waiting == 1 && step(l, t.addSecs(902)) && l.joinState().waiting == 0);

    /* the drive takes no files above a size: several videos */
    restart(); const qint64 largest = Library::largestFile; QVector<dl_clip> many; for (int i = 60; i < 80; i++) many << clip(i);
    l.join(c, many, day); arrive(); Library::largestFile = 65536 + QFileInfo(paths[0]).size() * 9; const QString big = cam + "/joining-" + QString::number(h + 3600) + ".part"; touch(big);
    x = open(big, FILE_SHARE_READ | FILE_SHARE_WRITE); OVERLAPPED at_limit = {}; at_limit.Offset = DWORD(Library::largestFile); CHECK(LockFileEx(x, LOCKFILE_EXCLUSIVE_LOCK, 0, 1 << 30, 0, &at_limit));
    l.refreshJobs(); l.joinStep(t); const int begun = l.version(); const auto again = [&] { return l.version() != begun && l.joinState().percent <= 0; };
    for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (!again()); ) { QThread::msleep(1); l.joinStep(t); }
    CHECK(again() && l.joinState().percent == 0 && !l.joinState().error); CloseHandle(x);    /* it came to the limit and has just begun again, as several */
    CHECK(step(l, t) && l.joinState().waiting == 0 && !l.joinState().error);
    { QSet<QString> files; int all = 0; for (const dl_clip &k : many) files << l.joinedFile(c, k.start); for (const QString &v : files) { all += pictures(v); CHECK(QFileInfo(v).size() <= Library::largestFile); } CHECK(files.size() >= 2 && files.size() < 5 && all == 800); }
    Library::largestFile = largest;

    /* no error is left when nothing waits */
    restart(); l.join(c, { clip(100), clip(101) }, day); arrive(); x = open(paths[0], 0); step(l, t); CloseHandle(x); CHECK(l.joinState().error); l.cancelAll(); CHECK(!l.joinState().error);
    /* what was stored is not trusted */
    { QFile f(dir + "/config/XiaomiCameraViewerPatch/joins.txt"); CHECK(f.open(QIODevice::WriteOnly)); f.write("g j2 0 4 1073741824\nc 1790000000 60 1\nc 1790000000 60 1\nc 1790000060 60 1\ng j2 0 9 -5\nc 1790000000 60 1\n"); }
    restart(); { Library m; m.loadQueue(); CHECK(m.joinState().waiting == 1); m.joinStep(t); CHECK(queue.size() == 2); m.cancelAll(); m.storeQueue(); }

    /* many files are not removed all at once */
    restart(); l.setFolder(top + "/many"); many.clear(); for (int i = 0; i < 1000; i++) many << clip(i);
    l.join(c, many, { JoinAll, 0 }); arrive(); l.refreshJobs(); qint64 longest = 0; int steps = 0;
    for (; l.joinState().waiting + (l.joinState().percent >= 0) && steps < 5000; steps++) { const qint64 from = worked(); l.joinStep(t); longest = qMax(longest, worked() - from); if (l.joinState().percent >= 0) QThread::msleep(20); }
    CHECK(videos(top + "/many").size() == 1 && longest < 200); if (longest >= 200) printf("longest step: %lld ms\n", longest);
    restart();
}

static bool is(const JoinPlan &p, int clips, int videos, qint64 seconds, int alone)
{
    if (p.clips == clips && p.videos == videos && p.seconds == seconds && p.alone == alone) return true;
    printf("plan: %d clips, %d videos, %lld s, %d alone\n", p.clips, p.videos, p.seconds, p.alone); return false;
}

/* A folder for each day or one for each camera, and where files may be. */
static void folders(const QString &dir)
{
    const QString d = dir + "/folders", top = d + "/Fold [some.model f1]/";
    const DWORD h = DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 0)).toSecsSinceEpoch());
    const QDateTime t = at(h + 86400);
    const auto clip = [&](int minute) { return dl_clip{ h + DWORD(minute) * 60, 60 }; };
    const auto name = [&](int minute) { return stamp(h + DWORD(minute) * 60).section('/', 1); };
    const auto sent = [&](int i) { return QDir::fromNativeSeparators(paths[i]).mid(top.size()); };
    restart(); cams = { camera("f1", L"Fold") }; const dl_camera c = cams[0];
    Library l; l.setFolder(d); CHECK(!l.oneFolder() && l.path(c, clip(0)) == top + stamp(h) && name(0).endsWith("00-f1.mp4"));

    /* a file is used where it is: with the name from before, in another folder; not one of another camera */
    const QString before = top + stamp(h).replace("-f1.mp4", ".mp4"), moved = top + "holiday/" + name(1), foreign = top + stamp(h + 120, "f2");
    put(before, 0); put(moved, 1); put(foreign, 2); l.lookAgain();
    CHECK(l.saved(c) == QSet<DWORD>({ h, h + 60 }) && l.path(c, clip(0)) == before && l.path(c, clip(1)) == moved && l.path(c, clip(2)) == top + stamp(h + 120));
    CHECK(l.join(c, { clip(0), clip(1), clip(2) }, { JoinAll, 0 }) == 1); arrive(); CHECK(step(l, t) && l.joinState().waiting == 0 && !l.joinState().error && pictures(l.joinedFile(c, h)) == 120);
    CHECK(QFile::exists(before) && QFile::exists(moved) && QFile::exists(foreign) && !QFile::exists(top + stamp(h + 120)) && l.joinedFile(c, h) == top + whole(h, h + 180));

    /* the other way: for what waits, but not for what is coming in; both are found where they went, also after a restart */
    restart(); for (int i = 10; i < 13; i++) l.add(c, clip(i)); queue[0].state = DL_ACTIVE;
    l.setOneFolder(true); CHECK(l.oneFolder() && sent(0) == stamp(h + 600) && sent(1) == name(11) && sent(2) == name(12) && l.path(c, clip(0)) == before);
    queue[0].state = DL_QUEUED; arrive(); l.refreshJobs(); CHECK(l.path(c, clip(10)) == top + stamp(h + 600) && l.path(c, clip(11)) == top + name(11) && l.path(c, clip(13)) == top + name(13));
    { Library m; CHECK(m.oneFolder() && m.saved(c).size() == 6 && m.path(c, clip(10)) == top + stamp(h + 600) && m.path(c, clip(12)) == top + name(12)); }
    l.setOneFolder(false); CHECK(l.path(c, clip(13)) == top + stamp(h + 780) && l.path(c, clip(12)) == top + name(12)); l.setOneFolder(true);

    /* the drive has room for a number of names in a folder: then comes the next folder */
    CHECK(!Library::fileSystem(d).isEmpty() && Library::fileSystem(d + "/not/there") == Library::fileSystem(d));
    const auto real = Library::fileSystem; const int many = Library::folderEntries; Library::folderEntries = 12;     /* three files with names of 27 to 39 characters */
    static QString kind; Library::fileSystem = [](const QString &) { return kind; };
    const auto places = [&](const QString &fs) { kind = fs; restart(); l.setFolder(d + "/none"); l.setFolder(dir + "/fat"); QStringList v; for (int i = 0; i < 7; i++) { l.add(c, clip(i)); v << QDir::fromNativeSeparators(paths[i]).section("f1]/", 1).remove(name(i)); } return v.join(','); };
    CHECK(places("NTFS") == ",,,,,," && places("exFAT") == ",,,,,," && places("FAT32") == "1/,1/,1/,2/,2/,2/,3/");
    l.setOneFolder(false); CHECK(!paths[3].contains("\\2\\") && paths[3].endsWith(QDir::toNativeSeparators(stamp(h + 180)))); l.setOneFolder(true); CHECK(paths[3].contains("\\2\\") && paths[6].contains("\\3\\"));
    /* files that are there count, and a cancelled one gives its place back */
    l.cancel({ ClipKey("f1", h + 60), ClipKey("f1", h + 240) }); CHECK(l.path(c, clip(20)).endsWith("f1]/1/" + name(20))); arrive(); l.refreshJobs();
    { Library m; CHECK(m.saved(c).size() == 5 && m.path(c, clip(20)).endsWith("f1]/1/" + name(20)) && m.add(c, clip(20)) && m.path(c, clip(21)).endsWith("f1]/2/" + name(21)) && m.add(c, clip(21)) && m.path(c, clip(22)).endsWith("f1]/3/" + name(22)));
      m.lookAgain(); CHECK(m.path(c, clip(22)).endsWith("f1]/3/" + name(22))); }      /* those in the queue count too */
    /* the clips of a joined video make room; the video itself is not in these folders */
    restart(); l.setFolder(dir + "/fat2"); l.join(c, { clip(0), clip(1), clip(2) }, { JoinAll, 0 }); arrive(); l.refreshJobs(); CHECK(l.path(c, clip(3)).endsWith("f1]/2/" + name(3)));
    CHECK(step(l, t) && l.joined(c).size() == 3 && l.add(c, clip(3)) && l.path(c, clip(3)).endsWith("f1]/1/" + name(3)) && l.add(c, clip(4)) && l.add(c, clip(5)) && l.path(c, clip(6)).endsWith("f1]/2/" + name(6)));
    Library::fileSystem = real; Library::folderEntries = many; l.cancelAll();

    /* a full card in the queue, and the other way for all of it */
    restart(); l.setFolder(dir + "/large"); qint64 from = worked(); for (int i = 0; i < 15000; i++) l.add(c, clip(i)); const qint64 add = worked() - from;
    from = worked(); l.setOneFolder(false); const qint64 change = worked() - from; from = worked(); l.refreshJobs(); printf("15000 recordings: queue %lld ms, other folders %lld ms, refresh %lld ms\n", add, change, worked() - from); CHECK(add < 5000 && change < 5000);
    CHECK(paths[14999].endsWith(QDir::toNativeSeparators(stamp(h + 14999 * 60))));
    restart(); l.refreshJobs();
}

/* Copies from an SD card. */
static void cards(const QString &dir)
{
    const QString d = dir + "/import", root = dir + "/card", inside = root + "/MIJIA_RECORD_VIDEO";
    const DWORD h = 1796450400;                                 /* a full hour everywhere where the offset is of full hours */
    const auto on_card = [&](DWORD start) { return inside + '/' + at(start).toString("yyyyMMddHH") + '/' + at(start).toString("mm'M'ss'S_'") + QString::number(start) + ".mp4"; };
    const auto put_card = [&](DWORD start, const QByteArray &data) { touch(on_card(start)); QFile f(on_card(start)); CHECK(f.open(QIODevice::WriteOnly) && f.write(data) == data.size()); };
    const auto content = [](const QString &file) { QFile f(file); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("-"); };
    const auto finish_import = [](Library &l) { for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.importState().running); ) { l.importStep(); QThread::msleep(2); } return !l.importState().running; };
    const auto listing = [&] { QStringList v; QDirIterator i(root, QDir::Files, QDirIterator::Subdirectories); while (i.hasNext()) { i.next(); v << i.filePath() + ' ' + QString::number(i.fileInfo().size()); } v.sort(); return v; };
    for (int i = 0; i < 10; i++) put_card(h + 54 + DWORD(i) * 600, i == 4 ? fragmentMp4(i) : plainMp4(i));
    { QByteArray cut = plainMp4(5); cut.chop(20); put_card(h + 54 + 3000, cut); }       /* the camera lost its power */
    for (const char *n : { "tmp.mp4", "op.log", "2026120509/13M54S_1796451234.jpeg" }) touch(inside + '/' + n);
    for (const char *n : { "2026120509/holiday.mp4", "2026120509/13M55S_1796451294.mp4", "other/14M54S_1796451294.mp4" }) touch(inside + '/' + n);
    const QStringList before = listing();
    const Card card = Library::readCard(root);
    CHECK(card.clips.size() == 10 && card.others == 3 && card.folder == inside && card.clips[0].start == h + 54 && card.clips[9].start == h + 5454 && card.clips[2].size == plainMp4(2).size() && card.clips[0].file == on_card(h + 54));
    CHECK(Library::readCard(inside).clips.size() == 10 && Library::readCard(dir + "/config").clips.isEmpty());

    /* whose card it is */
    restart(); cams = { camera("c1", L"Card"), camera("c2", L"Other") }; const dl_camera c = cams[0], other = cams[1]; Library l; l.setFolder(d);
    setClips("c1", {}); setClips("c2", {}); CHECK(l.cardOwner(c, card) == CardUnknown);
    setClips("c1", { h - 600, h + 90000 }); CHECK(l.cardOwner(c, card) == CardUnknown);         /* nothing from the time of the card */
    setClips("c1", { h + 54, h + 654, h + 700 }); setClips("c2", { h + 54, h + 655, h + 1255, h + 1855 }); CHECK(l.cardOwner(c, card) == CardMatches && l.cardOwner(other, card) == CardDiffers);
    setClips("c1", {}); put(l.path(c, { h + 54, 60 }), 0); l.lookAgain(); CHECK(l.cardOwner(c, card) == CardMatches);   /* only a file is known */

    /* one is here, two wait for the camera, one of those for a joined video, and one is damaged */
    const QByteArray mine = "mine"; { QFile f(l.path(c, { h + 54, 60 })); CHECK(f.open(QIODevice::WriteOnly)); f.write(mine); }
    l.add(c, { h + 654, 60 }); l.join(c, { { h + 1254, 60 }, { h + 1854, 60 } }, { JoinAll, 0 }); CHECK(queue.size() == 3); const QString waits = l.path(c, { h + 654, 60 });
    CHECK(l.recordingCount(c) == 1);
    CHECK(l.notHere(c, card).size() == 9 && l.importCard(c, card) && !l.importCard(c, card) && l.importState().running && l.working(at(h)) && l.importState().total == 9);
    CHECK(finish_import(l) && l.importState().done == 8 && l.importState().failed == 1 && l.importState().error == 0 && l.importState().percent == 100);
    { QSet<DWORD> u; CHECK(l.recordingCount(c) == 9 && l.recordings(c, &u).size() == 9); }
    for (int i = 1; i < 10; i++) { const DWORD s = h + 54 + DWORD(i) * 600; CHECK(content(l.path(c, { s, 60 })) == (i == 5 ? QByteArray("-") : i == 4 ? fragmentMp4(i) : plainMp4(i)) && l.saved(c).contains(s) == (i != 5)); }
    CHECK(content(l.path(c, { h + 54, 60 })) == mine && l.path(c, { h + 654, 60 }) == waits && l.path(c, { h + 654, 60 }) == d + "/Card [some.model c1]/" + stamp(h + 654, "c1"));
    for (const dl_job &j : queue) CHECK(j.state == DL_CANCELLED);
    CHECK(step(l, at(h + 90000)) && l.joinState().waiting == 0 && l.joined(c).isEmpty() && pictures(l.joinedFile(c, h + 1254)) == 80 && QFile::exists(l.path(c, { h + 1254, 60 })));    /* joined, and still there */
    CHECK(videos(d).filter(".part").isEmpty() && listing() == before);
    { Library m; CHECK(m.saved(c).size() == 9 && m.notHere(c, card).size() == 1); }

    /* stopped at once, also by another folder: nothing half is left, and the next time goes on */
    restart(); l.refreshJobs(); l.setFolder(d + "2"); CHECK(l.importCard(c, card)); l.stopImport(); const int first = l.importState().done; CHECK(!l.importState().running && first < 9 && videos(d + "2").filter(".part").isEmpty() && l.saved(c).size() == first);
    CHECK(l.importCard(c, card) && l.importState().total == 10 - first && finish_import(l) && l.saved(c).size() == 9);
    l.setFolder(d + "3"); CHECK(l.importCard(c, card)); l.setFolder(d + "4"); CHECK(!l.importState().running && l.saved(c).isEmpty() && l.path(c, { h + 54, 60 }).startsWith(d + "4/"));
    l.setFolder(d + "3"); CHECK(l.importCard(c, card)); l.cancelAll(); CHECK(!l.importState().running);

    /* the card is taken out, or the drive is full: it ends there, with the reason */
    CHECK(QDir().rename(root, root + "-away")); l.setFolder(d + "5"); CHECK(l.importCard(c, card) && finish_import(l) && l.importState().error == -1 && l.importState().done == 0 && l.importState().failed == 0 && l.saved(c).isEmpty()); CHECK(QDir().rename(root + "-away", root));
    const qint64 spare = Library::spareRoom; Library::spareRoom = qint64(1) << 60; CHECK(l.importCard(c, card) && finish_import(l) && l.importState().error == ERROR_DISK_FULL && l.importState().done == 0); Library::spareRoom = spare;

    /* the places in the folders of a FAT drive are taken before the files are there, and given back */
    const auto real = Library::fileSystem; const int entries = Library::folderEntries; Library::folderEntries = 12; Library::fileSystem = [](const QString &) { return QString("FAT32"); };
    l.setOneFolder(true); l.setFolder(d + "6"); const auto place = [&](DWORD start) { return l.path(c, { start, 60 }).section("c1]/", 1).section('/', 0, 0); };
    CHECK(l.importCard(c, card) && place(h + 54) == "1" && place(h + 54 + 1800) == "2" && place(h + 54 + 5400) == "4" && place(h) == "4"); l.lookAgain(); CHECK(place(h) == "4" && l.add(c, { h, 60 }) && l.add(c, { h + 1, 60 }) && place(h + 2) == "5");
    CHECK(finish_import(l) && place(h + 2) == "2" && l.saved(c).size() == 9);          /* the damaged one gave its place back */
    Library::fileSystem = real; Library::folderEntries = entries; l.setOneFolder(false); l.cancelAll(); restart(); l.refreshJobs(); CHECK(listing() == before);
}

/* A card with many recordings in each file: what comes of each is what the camera would send, byte for byte. */
static void cardOfFiles(const QString &dir)
{
    const QString d = dir + "/import-files", root = dir + "/card-files"; const DWORD h = 1796450400;
    const auto n4le = [](quint32 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<const char *>(&v), 4); };
    const int head = fragmentMp4(1).indexOf("moof") - 4; const auto fragments = [&](int clip, int before, int pictures = 40) { Kind k{ "Opus" }; k.pictures = pictures; return fragmentMp4(clip, k, before).mid(head); };
    const auto mark = [&](DWORD start, quint32 length, int at, int size) { return box("uuid", QByteArray("mike_index\0\0\0\0\0\0", 16) + n4le(0) + n4le(start) + n4le(length) + n4le(quint32(at)) + n4le(quint32(size)) + QByteArray(12, 0)); };
    QHash<DWORD, QByteArray> sent; int before = 0; QByteArray file;
    const auto begin = [&] { file = fragmentMp4(1).left(head) + box("sidx", QByteArray(500, 1)); before = 0; };
    const auto record = [&](DWORD start, int clip, quint32 length = 0x13C, int pictures = 40) { const int at = file.size(), size = 56 + fragments(clip, 0).size(); const QByteArray m = mark(start, length, at, 56 + fragments(clip, 0, pictures).size()); Q_UNUSED(size); file += m + fragments(clip, before, pictures); before += pictures / 20; sent[start] = fragmentMp4(1).left(head) + m + fragments(clip, 0, pictures); };
    const auto half = [](const QString &folder) { QDirIterator i(folder, { "*.import" }, QDir::Files, QDirIterator::Subdirectories); return !i.hasNext(); };       /* nothing half is left */
    const auto save = [&](const QString &name) { touch(root + '/' + name); QFile f(root + '/' + name); CHECK(f.open(QIODevice::WriteOnly) && f.write(file) == file.size()); };
    begin(); record(h, 1); record(h + 60, 2, 0x3C, 60); record(h + 120, 3, 0x100013C); record(h + 180, 4); record(h + 240, 5, 0); record(h + 300, 6);
    file += mark(h + 360, 0x13C, 7, 100) + box("mdat", QByteArray(3000, 'x')); save("video_0000_0_10_20261205090000_20261205091000.mp4");     /* what was there before: it does not count */
    begin(); record(h + 600, 7); { const int at = file.size(); record(h + 660, 8); file[at + 56 + 3] = char(0x7F); }      /* a fragment that says it is larger */
    record(h + 720, 9); file += mark(h + 780, 0x13C, file.size(), 100000) + "cut"; save("video_0001_0_10_20261205091000_19700101025959.mp4");      /* the card was taken out */
    file = "x"; save("video_0002_0_10_20261205091000_19700101025959.mp4"); save("video_7.mp4"); save("config.json"); file = fragmentMp4(1); save("video_0003_0_10_20261205091000_19700101025959.mp4");
    file = box("ftyp", "iso5" + n4({ 0 })); file += mark(h + 900, 0x13C, file.size(), 56 + fragments(1, 0).size()) + fragments(1, 0); save("video_0004_0_10_20261205091000_19700101025959.mp4");     /* without the head, nothing can be made of it */
    const Card card = Library::readCard(root); QVector<DWORD> starts; for (const CardClip &k : card.clips) { starts << k.start; CHECK(k.size == sent[k.start].size()); }
    CHECK(starts == (QVector<DWORD>{ h, h + 60, h + 180, h + 300, h + 600, h + 660, h + 720 }) && card.others == 4 && card.folder == root);
    restart(); cams = { camera("f1", L"Files") }; const dl_camera c = cams[0]; setClips("f1", { h, h + 60, h + 600 }); Library l; l.setFolder(d); CHECK(l.cardOwner(c, card) == CardMatches);
    const auto finished = [&] { for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.importState().running); ) { l.importStep(); QThread::msleep(2); } return !l.importState().running; };
    CHECK(l.importCard(c, card) && finished() && l.importState().done == 6 && l.importState().failed == 1 && !l.importState().error);
    for (DWORD s : starts) { QFile f(l.path(c, { s, 60 })); if (s == h + 660) CHECK(!f.exists()); else CHECK(f.open(QIODevice::ReadOnly) && f.readAll() == sent[s]); }
    CHECK(half(d) && l.notHere(c, card).size() == 1); { Mp4File f; CHECK(f.open(l.path(c, { h + 300, 60 }), go_on) && f.tracks[0].samples.size() == 40 && f.tracks[0].length() == 180000); }
    /* the card is taken out, the drive is full, or the user stops it */
    CHECK(QDir().rename(root, root + "-away")); l.setFolder(d + "2"); CHECK(l.importCard(c, card) && finished() && l.importState().error == -1 && !l.importState().done && !l.importState().failed); CHECK(QDir().rename(root + "-away", root));
    const qint64 spare = Library::spareRoom; Library::spareRoom = qint64(1) << 60; CHECK(l.importCard(c, card) && finished() && l.importState().error == ERROR_DISK_FULL && !l.importState().done); Library::spareRoom = spare;
    CHECK(l.importCard(c, card)); l.stopImport(); CHECK(!l.importState().running && !l.importState().error && half(d + "2")); CHECK(l.importCard(c, card) && finished() && l.saved(c).size() == 6);
    restart();
}

/* There is not enough memory for the card, or for a recording on it: that is told, and nothing half is left. */
static void largeCards(const QString &dir)
{
    const auto le = [](quint32 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<const char *>(&v), 4); };
    const auto mark = [&](DWORD start, qint64 at, int size) { return box("uuid", QByteArray("mike_index\0\0\0\0\0\0", 16) + le(0) + le(start) + le(0x13C) + le(quint32(at)) + le(quint32(size)) + QByteArray(12, 0)); };
    const auto name = [](int i) { return QString("/video_%1_0_10_20261205090000_20261205091000.mp4").arg(i, 4, 10, QChar('0')); }; const DWORD h = 1796450400;
    /* very many recordings; and one file with too many of them, which is left out as a whole */
    const QString many = dir + "/card-many"; QDir().mkpath(many);
    for (int i = 0; i < 6; i++) {
        QByteArray d = box("ftyp", "iso5" + n4({ 0 })) + box("moov", "index"); for (int k = 0; k < (i == 5 ? 10001 : 10000); k++) d += mark(h + DWORD(i) * 20000 + DWORD(k), d.size(), 57) + 'x';
        QFile f(many + name(i)); CHECK(f.open(QIODevice::WriteOnly) && f.write(d) == d.size());
    }
    { const Card c = Library::readCard(many); CHECK(c.clips.size() == 50000 && c.others == 1 && !c.error); }
    { Card c; { const LowMemory low(1 << 20); c = Library::readCard(many); } CHECK(c.clips.isEmpty() && c.error == ERROR_NOT_ENOUGH_MEMORY && !c.others); }
    /* the same when the import begins, whatever there is not enough memory for: it does not begin, and can be repeated */
    {
        restart(); cams = { camera("g0", L"Many") }; Library l; l.setFolder(dir + "/import-many"); const Card c = Library::readCard(many); int refused = 0;
        for (size_t spare = 0; spare <= 40; spare += 2) {
            bool ok; { const LowMemory low(256 << 10, spare << 20); ok = l.importCard(cams[0], c); if (ok) l.stopImport(); }
            if (!ok) { refused++; CHECK(l.importState().error == ERROR_NOT_ENOUGH_MEMORY && l.importState().total == 50000 && !l.importState().done); } CHECK(!l.importState().running);
        }
        CHECK(refused > 2); CHECK(l.importCard(cams[0], c)); l.stopImport(); CHECK(!l.importState().error && !l.importState().running); QDir(dir + "/import-many").removeRecursively();
    }
    /* a recording that needs 48 MB, between two small ones */
    const QString root = dir + "/card-large", d = dir + "/import-large"; const int head = fragmentMp4(1).indexOf("moof") - 4; const QByteArray fragments = fragmentMp4(1).mid(head); QDir().mkpath(root);
    { QFile f(root + name(0)); const QByteArray begin = fragmentMp4(1).left(head); CHECK(f.open(QIODevice::WriteOnly) && f.write(begin + mark(h, head, 56 + fragments.size()) + fragments)); }
    { QFile f(root + name(2)); const QByteArray begin = fragmentMp4(1).left(head); CHECK(f.open(QIODevice::WriteOnly) && f.write(begin + mark(h + 120, head, 56 + fragments.size()) + fragments)); }
    { QFile f(root + name(1)); const QByteArray begin = box("ftyp", "iso5" + n4({ 0 })); const quint32 size = 48 << 20; const qint64 at = begin.size() + qint64(size); CHECK(f.open(QIODevice::WriteOnly) && f.write(begin + n4({ size }) + "moov") && f.seek(at) && f.write(mark(h + 60, at, 56 + fragments.size()) + fragments)); }
    restart(); cams = { camera("g1", L"Large") }; const dl_camera c = cams[0]; Library l; l.setFolder(d); const Card card = Library::readCard(root); CHECK(card.clips.size() == 3 && card.clips[1].size > 48 << 20);
    const auto finished = [&] { for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.importState().running); ) { l.importStep(); QThread::msleep(2); } return !l.importState().running; };
    const auto files = [&] { int n = 0; QDirIterator i(d, QDir::Files, QDirIterator::Subdirectories); while (i.hasNext()) { i.next(); n++; } return n; };
    { const LowMemory low(32 << 20); CHECK(l.importCard(c, card) && finished()); } CHECK(l.importState().error == ERROR_NOT_ENOUGH_MEMORY && l.importState().done == 2 && l.importState().failed == 1 && files() == 2 && l.saved(c) == QSet<DWORD>({ h, h + 120 }));
    CHECK(l.importCard(c, card) && l.importState().total == 1 && finished() && !l.importState().error && l.importState().done == 1 && files() == 3);        /* the next one brings the rest */
    { l.setFolder(d + "2"); { const LowMemory low(256 << 10); CHECK(l.importCard(c, card) && finished()); } CHECK(l.importState().error == ERROR_NOT_ENOUGH_MEMORY && !l.importState().done); }        /* not even for the thread */
    restart(); QDir(root).removeRecursively(); QDir(many).removeRecursively(); QDir(d).removeRecursively(); QDir(d + "2").removeRecursively();
}

/* What was downloaded is known without the list of the camera, and without the camera. */
static void past(const QString &dir)
{
    const QString d = dir + "/past"; const auto ids = [](const QVector<dl_camera> &v) { QStringList l; for (const dl_camera &c : v) l << Library::cameraName(c) + '|' + c.model + '|' + c.did; return l.join(','); };
    const DWORD h = DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 0)).toSecsSinceEpoch());
    restart(); cams = { camera("903", L"Live") }; setClips("903", { h, h + 60 }); const dl_camera c = cams[0];
    Library l; l.setFolder(d); CHECK(l.pastCameras().isEmpty());
    touch(d + "/Live [some.model 903]/" + stamp(h + 60, "903")); touch(d + "/Live [some.model 903]/" + stamp(h - 60, "903"));
    touch(d + "/Old [a.b 901]/" + stamp(h, "901")); touch(d + "/One [two] [a.b 904]/x/" + stamp(h, "904")); touch(d + "/Not a camera/" + stamp(h, "905")); touch(d + "/Nothing [a.b 902]/holiday.mp4"); touch(d + "/Long [a.b " + QString(70, '9') + "]/" + stamp(h, "9"));
    CHECK(l.pastCameras().isEmpty()); l.lookAgain(); CHECK(ids(l.pastCameras()) == "Old|a.b|901,One [two]|a.b|904");
    QSet<DWORD> unlisted; const QVector<dl_clip> all = l.recordings(c, &unlisted);
    CHECK(all.size() == 3 && all[0].start == h - 60 && all[0].seconds == 0 && all[1].start == h && all[1].seconds == 60 && all[2].start == h + 60 && all[2].seconds == 60 && unlisted == QSet<DWORD>({ h - 60 }));
    CHECK(l.recordingCount(c) == 3);
    /* recordingCount() stays in sync with recordings() across list growth, full-card rotation, deleted files and folder changes */
    { dl_camera live = c;
      setClips("903", { h, h + 60, h + 120 }); live.clips = 3; live.list = 1;
      CHECK(l.recordingCount(live) == 4 && l.recordings(live, &unlisted).size() == 4);
      setClips("903", { h + 120, h + 180, h + 240 }); live.clips = 3; live.list = 2;  /* full card: same SD count (3), h + 60 rolled off but stays on disk */
      CHECK(l.recordingCount(live) == 5 && l.recordings(live, &unlisted).size() == 5 && unlisted == QSet<DWORD>({ h - 60, h + 60 }));
      CHECK(l.add(live, dl_clip{ h + 300, 60 })); finish(DL_DONE); l.refreshJobs();  /* downloaded clip not in current SD list invalidates cached count */
      CHECK(l.recordingCount(live) == 6 && l.recordings(live, &unlisted).size() == 6);
      CHECK(QFile::remove(d + "/Live [some.model 903]/" + stamp(h - 60, "903")));
      l.lookAgain(); CHECK(l.recordingCount(live) == 4 && l.recordings(live, &unlisted).size() == 4);
      l.setFolder(dir + "/past2"); CHECK(l.recordingCount(live) == 3);
      l.setFolder(d); CHECK(l.recordingCount(live) == 4);
      touch(d + "/Live [some.model 903]/" + stamp(h - 60, "903")); l.lookAgain();
      setClips("903", { h, h + 60 }); restart(); }
    CHECK(l.recordings(l.pastCameras()[0], &unlisted).size() == 1 && unlisted == QSet<DWORD>({ h }));
    /* taken from the list, also after a restart; there again after the camera was back */
    l.removePast("901"); CHECK(ids(l.pastCameras()) == "One [two]|a.b|904");
    { Library m; CHECK(ids(m.pastCameras()) == "One [two]|a.b|904"); cams << camera("901", L"Old"); CHECK(ids(m.pastCameras()) == "One [two]|a.b|904"); cams.removeLast(); CHECK(m.pastCameras().size() == 2); }
    l.setFolder(dir + "/past2"); CHECK(l.pastCameras().isEmpty()); l.setFolder(d); CHECK(l.pastCameras().size() == 2);
    { Library m; m.setFolder(dir + "/past2"); CHECK(m.pastCameras().isEmpty()); m.setFolder(d); CHECK(m.pastCameras().size() == 2); }
    restart();
}

/* What is said before a download is what comes of it; and videos of about 60 minutes. */
static void joinPlans(const QString &dir)
{
    const QString d = dir + "/plans", states = dir + "/config/XiaomiCameraViewerPatch/joins.txt";
    const DWORD h = DWORD(QDateTime(QDate(2026, 12, 5), QTime(7, 0)).toSecsSinceEpoch());
    const QDateTime t = at(h + 86400);
    const auto clip = [&](int minute, int seconds = 60) { return dl_clip{ h + DWORD(minute) * 60, DWORD(seconds) }; };
    const JoinChoice hour = { JoinHour, 0 }, day = { JoinDay, 0 }, length = { JoinLength, 0 };
    restart(); cams = { camera("p1", L"Plan") }; const dl_camera c = cams[0];
    Library l; l.setFolder(d);
    CHECK(is(l.planned(c, {}, hour), 0, 0, 0, 0) && is(l.planned(c, { clip(61), clip(1), clip(0) }, hour), 2, 1, 120, 1) && is(l.planned(c, { clip(0), clip(61) }, hour), 0, 0, 0, 2) && is(l.planned(c, { clip(0), clip(61) }, day), 2, 1, 120, 0));
    /* the longest is the one that plays longest, not the one with the most clips */
    CHECK(is(l.planned(c, { clip(0, 5), clip(1, 5), clip(2, 5), clip(60, 50), clip(61, 40) }, hour), 5, 2, 90, 0));

    /* those in a joined video or waiting for one do not count, also when they are here as files of their own; one that is only here does */
    put(l.path(c, clip(1)), 1); put(l.path(c, clip(4)), 4); l.lookAgain();
    l.join(c, { clip(0), clip(1) }, hour); arrive(); CHECK(step(l, t) && l.joinState().waiting == 0 && l.joinedFile(c, h + 60).endsWith(whole(h, h + 120)) && QFile::exists(l.path(c, clip(1))));
    restart(); l.join(c, { clip(2), clip(3) }, hour); CHECK(l.joinState().waiting == 1);
    const QVector<dl_clip> chosen = { clip(130), clip(63), clip(62), clip(61), clip(5), clip(4), clip(3), clip(2), clip(1), clip(0) };
    const int jobs = queue.size();
    CHECK(is(l.planned(c, chosen, hour), 5, 2, 180, 1) && l.joinState().waiting == 1 && queue.size() == jobs);     /* asking changes nothing */
    CHECK(l.join(c, chosen, hour) == 5 && l.joinState().waiting == 3 && is(l.planned(c, chosen, hour), 0, 0, 0, 1));
    arrive(); CHECK(step(l, t) && videos(d).toSet() == QSet<QString>({ whole(h, h + 120), whole(h + 120, h + 240), whole(h + 240, h + 360), whole(h + 61 * 60, h + 64 * 60), stamp(h + 60), stamp(h + 240), stamp(h + 130 * 60) }));

    { Library n; n.setFolder(d); CHECK(is(n.planned(c, { clip(0), clip(1), clip(131), clip(132) }, hour), 2, 1, 120, 0)); }     /* also when nothing was looked for yet */

    const int usual = at(h).offsetFromUtc();
    /* before and after midnight, also at the end of a day on which the clocks were changed */
    _putenv("TZ=AAA-1BBB"); _tzset(); *__dstbias() = -3600; CHECK(at(1772928000).offsetFromUtc() == 3600 && at(1773014400).offsetFromUtc() == 7200);     /* 2026-03-08 and 09, 0:00 UTC */
    for (const QDate &date : { QDate(2026, 3, 9), QDate(2026, 12, 6) }) {
        const DWORD midnight = DWORD(QDateTime(date, QTime(0, 0)).toSecsSinceEpoch());
        CHECK(is(l.planned(c, { { midnight - 600, 60 }, { midnight + 600, 60 } }, day), 0, 0, 0, 2) && is(l.planned(c, { { midnight - 1200, 60 }, { midnight - 600, 60 }, { midnight, 60 }, { midnight + 600, 60 } }, day), 4, 2, 120, 0));
    }
    _putenv("TZ="); _tzset(); CHECK(at(h).offsetFromUtc() == usual);

    /* 60 minutes are not exceeded, and may be reached; a clip that would exceed them begins the next video */
    QVector<dl_clip> row; for (int i = 0; i < 61; i++) row << clip(200 + i * 7);
    CHECK(is(l.planned(c, row, length), 60, 1, 3600, 1)); row << clip(200 + 61 * 7); CHECK(is(l.planned(c, row, length), 62, 2, 3600, 0));
    row[0].seconds = 61; CHECK(is(l.planned(c, row, length), 62, 2, 3601 - 60, 0));
    CHECK(is(l.planned(c, { clip(700, 3600), clip(800, 1), clip(801, 4000), clip(900, 1) }, length), 0, 0, 0, 4));

    /* over the end of hours and days, the oldest first; the same videos after a restart in between */
    restart(); l.setFolder(dir + "/plans2"); const int m = 16 * 60 + 40;
    const QVector<dl_clip> late = { clip(m + 300, 1200), clip(m + 200, 1200), clip(m + 100, 1300), clip(m + 70, 1200), clip(m + 40, 1200), clip(m, 1200) };
    CHECK(is(l.planned(c, late, length), 5, 2, 3600, 1));
    CHECK(l.join(c, late, length) == 6 && l.joinState().waiting == 2 && queue[0].clip.start == h + DWORD(m) * 60);
    const auto stored = [&] { QFile f(states); return f.open(QIODevice::ReadOnly) ? f.readAll().count("g p1 0 6 ") : 0; };
    l.refreshJobs(); l.storeQueue(); CHECK(stored() == 2);
    restart();
    { Library n; n.setFolder(dir + "/plans2"); n.loadQueue(); CHECK(n.joinState().waiting == 2); n.storeQueue(); CHECK(stored() == 2); n.loadQueue(); n.resumeQueue(); n.joinStep(t); CHECK(queue.size() == 6); arrive(); CHECK(step(n, t) && n.joinState().waiting == 0);
      CHECK(videos(dir + "/plans2").toSet() == QSet<QString>({ whole(h + DWORD(m) * 60, h + DWORD(m + 70) * 60 + 1200), whole(h + DWORD(m + 100) * 60, h + DWORD(m + 200) * 60 + 1200), stamp(h + DWORD(m + 300) * 60) })); n.storeQueue(); }

    /* the numbers in the settings and in joins.txt keep their meaning */
    CHECK(JoinNone == 0 && JoinHour == 1 && JoinDay == 2 && JoinMonth == 3 && JoinMinutes == 4 && JoinAll == 5 && JoinLength == 6);
    settings().setValue("join/manual", 5); CHECK(l.joinChoice(false).period == JoinAll);
    settings().setValue("join/manual", 6); CHECK(l.joinChoice(false).period == JoinLength);
    settings().setValue("join/auto", 6); CHECK(l.joinChoice(true).period == JoinMinutes);     /* only for a selection */
    l.setJoinChoice(false, { JoinNone, 0 }); l.setJoinChoice(true, { JoinNone, 0 });

    /* a full card with a recording every 20 minutes: asked for with each change of the selection */
    QVector<dl_clip> many; for (int i = 1; i <= 15000; i++) many << dl_clip{ h - DWORD(i) * 1200, 60 };
    for (const JoinChoice &how : { hour, day, JoinChoice{ JoinMinutes, 30 }, length }) {
        const qint64 from = worked(); const JoinPlan p = l.planned(c, many, how); const qint64 ms = worked() - from;
        CHECK(p.clips + p.alone == 15000 && ms < 50); printf("15000 recordings, way %d: %lld ms\n", int(how.period), ms);
    }
    restart();
}
static void joinsAlone(const QString &dir)                      /* the automatic ones */
{
    const QString d = dir + "/auto-joins";
    const DWORD h = DWORD(QDateTime(QDate::currentDate().addDays(1), QTime(9, 0)).toSecsSinceEpoch());
    restart(); cams = { camera("o1", L"Auto") }; const dl_camera c = cams[0];
    Library l; l.setFolder(d); l.setJoinChoice(true, { JoinHour, 0 }); l.setAuto(AutoAlways, QTime(3, 0), true);
    setClips("o1", { h, h + 1200, h + 2400 });
    const auto all = [&](DWORD now) { l.autoStep(at(now)); arrive(); l.refreshJobs(); return step(l, at(now)); };
    CHECK(all(h + 2700) && videos(d).size() == 3 && l.joinState().waiting == 1);        /* the hour is not over */
    CHECK(all(h + 3700) && videos(d).size() == 3);                                      /* nothing newer is known: there may be more */
    setClips("o1", { h, h + 1200, h + 2400, h + 3540, h + 3600 });
    CHECK(step(l, at(h + 3710)) && videos(d).size() == 3);                              /* one is still to be fetched for it */
    CHECK(all(h + 3725) && videos(d) == QStringList({ whole(h, h + 3600) }));
    CHECK(all(h + 3800) && videos(d).size() == 2 && l.joinState().waiting == 1 && videos(d).contains(stamp(h + 3600)));    /* the next hour has begun */
    /* with everything from the beginning: the clips of the video are not fetched again */
    restart(); l.setAuto(AutoAlways, QTime(3, 0), false); l.setAuto(AutoAlways, QTime(3, 0), true); CHECK(l.autoStep(at(h + 3900)) <= 1);
    for (const dl_job &j : queue) CHECK(j.clip.start == h + 3600);
    /* switched off: a video from what is here */
    arrive(); setClips("o1", { h + 3600, h + 3700 }); all(h + 4000); l.setAuto(AutoOff, QTime(3, 0), true); step(l, at(h + 4001));
    CHECK(videos(d) == QStringList({ whole(h, h + 3600), whole(h + 3600, h + 3760) }) && l.joinState().waiting == 0);
    /* a camera that is away for days: with what is here */
    restart(); l.setAuto(AutoAlways, QTime(3, 0), true); const DWORD n = h + 90000; setClips("o1", { n, n + 60 }); all(n + 300); CHECK(l.joinState().waiting == 1);
    CHECK(step(l, at(n + 2 * 86400)) && step(l, at(n + 4 * 86400)) && l.joinState().waiting == 1);   /* only the computer was off, or slept */
    for (int s = 300; s < 3600; s += 300) CHECK(step(l, at(n + 4 * 86400 + DWORD(s))) && l.joinState().waiting == 1);
    CHECK(step(l, at(n + 4 * 86400 + 3600)) && l.joinState().waiting == 0 && videos(d).size() == 3);
    /* a clip that the user has downloaded before belongs to it too, and stays */
    restart(); l.setFolder(dir + "/auto-joins-2"); l.setAuto(AutoOff, QTime(3, 0), true); l.setAuto(AutoAlways, QTime(3, 0), true); const DWORD g = h + 300000 - 300000 % 3600; setClips("o1", { g, g + 60, g + 120, g + 3600 });
    l.add(c, { g + 60, 60 }); arrive(); for (int i = 0; i < 3; i++) all(g + 3900 + DWORD(i));
    CHECK(pictures(l.joinedFile(c, g)) == 120 && videos(dir + "/auto-joins-2").contains(stamp(g + 60)) && !videos(dir + "/auto-joins-2").contains(stamp(g)));
    l.setFolder(d);
    /* everything from the beginning, while an older clip is still to come */
    restart(); l.setAuto(AutoOff, QTime(3, 0), true); l.setAuto(AutoAlways, QTime(3, 0), true); setClips("o1", { n - 5000, n, n + 60 }); CHECK(l.autoStep(at(n + 300)) == 1 && queue[0].clip.start == n - 5000); l.cancelAll();
    l.setAuto(AutoOff, QTime(3, 0), false); l.setJoinChoice(true, { JoinNone, 0 }); restart();
}

/* Joined videos in a place that the user chose, of recordings that are here. */
static void exports(const QString &dir)
{
    const DWORD h = 1790002800; const QDateTime t = at(h + 86400); const QString d = dir + "/export", out = dir + "/export-out";
    const auto clip = [&](int minute, DWORD seconds = 60) { return dl_clip{ h + DWORD(minute) * 60, seconds }; };
    const auto list = [&](const QString &f) { return QDir(f).entryList(QDir::Files); };
    const auto pictures = [](const QString &file) { Mp4File f; const std::atomic<bool> go{ false }; return f.open(file, go) ? f.tracks[0].samples.size() : -1; };
    const auto all = [&](Library &l) { for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.joinState().exports); ) { l.joinStep(t); QThread::msleep(2); } return !l.joinState().exports; };
    restart(); cams = { camera("x1", L"Export") }; const dl_camera c = cams[0]; Library l; l.setFolder(d); QDir().mkpath(out);
    for (int i : { 0, 1, 2, 70, 200 }) put(l.path(c, clip(i)), i % 100); l.lookAgain();
    const QStringList before = videos(d); const JoinChoice hour = { JoinHour, 0 }, whole_one = { JoinAll, 0 }, length = { JoinLength, 0 };
    bool known; JoinPlan p = Library::exportPlan({ clip(2), clip(0), clip(1), clip(70), clip(200) }, hour, &known); CHECK(known && p.clips == 3 && p.videos == 1 && p.alone == 2 && p.seconds == 180);
    Library::exportPlan({ clip(0), clip(1, 0) }, hour, &known); CHECK(!known);
    /* one file, over another one that the user agreed to replace; the recordings stay, and nothing says that they are in a video */
    { QFile f(out + "/mine.mp4"); f.open(QIODevice::WriteOnly); f.write("old"); }
    CHECK(l.exportJoined(c, { clip(2), clip(0), clip(1) }, whole_one, out + "/mine.mp4", false) && l.joinState().exports == 1 && all(l) && pictures(out + "/mine.mp4") == 120 && list(out).size() == 1);
    CHECK(videos(d) == before && l.exportState().videos == 1 && !l.exportState().alone && !l.exportState().error && !QFile::exists(QFileInfo(l.path(c, clip(0))).path() + "/../joined.txt") && l.joined(c).isEmpty());
    /* a video of the same name was here before, with other recordings: they are not in the new one */
    { const QString in = QFileInfo(l.path(c, clip(0))).path() + "/..", name = Library::exportName(c, clip(0), clip(2)); { QFile f(in + "/joined.txt"); f.open(QIODevice::WriteOnly); f.write(name.toUtf8() + "|" + QByteArray::number(uint(h)) + " " + QByteArray::number(uint(h + 999)) + "\n"); }
      CHECK(l.exportJoined(c, { clip(0), clip(2) }, whole_one, QDir::cleanPath(in + "/" + name), false) && all(l) && l.exportState().videos == 1); l.lookAgain(); CHECK(QFile::exists(in + "/" + name) && !l.saved(c).contains(h + 999) && l.joined(c).isEmpty()); QFile::remove(in + "/" + name); QFile::remove(in + "/joined.txt"); l.lookAgain(); }
    /* never over one of the recordings, however it is written */
    CHECK(!l.exportJoined(c, { clip(0), clip(1) }, whole_one, l.path(c, clip(1)).toUpper(), false) && !l.joinState().exports && pictures(l.path(c, clip(1))) == 40);
    /* again, by the hour, into a folder: names of their own, also when they are taken; a length that is not known comes from the file */
    for (int i = 1; i <= 2; i++) CHECK(l.exportJoined(c, { clip(0, 0), clip(1, 0), clip(2, 0), clip(200, 0) }, hour, out, true) && all(l) && list(out).size() == 1 + i && l.exportState().videos == 1 && l.exportState().alone == 1);
    CHECK(list(out).filter(Library::exportName(c, clip(0), clip(2, 2))).size() == 1 && list(out).filter(" (2).mp4").size() == 1);
    /* about 60 minutes, by the real lengths: these recordings last 2 seconds */
    CHECK(l.exportJoined(c, { clip(0, 0), clip(1, 0), clip(2, 0), clip(70, 0), clip(200, 0) }, length, out + "/hour.mp4", false) && all(l) && l.exportState().videos == 1 && pictures(out + "/hour.mp4") == 200);
    /* a drive with a limit: the first one gets the name, the others go beside it */
    { const qint64 was = Library::largestFile; Library::largestFile = QFileInfo(l.path(c, clip(0))).size() * 5 / 2; const int n = list(out).size();
      Library m; m.setFolder(d); CHECK(m.exportJoined(c, { clip(0), clip(1), clip(2), clip(70) }, whole_one, out + "/part.mp4", false) && all(m)); Library::largestFile = was;
      CHECK(QFile::exists(out + "/part.mp4") && list(out).filter(".part").isEmpty() && (list(out).size() == n + 1 || m.exportState().videos == list(out).size() - n)); }
    /* clips that are only in a joined video, with one that is a file: taken out of it, and the video stays as it is */
    {
        restart(); const QString e = dir + "/export-in"; Library m; m.setFolder(e); m.join(c, { clip(0), clip(1), clip(2) }, whole_one); arrive(); CHECK(step(m, t) && m.joined(c).size() == 3); put(m.path(c, clip(3)), 3); m.lookAgain(); const QString video = m.joinedFile(c, h); QFile v(video); CHECK(v.open(QIODevice::ReadOnly)); const QByteArray was = v.readAll(); v.close();
        CHECK(m.outside(c, { clip(0), clip(2), clip(3) }).isEmpty() && m.exportJoined(c, { clip(3), clip(2), clip(0) }, whole_one, out + "/inside.mp4", false) && all(m) && m.exportState().videos == 1 && !m.exportState().error && !m.exportState().alone);
        Mp4File f; const std::atomic<bool> go{ false }; CHECK(f.open(out + "/inside.mp4", go) && f.tracks[0].samples.size() == 120); for (int i = 0; i < 3; i++) { const Mp4Sample &s = f.tracks[0].samples[i * 40]; CHECK(f.data.mid(int(s.offset), int(s.size)) == one('V', int((h + DWORD(i < 1 ? 0 : i + 1) * 60) / 60 % 100) * (i < 2) + 3 * (i == 2), 0)); }
        CHECK(v.open(QIODevice::ReadOnly) && v.readAll() == was); v.close(); CHECK(!m.exportJoined(c, { clip(0), clip(1) }, whole_one, video, false));
        /* from the video that was just made, too: nothing is lost on the way */
        { Mp4Parts p; CHECK(p.open(out + "/inside.mp4") && p.has(h) && !p.has(h + 60) && p.has(h + 120) && p.has(h + 180)); }
        /* a video without that knowledge is said to be one; if it is damaged meanwhile, that is an error and no video */
        { QByteArray old = was; old.replace("uuid", "free"); CHECK(v.open(QIODevice::WriteOnly)); v.write(old); v.close(); } CHECK(m.outside(c, { clip(0), clip(1), clip(3) }) == QSet<DWORD>({ h, h + 60 }));
        /* they come from the camera again, and go afterwards; the old video stays, and so does a clip that is wanted for itself */
        restart(); setClips("x1", { h, h + 60, h + 120 }); const QStringList here = videos(e);
        CHECK(m.exportJoined(c, { clip(0), clip(1), clip(3) }, whole_one, out + "/again.mp4", false) && queue.size() == 2 && queue[0].first && m.joinState().fetching == 2 && m.joinState().exports == 1);
        for (int i = 0; i < 4; i++) m.joinStep(t); CHECK(m.joinState().percent < 0 && m.joinState().exports == 1); queue[1].state = DL_ACTIVE; arrive(); m.joinStep(t); CHECK(m.joinState().percent < 0 && m.joinState().fetching == 1);
        queue[1].state = DL_QUEUED; arrive(); CHECK(all(m) && m.exportState().videos == 1 && !m.exportState().missing && !m.joinState().fetching && f.open(out + "/again.mp4", go) && f.tracks[0].samples.size() == 120 && videos(e) == here && m.joined(c).size() == 3);
        restart(); m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/again.mp4", false); m.keepAlone({ ClipKey("x1", h + 60) }); arrive(); CHECK(all(m) && m.exportState().videos == 1 && !videos(e).contains(stamp(h)) && videos(e).contains(stamp(h + 60))); QFile::remove(m.path(c, clip(1))); m.lookAgain();
        /* asked for twice: the second video has them too before they go */
        restart(); m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/again.mp4", false); arrive(); m.refreshJobs(); CHECK(m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/twice.mp4", false) && m.joinState().exports == 2 && all(m) && m.exportState().videos == 2 && !m.exportState().error && QFile::remove(out + "/twice.mp4") && videos(e) == here);
        /* one does not come: no video, and nothing is left; the same when it is cancelled */
        QFile::remove(out + "/again.mp4"); restart(); m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/again.mp4", false); queue[1].state = DL_FAILED; queue[1].error = DL_E_NO_REPLY; arrive(); CHECK(all(m) && m.exportState().missing == 1 && !m.exportState().videos && !QFile::exists(out + "/again.mp4") && videos(e) == here);
        restart(); m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/again.mp4", false); queue[1].state = DL_ACTIVE; arrive(); m.refreshJobs(); queue[1].state = DL_QUEUED; m.cancelAll(); CHECK(queue[1].state == DL_CANCELLED && !m.joinState().exports && videos(e) == here);
        /* the video says where they are, but it is damaged there: noticed while it is read, and the camera is asked then */
        { QByteArray torn = was; const int at = torn.lastIndexOf("co64") + 12; torn[at + 1] = char(0x7F); CHECK(v.open(QIODevice::WriteOnly)); v.write(torn); v.close(); }
        restart(); m.lookAgain(); CHECK(m.outside(c, { clip(0), clip(1) }).isEmpty() && m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/again.mp4", false) && queue.isEmpty()); for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (queue.isEmpty()); ) { m.joinStep(t); QThread::msleep(2); }
        CHECK(queue.size() == 2 && m.joinState().fetching == 2 && !m.exportState().error); arrive(); CHECK(all(m) && m.exportState().videos == 1 && !m.exportState().error && f.open(out + "/again.mp4", go) && f.tracks[0].samples.size() == 80 && videos(e) == here); QFile::remove(out + "/again.mp4");
        restart(); setClips("x1", {}); m.lookAgain();
        CHECK(m.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/none.mp4", false) && all(m) && m.exportState().error == ERROR_FILE_CORRUPT && !m.exportState().videos && !QFile::exists(out + "/none.mp4"));
        QFile::remove(out + "/inside.mp4"); restart(); l.setFolder(d);
    }
    /* what cannot be written is said, and not tried for ever; cancelled ones leave nothing */
    CHECK(l.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/away/x.mp4", false) && all(l) && l.exportState().error == ERROR_PATH_NOT_FOUND && !l.exportState().videos);
    l.exportJoined(c, { clip(0), clip(1) }, whole_one, out + "/stop.mp4", false); l.joinStep(t); CHECK(l.joinState().percent >= 0 && l.joinState().did == "x1"); l.cancelAll(); CHECK(!l.joinState().exports && l.joinState().percent < 0 && !QFile::exists(out + "/stop.mp4") && list(out).filter(".part").isEmpty() && videos(d) == before);
    /* where the window begins: the folder of the recording; a full one of a FAT drive is followed by the next */
    CHECK(l.exportFolder(c, clip(0)) == QFileInfo(l.path(c, clip(0))).path());
    { const auto was = Library::fileSystem; const int entries = Library::folderEntries; Library::fileSystem = [](const QString &) { return QString("FAT32"); }; Library m; m.setFolder(dir + "/export-fat"); m.setOneFolder(true);
      put(m.path(c, clip(0)), 0); put(m.path(c, clip(1)), 1); m.lookAgain(); m.saved(c); const QString one = QFileInfo(m.path(c, clip(0))).path(); CHECK(one.endsWith("/1") && m.exportFolder(c, clip(0)) == one);
      Library::folderEntries = 8; CHECK(m.exportFolder(c, clip(0)) == one.left(one.size() - 1) + "2" && QDir(one.left(one.size() - 1) + "2").exists()); Library::folderEntries = entries; m.setOneFolder(false); Library::fileSystem = was; }
    restart();
}

/* What the button in the title bar tells. */
static void troubles(const QString &dir)
{
    restart(); paused = 0; cams = { camera("t1", L"One"), camera("t2", L"Two") }; const dl_camera a = cams[0], b = cams[1];
    const DWORD h = 1796450400; const QDateTime t = at(h); const auto clip = [&](int i) { return dl_clip{ h + DWORD(i) * 60, 60 }; };
    Library l; l.setFolder(dir + "/troubles"); l.refreshJobs(); const auto now = [&](const QSet<QByteArray> &closed = QSet<QByteArray>()) { l.refreshJobs(); return l.trouble(closed, t); };
    CHECK(!now().any() && !now({ "t1" }).any());
    /* a full disk, or a camera that does not open: only while something waits for it */
    paused = 1; CHECK(!now().any()); l.add(a, clip(0)); CHECK(now().paused == 1); paused = 2; CHECK(now().paused == 2 && now().any()); paused = 0; CHECK(!now().any());
    CHECK(now({ "t2" }).cameras.isEmpty() && now({ "t1", "t2" }).cameras == QVector<QByteArray>{ "t1" }); l.add(b, clip(0)); l.add(b, clip(1)); CHECK(now({ "t1", "t2" }).cameras == (QVector<QByteArray>{ "t1", "t2" }));
    queue[0].state = DL_ACTIVE; CHECK(now({ "t1" }).any()); queue[0].state = DL_DONE; CHECK(!now({ "t1" }).any());
    l.preview(a, clip(5)); queue.last().state = DL_FAILED; queue[1].state = queue[2].state = DL_DONE; paused = 1; CHECK(!now({ "t1", "t2" }).any()); paused = 0;     /* a preview is no download */
    /* what failed: until it is seen, tried again, or here; the next failure is a new one */
    l.add(a, clip(2)); l.add(a, clip(3)); queue[queue.size() - 1].state = queue[queue.size() - 2].state = DL_FAILED; CHECK(now().failed.size() == 2 && now().failed[0].clip.start == clip(3).start && now().failed[1].clip.start == clip(2).start);
    l.add(a, clip(3)); CHECK(now().failed.size() == 1 && now().failed[0].clip.start == clip(2).start); touch(l.path(a, clip(2))); l.lookAgain(); l.saved(a); CHECK(!now().any());
    finish(DL_FAILED, DL_E_NO_REPLY); CHECK(now().failed.size() == 1); l.seen(); CHECK(!now().any()); l.add(a, clip(3)); finish(DL_CANCELLED); CHECK(!now().any()); l.add(a, clip(3)); finish(DL_FAILED, DL_E_NO_REPLY); CHECK(now().failed.size() == 1); l.seen();
    /* a folder that cannot be made: looked at again after a while, or when there is another one */
    const QString file = dir + "/no-folder"; touch(file); l.setFolder(file + "/x"); int v = l.version(); CHECK(!now().any() && !l.folderThere() && l.version() != v && now().folder == file + "/x" && now().any());
    CHECK(QFile::remove(file)); l.seen(); CHECK(l.trouble({}, t.addSecs(59)).folder == file + "/x"); v = l.version(); CHECK(l.trouble({}, t.addSecs(60)).folder.isEmpty() && l.badFolder().isEmpty() && l.version() != v && QDir(file + "/x").exists());
    touch(file + "2"); l.setFolder(file + "2/x"); CHECK(!l.folderThere() && now().any()); l.setFolder(dir + "/troubles"); CHECK(!now().any() && l.folderThere());
    /* a joined video that cannot be written: said once for each reason, and again when it was well meanwhile */
    restart(); l.refreshJobs(); put(l.path(a, clip(10)), 1); put(l.path(a, clip(11)), 2); l.lookAgain(); setClips("t1", { clip(10).start, clip(11).start });
    const qint64 largest = Library::largestFile; const QString list = QFileInfo(QFileInfo(l.path(a, clip(10))).path()).path() + "/joined.txt"; CHECK(QDir().mkpath(list));      /* a folder is in the way */
    l.join(a, { clip(10), clip(11) }, { JoinAll, 0 }); const auto run = [&](const QDateTime &when) { l.joinStep(when); for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.joinState().percent >= 0); ) { l.joinStep(when); QThread::msleep(2); } };
    run(t); CHECK(l.joinState().error && now().join == l.joinState().error); l.seen(); CHECK(!now().any() && l.joinState().error); run(t.addSecs(4000)); CHECK(l.joinState().error && !now().any());
    CHECK(QDir().rmdir(list)); run(t.addSecs(90000)); CHECK(!l.joinState().waiting && !now().any()); Library::largestFile = largest;
    /* the same for one in a chosen place */
    CHECK(l.exportJoined(a, { clip(10), clip(11) }, { JoinAll, 0 }, dir + "/troubles/none/x.mp4", false)); for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.joinState().exports); ) { l.joinStep(t); QThread::msleep(2); }
    CHECK(l.exportState().error && now().exported == l.exportState().error && !now().missing); l.seen(); CHECK(!now().any() && l.exportState().error); l.forgetExport();
    CHECK(l.exportJoined(a, { clip(10), clip(11) }, { JoinAll, 0 }, dir + "/troubles/none/x.mp4", false)); for (const QElapsedTimer s = started(); s.elapsed() < 60000 && (l.joinState().exports); ) { l.joinStep(t); QThread::msleep(2); } CHECK(now().exported); l.forgetExport(); CHECK(!now().any());
    restart();
}

/* Which recordings belong to a range of hours. In a time zone where the clocks are changed, whatever that of this computer is. */
static void hours()
{
    const QByteArray zone = qgetenv("TZ"); qputenv("TZ", "EST5EDT"); _tzset();
    const auto local = [](int month, int day, int h, int m, int s) { return DWORD(QDateTime(QDate(2026, month, day), QTime(h, m, s)).toSecsSinceEpoch()); };
    const auto in = [](DWORD start, DWORD seconds, const QTime &a, const QTime &b) { Library::Offsets o = { -1, false, 0 }; return Library::inHours({ start, seconds }, a, b, o); };
    const QTime a(14, 10), b(14, 40), late(23, 50), early(0, 10);
    /* what is still being recorded at the beginning belongs to it; what only touches it does not */
    CHECK(in(local(12, 5, 14, 9, 30), 60, a, b) && in(local(12, 5, 14, 9, 1), 60, a, b) && !in(local(12, 5, 14, 9, 0), 60, a, b));
    CHECK(in(local(12, 5, 14, 10, 0), 60, a, b) && in(local(12, 5, 14, 39, 59), 60, a, b) && !in(local(12, 5, 14, 40, 0), 60, a, b) && !in(local(12, 5, 2, 20, 0), 60, a, b));
    CHECK(in(local(7, 5, 14, 20, 0), 60, a, b) && !in(local(7, 5, 13, 20, 0), 60, a, b) && !in(local(7, 5, 15, 20, 0), 60, a, b));      /* in summer too */
    /* longer than the range */
    CHECK(in(local(12, 5, 14, 9, 0), 250, a, QTime(14, 11)) && in(local(12, 5, 14, 9, 0), 61, a, a) && in(local(12, 5, 14, 10, 0), 60, a, a) && !in(local(12, 5, 14, 11, 0), 60, a, a));
    /* of unknown length: only the start counts */
    CHECK(in(local(12, 5, 14, 10, 0), 0, a, b) && !in(local(12, 5, 14, 9, 59), 0, a, b) && !in(local(12, 5, 14, 40, 0), 0, a, b));
    /* over midnight */
    CHECK(in(local(12, 5, 23, 49, 30), 60, late, early) && in(local(12, 5, 23, 59, 30), 60, late, early) && in(local(12, 5, 0, 9, 59), 60, late, early) && !in(local(12, 5, 0, 10, 0), 60, late, early) && !in(local(12, 5, 12, 0, 0), 60, late, early));
    CHECK(in(local(12, 5, 23, 55, 0), 60, late, QTime(0, 0)) && !in(local(12, 5, 0, 0, 0), 60, late, QTime(0, 0)) && in(local(12, 5, 23, 59, 30), 60, QTime(0, 0), early));
    /* 8 March: 01:59:59 is followed by 03:00:00. 1 November: 01:00 to 02:00 comes twice, and both belong to the range */
    const DWORD spring = local(3, 8, 1, 59, 59) + 1, autumn = local(11, 1, 2, 0, 0); CHECK(at(spring).time() == QTime(3, 0) && at(autumn - 7200).time() == QTime(1, 0) && at(autumn - 3600).time() == QTime(1, 0));
    CHECK(in(spring + 600, 60, QTime(3, 5), QTime(3, 20)) && !in(spring + 600, 60, QTime(2, 5), QTime(2, 20)) && !in(spring - 3000, 60, QTime(3, 5), QTime(3, 20)) && in(spring - 30, 60, QTime(3, 0), QTime(3, 20)));
    CHECK(in(autumn - 7200 + 600, 60, QTime(1, 5), QTime(1, 20)) && in(autumn - 3600 + 600, 60, QTime(1, 5), QTime(1, 20)) && !in(autumn + 600, 60, QTime(1, 5), QTime(1, 20)) && in(autumn + 600, 60, QTime(2, 5), QTime(2, 20)));
    /* between two dates: what the clock shows, everything in between, also at night */
    const auto wall = [](int month, int day, int h, int m) { return QDateTime(QDate(2026, month, day), QTime(h, m), Qt::UTC); };
    const auto period = [](DWORD start, DWORD seconds, const QDateTime &x, const QDateTime &y) { Library::Offsets o = { -1, false, 0 }; return Library::inPeriod({ start, seconds }, x, y, o); };
    const QDateTime x = wall(12, 5, 14, 10), y = wall(12, 7, 9, 0);
    CHECK(period(local(12, 5, 14, 9, 1), 60, x, y) && !period(local(12, 5, 14, 9, 0), 60, x, y) && period(local(12, 5, 14, 10, 0), 0, x, y) && !period(local(12, 5, 14, 9, 59), 0, x, y));
    CHECK(period(local(12, 6, 3, 0, 0), 60, x, y) && period(local(12, 6, 12, 0, 0), 60, x, y) && period(local(12, 7, 8, 59, 59), 60, x, y) && !period(local(12, 7, 9, 0, 0), 60, x, y));
    CHECK(!period(local(12, 4, 15, 0, 0), 60, x, y) && !period(local(12, 7, 14, 20, 0), 60, x, y));        /* the hours alone would fit */
    CHECK(period(local(12, 5, 14, 9, 0), 250, x, wall(12, 5, 14, 11)) && period(local(12, 5, 14, 9, 30), 60, x, x) && period(local(12, 5, 14, 10, 0), 60, x, x) && period(local(12, 5, 14, 9, 1), 60, x, x) && !period(local(12, 5, 14, 9, 0), 60, x, x) && !period(local(12, 5, 14, 11, 0), 60, x, x) && !period(local(12, 6, 3, 0, 0), 60, y, x) && !period(local(12, 5, 14, 0, 0), 86400 * 3, y, x));
    CHECK(period(local(7, 5, 14, 20, 0), 60, wall(7, 5, 14, 10), wall(7, 5, 14, 40)) && !period(local(7, 5, 13, 20, 0), 60, wall(7, 5, 14, 10), wall(7, 5, 14, 40)));
    CHECK(period(autumn - 7200 + 600, 60, wall(11, 1, 1, 5), wall(11, 1, 1, 20)) && period(autumn - 3600 + 600, 60, wall(11, 1, 1, 5), wall(11, 1, 1, 20)) && !period(autumn + 600, 60, wall(11, 1, 1, 5), wall(11, 1, 1, 20)));
    /* a list of many: the days in between do not disturb each other */
    { Library::Offsets o = { -1, false, 0 }; int n = 0; const qint64 from = worked(); for (int i = 15000; i > 0; i--) n += Library::inHours({ autumn + 86400 * 3 - DWORD(i) * 60, 60 }, a, b, o); CHECK(n == 10 * 30 && worked() - from < 500); }
    if (zone.isEmpty()) qunsetenv("TZ"); else qputenv("TZ", zone); _tzset();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 2) return 2;
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config");
    QDir().mkpath(dir + "/temp"); qputenv("TMP", QDir::toNativeSeparators(dir + "/temp").toLocal8Bit());
    hours();                                                    /* first: the C library keeps the difference of the summer time that it has found before */
    names(dir); savedFiles(dir); queueing(); folderChanged(dir); keptQueue(dir); automatic(); daily(); previews(dir); choices(dir); joins(dir); damagedOnes(dir); joinsInTrouble(dir); joinPlans(dir); folders(dir); past(dir); cards(dir); cardOfFiles(dir); largeCards(dir); joinsAlone(dir); exports(dir); troubles(dir);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
