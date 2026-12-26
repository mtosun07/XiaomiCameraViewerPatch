/* Checks src/compare.cpp, CameraSettings comparison support, and src/compare_window.cpp in three languages.
 * Usage: compare_test <empty folder>, with models.json and untested.json in the current one */
#include "../src/compare.h"
#include "../src/compare_window.h"
#include "../src/report.h"
#include "../src/settings_window.h"
#include "../src/version.h"
#include "../src/connect.h"
#include "../src/text.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTranslator>
#include "fake_cell.h"
#include "fake_cloud.h"
#include <cstdio>

static int fails, checks;
#define CHECK(...) do { checks++; if (!(__VA_ARGS__)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
#define U(s) QString::fromUtf8(s)

unsigned dl_cameras(dl_camera *, unsigned) { return 0; }
unsigned dl_clips(const char *, dl_clip *, unsigned) { return 0; }
unsigned dl_jobs(dl_job *, unsigned) { return 0; }
int dl_paused() { return 0; }
void dl_cancel(unsigned) {}
void dl_forget(const char *, DWORD, unsigned) {}
int dl_move(unsigned, const WCHAR *) { return 1; }
unsigned dl_add(const char *, dl_clip, const WCHAR *, int, int) { return 0; }

static BYTE cover[0x200000];
static QDateTime now(QDate(2026, 12, 7), QTime(12, 0));
template <class F> static bool wait(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(5); } return f(); }
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(10); QCoreApplication::processEvents(); } }

class AppTexts : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *s, const char *, int) const override { return strcmp(s, "Cancel") ? QString() : chinese ? U("\xE5\x8F\x96\xE6\xB6\x88") : QString("Cancel"); }
    bool chinese = false;
};

static const char C302N[] = "xiaomi.camera.c302n", C01A[] = "xiaomi.camera.c01a01", C096[] = "xiaomi.camera.096ac1", C201[] = "xiaomi.camera.c201", DH500[] = "isa.camera.500dh";
static QJsonObject loadJson(const char *name) { QFile f(name); CHECK(f.open(QIODevice::ReadOnly)); return QJsonDocument::fromJson(f.readAll()).object(); }
static void fresh() { settings().clear(); QMutexLocker l(&cloud.lock); cloud.sent.clear(); cloud.values.clear(); cloud.codes.clear(); cloud.done = cloud.code = cloud.delay = 0; cloud.silent = cloud.keeps = cloud.cuts = cloud.both = cloud.foreign = cloud.odd = cloud.deaf = false; cloud.refuses = 0; cloud.hates.clear(); cloud.then = nullptr; }
static void put(const char *id, const QJsonValue &v) { QMutexLocker l(&cloud.lock); cloud.values[id] = v; }
static int setCount() { QMutexLocker l(&cloud.lock); int n = 0; for (const Sent &r : cloud.sent) n += r.path.endsWith("/set"); return n; }
static QStringList setLines()
{
    QMutexLocker l(&cloud.lock); QStringList all;
    for (const Sent &r : cloud.sent) if (r.path.endsWith("/set")) for (const QJsonValue &v : r.params) { const QJsonObject o = v.toObject(); all << QString("%1 %2.%3=%4").arg(o.value("did").toString()).arg(o.value("siid").toInt()).arg(o.value("piid").toInt()).arg(o.value("value").toVariant().toString()); }
    return all;
}
static QByteArray onDisk() { QFile f(settings().fileName()); return f.open(QIODevice::ReadOnly) ? f.readAll().replace("\r\n", "\n") : QByteArray(); }

static QMap<QString, QJsonValue> c302nStart()
{
    return {
        { "2.1", true }, { "2.3", 0 }, { "2.4", 0 }, { "2.5", true }, { "2.7", false }, { "2.9", false },
        { "2.11", 2 }, { "3.1", 0 }, { "3.2", 1000 }, { "3.3", 500 }, { "3.4", 500 }, { "3.5", true },
        { "4.1", true }, { "5.1", true }, { "5.2", 5 }, { "5.3", 1 }, { "5.4", "08:00:00" }, { "5.5", "20:00:00" }
    };
}

/* ---- 1. Pure Compare logic (no window, no cloud) ---- */

static void compareLogic(const QHash<QString, Model> &all)
{
    const Model c302n = all.value(C302N);
    const QMap<QString, QJsonValue> start = c302nStart();

    /* invalid starts: unknown property, readOnly, unlisted value */
    CHECK(!Compare(c302n, c302n, "9.9", start).valid());
    CHECK(!Compare(c302n, c302n, "3.1", start).valid());
    { auto bad = start; bad["2.3"] = 9; CHECK(!Compare(c302n, c302n, "2.3", bad).valid()); }

    /* stability ignores card space changes, catches writable changes */
    {
        auto b = start; b["3.3"] = 499; b["3.4"] = 501; CHECK(Compare::stable(c302n, start, b));
        b["2.5"] = false; CHECK(!Compare::stable(c302n, start, b));
    }

    /* right choice (night_vision: 0=off, 1=on, 2=auto; starts at 0=off -> guessed first, re-asked BEFORE last non-closing) */
    {
        Compare c(c302n, c302n, "2.3", start);
        CHECK(c.valid() && c.current() == QVariant("off") && c.stepCount() == 3);
        auto s = start;
        CHECK(c.record(s) == Compare::Next && c.stepCount() == 4);       /* step 1 unchanged -> scheduled re-ask */
        const QVariant second = c.current(); CHECK(second != QVariant("off"));
        s["2.3"] = second == QVariant("auto") ? 2 : 1; CHECK(c.record(s) == Compare::Next);
        CHECK(c.current() == QVariant("off"));                          /* re-asked BEFORE last non-closing option so off is never last */
        s["2.3"] = 0; CHECK(c.record(s) == Compare::Next);
        const QVariant last = c.current(); CHECK(last != QVariant("off") && last != second);
        s["2.3"] = last == QVariant("auto") ? 2 : 1; CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Right && r.complete && r.toRestore == QMap<QString, QJsonValue>({ { "2.3", 0 } }));
        CHECK(c.verify(QVariant("off")) && !c.verify(QVariant("on")) && !c.verify(QVariant()));
        CHECK(c.finalCorrection(true).compared && !c.finalCorrection(false).compared);
    }

    /* inverted choice (c302n card_recording doubt=true: listed 0=always,1=motion,2=never; real 0=never,1=motion,2=always) */
    {
        Compare c(c302n, c302n, "2.11", start);
        CHECK(c.valid() && c.current() == QVariant("never"));           /* doubt -> no guess, closing option first, not last */
        auto s = start;                                                 /* starts at 2 (really always) */
        const QMap<QString, int> real = { { "never", 0 }, { "motion", 1 }, { "always", 2 } };
        while (!c.finished()) { s["2.11"] = real[c.current().toString()]; const auto st = c.record(s); CHECK(st == Compare::Next || st == Compare::Done); }
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Different && r.complete && r.toRestore.value("2.11") == QJsonValue(2));
        CHECK(r.correction.name == "card_recording" && r.correction.choices == (QVector<QPair<QString, qint64>>{ { "never", 0 }, { "motion", 1 }, { "always", 2 } }));
        CHECK(c.verify(QVariant("always")) && !c.verify(QVariant("never")) && c.finalCorrection(true).compared);
    }

    /* 3-way shifted choice (c01a01 card_recording: listed 0=always,1=motion,2=never; real 0=never,1=always,2=motion) */
    {
        const Model m = all.value(C01A);
        QMap<QString, QJsonValue> s = { { "2.1", true }, { "2.3", 0 }, { "2.7", 1 }, { "2.9", true } };
        Compare c(m, m, "2.7", s);
        const QMap<QString, int> real = { { "never", 0 }, { "always", 1 }, { "motion", 2 } };
        while (!c.finished()) { s["2.7"] = real[c.current().toString()]; c.record(s); }
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Different && r.complete && r.correction.choices == (QVector<QPair<QString, qint64>>{ { "never", 0 }, { "always", 1 }, { "motion", 2 } }));
        CHECK(c.verify(QVariant("always")) && !c.verify(QVariant("motion")));
    }

    /* inverted Bool */
    {
        auto s = start; Compare c(c302n, c302n, "2.5", s);              /* guessed true; real camera has On=false, Off=true */
        CHECK(c.current() == QVariant(true));
        s["2.5"] = false; CHECK(c.record(s) == Compare::Next);          /* changed at once */
        CHECK(c.current() == QVariant(false));
        s["2.5"] = true; CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Different && r.complete && r.correction.inverted && r.toRestore.value("2.5") == QJsonValue(true));
        CHECK(c.verify(QVariant(false)) && !c.verify(QVariant(true)));  /* initial raw=true means Off under inverted mapping */
    }

    /* swapped Bools starting with the SAME value (2.5=true, 2.7=true) */
    {
        auto s = start; s["2.5"] = true; s["2.7"] = true;
        Compare c(c302n, c302n, "2.5", s);
        CHECK(c.current() == QVariant(true));
        CHECK(c.record(s) == Compare::Next);                            /* unchanged on step 1 -> re-ask */
        CHECK(c.current() == QVariant(false));
        s["2.7"] = false; CHECK(c.record(s) == Compare::Next);          /* 2.7 has changed instead of 2.5 */
        CHECK(c.current() == QVariant(true));
        s["2.7"] = true; CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Swap && r.other == "2.7" && r.complete && r.toRestore == QMap<QString, QJsonValue>({ { "2.7", true } }));
        const Correction cor = c.finalCorrection(true);
        CHECK(cor.kind == Correction::Swap && cor.with == "2.7" && !cor.compared && cor.withCompared);
        /* verify Corrections puts Compared ONLY on 2.7 (time_stamp) and Untested on 2.5 (low_light_colour) */
        Corrections cols(all); CHECK(cols.set(C302N, "2.5", cor));
        CHECK(cols.model(C302N)->property("2.7")->name == "time_stamp" && cols.model(C302N)->property("2.7")->standing == Setting::Compared);
        CHECK(cols.model(C302N)->property("2.5")->name == "low_light_colour" && cols.model(C302N)->property("2.5")->standing == Setting::Untested);
    }

    /* swapped Times (5.4 and 5.5) */
    {
        auto s = start; Compare c(c302n, c302n, "5.4", s);
        CHECK(c.valid() && c.stepCount() == 1);
        s["5.5"] = c.current().toString(); CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Swap && r.other == "5.5" && r.toRestore.value("5.5") == QJsonValue("20:00:00"));
        CHECK(c.verify(QVariant("20:00:00")) && !c.verify(QVariant("08:00:00")));
    }

    /* Number setting (motion_interval 5.2): right */
    {
        auto s = start; Compare c(c302n, c302n, "5.2", s);
        CHECK(c.valid() && c.stepCount() == 1 && c.current().toLongLong() != 5);
        CHECK(c.record(s) == Compare::NoChange);                        /* number expects a change */
        s["5.2"] = c.current().toLongLong(); CHECK(c.record(s) == Compare::Done);
        CHECK(c.result().outcome == Compare::Right && c.verify(QVariant(5ll)) && !c.verify(c.current()));
    }

    /* Different type changed instead of target -> Unclear (never Swap across types) */
    {
        auto s = start; Compare c(c302n, c302n, "2.5", s);
        c.record(s);
        s["2.3"] = 1; c.record(s);
        s["2.3"] = 2; CHECK(c.record(s) == Compare::Done && c.result().outcome == Compare::Unclear);
    }

    /* Useless setting (nothing changes) */
    {
        auto s = start; Compare c(c302n, c302n, "2.7", s);
        CHECK(c.record(s) == Compare::Next);                            /* step 1 unchanged -> re-asked */
        CHECK(c.record(s) == Compare::NoChange);
        CHECK(c.acceptNoChange(s) == Compare::Next);
        CHECK(c.record(s) == Compare::NoChange);
        CHECK(c.acceptNoChange(s) == Compare::Done);
        CHECK(c.result().outcome == Compare::Useless && c.result().toRestore.isEmpty() && !c.finalCorrection(true).compared);
    }

    /* Two properties change together: with target -> target wins + alsoChanged + both restored; without target -> Unclear + both restored */
    {
        auto s = start; Compare c(c302n, c302n, "2.5", s);
        c.record(s);
        s["2.5"] = false; s["2.7"] = true; c.record(s);
        s["2.5"] = true; s["2.7"] = false; CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Right && r.alsoChanged == QStringList("2.7") && r.toRestore.contains("2.5") && r.toRestore.contains("2.7"));
    }
    {
        auto s = start; Compare c(c302n, c302n, "2.5", s);
        c.record(s);
        s["2.7"] = true; s["2.9"] = true; c.record(s);
        s["2.7"] = false; s["2.9"] = false; CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Unclear && r.toRestore.contains("2.7") && r.toRestore.contains("2.9"));
    }

    /* Every value arrives one step late: the last question shows it, and nothing counts as compared. */
    {
        /* card_recording of c302n is asked as never, always, never, motion, and starts at 2, which is "always". The camera
         * gives 2 (no change), 0, 1 and 2. */
        auto s = start; Compare c(c302n, c302n, "2.11", s);
        CHECK(c.current() == QVariant("never")); CHECK(c.record(s) == Compare::Next);
        CHECK(c.current() == QVariant("always")); s["2.11"] = 0; CHECK(c.record(s) == Compare::Next);
        CHECK(c.current() == QVariant("never")); s["2.11"] = 1; CHECK(c.record(s) == Compare::Next);
        CHECK(c.current() == QVariant("motion")); s["2.11"] = 2; CHECK(c.record(s) == Compare::Done);
        const Compare::Result r = c.result();
        /* The last value is the first one again. It is written all the same, because the camera can be about to change. */
        CHECK(r.toRestore.value("2.11") == QJsonValue(2));
        /* 2 was found to be "motion", but the Mi Home app shows "always". */
        CHECK(!c.verify(QVariant("always")) && !c.finalCorrection(false).compared);
    }

    /* Duplicate value for two choices -> RepeatPair once, then succeeds when corrected; fails as Unclear if still duplicate */
    {
        auto s = start; Compare c(c302n, c302n, "2.11", s);
        s["2.11"] = 0; c.record(s);                                     /* never -> 0 */
        s["2.11"] = 1; c.record(s);                                     /* motion -> 1 */
        /* always -> 0, as never */
        s["2.11"] = 0; CHECK(c.record(s) == Compare::RepeatPair);
        /* never and always are asked once more */
        s["2.11"] = 2; c.record(s);                                     /* never -> 2 */
        s["2.11"] = 0; CHECK(c.record(s) == Compare::Done);
        CHECK(c.result().outcome == Compare::Different && !c.result().complete && !c.finalCorrection(true).compared);
    }
    {
        auto s = start; Compare c(c302n, c302n, "2.11", s);
        s["2.11"] = 0; c.record(s);
        s["2.11"] = 1; c.record(s);
        s["2.11"] = 0; CHECK(c.record(s) == Compare::RepeatPair);
        s["2.11"] = 1; c.record(s);
        s["2.11"] = 1; CHECK(c.record(s) == Compare::NoChange);
        CHECK(c.acceptNoChange(s) == Compare::Done && c.result().outcome == Compare::Unclear);
    }

    /* Missing choice ("There is no such choice") -> Different, complete=false, saved as by_hand (NOT compared) */
    {
        auto s = start; Compare c(c302n, c302n, "2.11", s);
        s["2.11"] = 0; c.record(s);                                     /* never -> 0 */
        CHECK(c.markMissing() == Compare::Next);                        /* always missing */
        s["2.11"] = 1; CHECK(c.record(s) == Compare::Done);             /* motion -> 1 */
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Different && !r.complete && !c.finalCorrection(true).compared);
        CHECK(r.correction.choices == (QVector<QPair<QString, qint64>>{ { "never", 0 }, { "motion", 1 } }));
    }

    /* Initial value is in "other" (096ac1 card_recording=3) -> starts, maps 0/1/2, restores 3, verifies "Something else" */
    {
        const Model m = all.value(C096);
        QMap<QString, QJsonValue> s = { { "2.1", true }, { "2.3", 0 }, { "2.5", true }, { "2.11", 3 } };
        Compare c(m, m, "2.11", s);
        CHECK(c.valid() && c.current() == QVariant("never"));
        s["2.11"] = 2; c.record(s);                                     /* never -> 2 */
        s["2.11"] = 0; c.record(s);                                     /* always -> 0 */
        s["2.11"] = 1; CHECK(c.record(s) == Compare::Done);             /* motion -> 1 */
        const Compare::Result r = c.result();
        CHECK(r.outcome == Compare::Right && r.complete && r.initialWasOther && r.toRestore.value("2.11") == QJsonValue(3));
        CHECK(c.verify(QVariant()) && !c.verify(QVariant("always")) && c.finalCorrection(true).compared);
    }
    /* Returning an "other" or unlisted number during comparison -> UnlistedValue */
    {
        const Model m = all.value(C096);
        QMap<QString, QJsonValue> s = { { "2.1", true }, { "2.3", 0 }, { "2.5", true }, { "2.11", 0 } };
        Compare c(m, m, "2.11", s);
        s["2.11"] = 3; c.record(s);                                     /* 3 is only in "other", not a choice */
        s["2.11"] = 1; c.record(s);
        s["2.11"] = 2; CHECK(c.record(s) == Compare::Done);
        CHECK(c.result().outcome == Compare::UnlistedValue && c.result().unlisted == QJsonValue(3));
    }
}

/* ---- 2. CameraSettings comparison snapshot & restore ---- */

static void cameraCompareCore(const QJsonObject &models, const QJsonObject &untested)
{
    fresh();
    FakeCell a("11", "Ahir", 2); a.cam.model = C302N;
    const QMap<QString, QJsonValue> base = c302nStart();
    for (auto it = base.constBegin(); it != base.constEnd(); ++it) put((QString("11/") + it.key()).toUtf8(), it.value());
    CameraSettings s(models, nullptr, untested);
    auto settle = [&] { QCoreApplication::processEvents(); CHECK(wait([&] { return !s.busy(); }, 60000)); };
    auto step = [&](int sec = 0) { now = now.addSecs(sec); s.step(); settle(); };

    s.understand(C302N); s.read("11"); settle();
    /* A trial of 2.1 (power): there is an old value already, and the countdown to it runs. */
    CHECK(s.want("11", "power", false)); settle(); step(2); step(3); step(5);
    CHECK(s.trial("11", "power").seconds == 50 && onDisk().contains("\n11\\before\\2.1=sent true false\n"));

    /* beginCompare() stores the old value of every writable property, keeps the one of 2.1 and stops the countdown */
    CHECK(s.beginCompare("11", "2.11"));
    CHECK(s.trying("11") && s.trial("11", "power").seconds == -1);
    const QByteArray disk = onDisk();
    CHECK(disk.contains("\n11\\before\\2.1=sent true false\n"));        /* preserved */
    CHECK(disk.contains("\n11\\before\\2.11=held 2 2\n") && disk.contains("\n11\\before\\2.3=held 0 0\n") && !disk.contains("\\before\\3.1="));
    /* countdown no longer fires after 100 s */
    const int setsBefore = setCount(); step(100); CHECK(setCount() == setsBefore);

    /* restore refuses unlisted property or value */
    CHECK(!s.restore("11", { { "9.9", true } }) && !s.restore("11", { { "3.1", 1 } }) && !s.restore("11", { { "2.3", 9 } }));

    /* simulate Mi Home changing 2.11 and 2.7; reading in the middle of a comparison does not drop the untouched lines */
    put("11/2.11", 0); put("11/2.7", true);
    s.read("11"); settle(); settings().sync();
    CHECK(onDisk().contains("\n11\\before\\2.3=held 0 0\n") && onDisk().contains("\n11\\before\\2.5=held true true\n"));
    { QMutexLocker l(&cloud.lock); cloud.sent.clear(); }
    CHECK(s.restore("11", { { "2.11", 2 }, { "2.7", false } }) && s.restoreState("11").state == CameraSettings::Restore::Running);
    settle();
    { QStringList sl = setLines(); sl.sort(); CHECK(sl == QStringList({ "11 2.11=2", "11 2.7=false" })); }
    step(2);
    CHECK(s.restoreState("11").state == CameraSettings::Restore::Done);
    /* endCompare drops untouched held lines, keeps pre-existing 2.1 trial before */
    s.endCompare("11");
    CHECK(!s.trying("11") && s.trial("11", "power").before == QJsonValue(true));
    CHECK(!onDisk().contains("\\before\\2.3=") && !onDisk().contains("\\before\\2.11=") && onDisk().contains("\n11\\before\\2.1=sent true false\n"));
    s.keep("11", "power");

    /* Crash / cancel mid-comparison: changed property stays exposed as Unfinished with Go back */
    CHECK(s.beginCompare("11", "2.3"));
    put("11/2.3", 1); s.read("11"); settle();
    s.endCompare("11");
    CHECK(s.trial("11", "night_vision").state == CameraSettings::Trial::Unfinished && s.trial("11", "night_vision").before == QJsonValue(0));
    CHECK(!onDisk().contains("\\before\\2.5="));                        /* untouched was dropped */
    CHECK(s.goBack("11", "night_vision")); settle(); step(2); CHECK(!s.tried("11"));

    /* Read-only disk prevents beginCompare and leaves no partial before lines */
    settings().sync(); const std::wstring fn = settings().fileName().toStdWString();
    CHECK(SetFileAttributesW(fn.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(!s.beginCompare("11", "2.3") && !s.trying("11"));
    SetFileAttributesW(fn.c_str(), FILE_ATTRIBUTE_NORMAL); settings().sync();

    /* Restore failure when camera refuses / goes offline */
    CHECK(s.beginCompare("11", "2.3"));
    put("11/2.3", 1); { QMutexLocker l(&cloud.lock); cloud.keeps = true; }
    CHECK(s.restore("11", { { "2.3", 0 } })); settle(); step(2); step(3); step(5);
    CHECK(s.restoreState("11").state == CameraSettings::Restore::Failed && s.restoreState("11").problem == CameraSettings::NotTaken);
    { QMutexLocker l(&cloud.lock); cloud.keeps = false; }
    s.endCompare("11");
    CHECK(s.trial("11", "night_vision").state == CameraSettings::Trial::Unfinished);
    s.keep("11", "night_vision");
    s.stop();
}

/* ---- 3. CompareWindow + SettingsWindow UI tests in 3 languages ---- */

static void fitsDialog(QDialog *d, const char *tag)
{
    QCoreApplication::processEvents(); QCoreApplication::processEvents();
    for (QWidget *x : d->findChildren<QWidget *>()) {
        if (!x->isVisible()) continue;
        const QLabel *l = qobject_cast<QLabel *>(x);
        if (l && l->text().isEmpty()) continue;
        const bool good = l && l->wordWrap() ? l->height() >= l->heightForWidth(l->width()) && l->width() >= l->fontMetrics().horizontalAdvance("MMMM")
            : l || qobject_cast<QAbstractButton *>(x) || qobject_cast<QComboBox *>(x) ? x->width() >= x->sizeHint().width() : true;
        if (!good) printf("%s: %s \"%s\" %dx%d (hint %dx%d)\n", tag, x->metaObject()->className(), l ? l->text().toUtf8().constData() : "", x->width(), x->height(), x->sizeHint().width(), x->sizeHint().height());
        CHECK(good);
    }
}

static void compareWindowUi(const QJsonObject &models, const QJsonObject &untested, AppTexts &texts)
{
    fresh();
    Library library; Connector connector(&library, qApp);
    FakeCell a("71", "Ahir", 2); a.cam.model = C302N;
    FakeCell b("72", "Balkon", 2); b.cam.model = C201;
    FakeCell c("73", "Cati", 2); c.cam.model = DH500;
    const QMap<QString, QJsonValue> base = c302nStart();
    for (auto it = base.constBegin(); it != base.constEnd(); ++it) {
        put((QString("71/") + it.key()).toUtf8(), it.value());
        put((QString("72/") + it.key()).toUtf8(), it.value());
        put((QString("73/") + it.key()).toUtf8(), it.value());
    }
    put("73/2.7", 2); put("73/2.2", 0); put("73/2.4", true); put("73/2.8", false); put("73/2.9", false); put("73/2.10", false); put("73/3.1", true); put("73/4.1", 0); put("73/4.2", 1000); put("73/4.3", 500); put("73/4.4", 500);

    CameraSettings s(models, nullptr, untested);
    connector.step(now);
    auto settle = [&] { QCoreApplication::processEvents(); CHECK(wait([&] { return !s.busy(); }, 60000)); };
    auto step = [&](int sec = 0) { now = now.addSecs(sec); s.step(); settle(); };
    s.read("71"); settle(); s.read("72"); settle(); s.read("73"); settle();

    /* Check SettingsWindow inline buttons & right-click menu on untested vs tested */
    QWidget *sw = settings_window(&library, &s);
    sw->show(); QApplication::setActiveWindow(sw); pause(250); settle(); pause(250);
    auto rowOf = [&](const char *name) { return sw->findChild<QScrollArea *>()->widget()->findChild<QWidget *>(QString("row_") + name); };
    auto btnOf = [&](const char *rowName, const char *obj) { QWidget *r = rowOf(rowName); CHECK(r != nullptr); return r ? r->findChild<QPushButton *>(obj) : nullptr; };
    CHECK(btnOf("time_stamp", "compare")->isVisible() && btnOf("time_stamp", "compare")->text() == U("Kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1r..."));
    CHECK(btnOf("card_recording", "compare")->isVisible() && btnOf("card_recording", "compare")->text() == U("Kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1r..."));
    /* Tested model: no inline Compare button */
    sw->findChild<QListWidget *>("cameras")->setCurrentRow(1); QCoreApplication::processEvents(); settle(); pause(250);
    CHECK(!btnOf("time_stamp", "compare")->isVisible());
    sw->findChild<QListWidget *>("cameras")->setCurrentRow(0); QCoreApplication::processEvents(); settle(); pause(250);

    /* End-to-end CompareWindow on Doubtful card_recording (inverted real camera: 0=never, 1=motion, 2=always) */
    {
        { QMutexLocker l(&cloud.lock); cloud.sent.clear(); }
        QDialog *d = compare_window(&library, &s, "71", "2.11", sw);
        d->show(); QCoreApplication::processEvents();
        /* Warning before starting card_recording */
        CHECK(d->findChild<QPushButton *>("start")->isVisible() && d->findChild<QLabel *>("prompt")->text().contains(U("k\xC4\xB1sa s\xC3\xBCre")));
        d->findChild<QPushButton *>("start")->click();
        CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        CHECK(setCount() == 0);                                         /* nothing is written at the start */

        const QMap<QString, int> real = { { U("Kapal\xC4\xB1"), 0 }, { U("Yaln\xC4\xB1zca hareket olunca"), 1 }, { U("S\xC3\xBCrekli"), 2 } };
        /* The value changes between the first two readings, so there has to be a third one. */
        const int rcBefore = s.readCount("71");
        QString target = d->findChild<QLabel *>("target")->text();
        CHECK(real.contains(target));
        put("71/2.11", 1);                                              /* transient value first */
        d->findChild<QPushButton *>("done")->click();
        CHECK(wait([&] { return s.readCount("71") > rcBefore; }));      /* wait until ReadStep1 has actually read 1 */
        put("71/2.11", real[target]);                                   /* before the second reading */
        CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        CHECK(setCount() == 0 && s.readCount("71") - rcBefore >= 3);

        /* Remaining steps */
        while (d->findChild<QPushButton *>("done")->isVisible()) {
            target = d->findChild<QLabel *>("target")->text();
            put("71/2.11", real[target]);
            d->findChild<QPushButton *>("done")->click();
            CHECK(wait([&] { return !d->findChild<QPushButton *>("done")->isVisible() || d->findChild<QPushButton *>("done")->isEnabled(); }));
            if (d->findChild<QPushButton *>("done")->isVisible()) CHECK(setCount() == 0);
        }
        /* Only the first value is written. */
        CHECK(wait([&] { return s.restoreState("71").state == CameraSettings::Restore::Running && setCount() >= 1; }));
        settle(); step(2);
        CHECK(wait([&] { return d->findChild<QWidget *>("verify_box")->isVisible(); }));
        CHECK(setLines() == QStringList("71 2.11=2"));
        /* Pick "Sürekli" (Always, which is raw 2 under real mapping!) */
        bool clicked = false;
        for (QPushButton *opt : d->findChild<QWidget *>("verify_box")->findChildren<QPushButton *>()) {
            if (opt->text() == U("S\xC3\xBCrekli")) { opt->click(); clicked = true; break; }
        }
        CHECK(clicked && d->findChild<QPushButton *>("save")->isVisible());
        d->findChild<QPushButton *>("save")->click();
        CHECK(d->result() == QDialog::Accepted);
        delete d;
        settle(); pause(250);
        /* card_recording is free now, with the meaning that was found. */
        const Setting *cr = s.model("71")->property("2.11");
        CHECK(cr->lock == Setting::Free && cr->standing == Setting::Compared && cr->toCamera("always") == QJsonValue(2) && cr->toCamera("never") == QJsonValue(0));
    }

    /* Delayed/mismatched reverse verification on Different (inverted) -> red error, no Save button, nothing saved */
    {
        QDialog *d = compare_window(&library, &s, "71", "2.5", sw);
        d->show();
        CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        /* On and off are exchanged. */
        put("71/2.5", false); d->findChild<QPushButton *>("done")->click();
        CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isEnabled(); }));
        put("71/2.5", true); d->findChild<QPushButton *>("done")->click();
        CHECK(wait([&] { return !d->findChild<QPushButton *>("done")->isVisible(); }));
        CHECK(wait([&] { return s.restoreState("71").state == CameraSettings::Restore::Running; }));
        settle(); step(2);
        CHECK(wait([&] { return d->findChild<QWidget *>("verify_box")->isVisible(); }));
        /* The first value was found to be "off", so "on" does not match. */
        for (QPushButton *opt : d->findChild<QWidget *>("verify_box")->findChildren<QPushButton *>()) {
            if (opt->text() == U("A\xC3\xA7\xC4\xB1k")) { opt->click(); break; }
        }
        CHECK(!d->findChild<QPushButton *>("save")->isVisible() && d->findChild<QPushButton *>("retry")->isVisible() && !s.model("71")->property("2.5")->inverted && s.model("71")->property("2.5")->standing == Setting::Untested);
        d->reject(); delete d;
    }

    /* Manual "Correct by hand" page: Bool invert, Choice validation, Swap, Unlisted displacement, Useless + locked "Compare again" */
    {
        /* 1) Invert time_stamp by hand -> Untested (not Compared) */
        QDialog *d = compare_window(&library, &s, "71", "2.5", sw);
        d->show(); CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        d->findChild<QPushButton *>("manual_btn")->click();
        CHECK(d->findChild<QCheckBox *>("manual_inverted")->isVisible());
        d->findChild<QCheckBox *>("manual_inverted")->setChecked(true);
        d->findChild<QPushButton *>("manual_save")->click();
        CHECK(d->result() == QDialog::Accepted && s.model("71")->property("2.5")->inverted && s.model("71")->property("2.5")->standing == Setting::Untested);
        delete d; settle();

        /* 2) Choice duplicate meaning validation + valid save */
        d = compare_window(&library, &s, "71", "2.3", sw);
        d->show(); CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        d->findChild<QPushButton *>("manual_btn")->click();
        QComboBox *c0 = d->findChild<QComboBox *>("choice_0"), *c1 = d->findChild<QComboBox *>("choice_1");
        CHECK(c0 && c1);
        c0->setCurrentIndex(c0->findData("on")); c1->setCurrentIndex(c1->findData("on"));
        d->findChild<QPushButton *>("manual_save")->click();
        CHECK(d->result() != QDialog::Accepted && d->findChild<QLabel *>("manual_error")->isVisible() && d->findChild<QLabel *>("manual_error")->text() == U("\xC4\xB0ki say\xC4\xB1 ayn\xC4\xB1 anlam\xC4\xB1 ta\xC5\x9F\xC4\xB1yamaz."));
        c1->setCurrentIndex(c1->findData("off"));
        d->findChild<QPushButton *>("manual_save")->click();
        CHECK(d->result() == QDialog::Accepted && s.model("71")->property("2.3")->toCamera("on") == QJsonValue(0));
        delete d; settle();

        /* 3) Rename to another setting with Exchange unchecked -> displaces other to Unlisted */
        d = compare_window(&library, &s, "71", "2.7", sw);
        d->show(); CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        d->findChild<QPushButton *>("manual_btn")->click();
        d->findChild<QRadioButton *>("manual_other")->click();
        QComboBox *nm = d->findChild<QComboBox *>("manual_name");
        nm->setCurrentIndex(nm->findData("tracking"));
        CHECK(d->findChild<QCheckBox *>("manual_swap")->isVisible() && d->findChild<QCheckBox *>("manual_swap")->isChecked());
        d->findChild<QCheckBox *>("manual_swap")->setChecked(false);
        d->findChild<QPushButton *>("manual_save")->click();
        CHECK(d->result() == QDialog::Accepted && s.model("71")->property("2.7")->name == "tracking" && s.model("71")->property("2.9")->lock == Setting::Unlisted);
        delete d; settle(); pause(250);
        /* Locked Unlisted row shows "Yeniden karşılaştır" ("Compare again") */
        CHECK(btnOf("2.9", "compare")->isVisible() && btnOf("2.9", "compare")->text() == U("Yeniden kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1r"));

        /* 4) Clean up corrections and verify 3-language fit on 6-choice night_vision (500dh) */
        s.uncorrect(C302N); settle();
        for (const char *lang : { "tr", "en", "zh" }) {
            text_set_turkish(*lang == 't'); texts.chinese = *lang == 'z'; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents();
            QDialog *m = compare_window(&library, &s, "73", "2.3", sw);
            m->show();
            CHECK(wait([&] { return m->findChild<QPushButton *>("done")->isVisible() && m->findChild<QPushButton *>("done")->isEnabled(); }));
            fitsDialog(m, (QString(lang) + "-step").toUtf8());
            /* All six choices, up to the last question with its seven buttons. */
            const QMap<QString, int> nv = { { "auto", 2 }, { "auto_colour", 3 }, { "smart_colour", 5 }, { "on", 1 }, { "on_colour", 4 }, { "off", 0 } };
            int safety = 0;
            while (m->findChild<QPushButton *>("done")->isVisible() && ++safety < 12) {
                const QString cur = m->findChild<QLabel *>("target")->text();
                int val = 0;
                for (auto it = nv.constBegin(); it != nv.constEnd(); ++it) if (setting_value_text("night_vision", it.key()) == cur) val = it.value();
                put("73/2.3", val);
                m->findChild<QPushButton *>("done")->click();
                CHECK(wait([&] { return !m->findChild<QPushButton *>("done")->isVisible() || m->findChild<QPushButton *>("done")->isEnabled(); }));
            }
            CHECK(wait([&] { return s.restoreState("73").state == CameraSettings::Restore::Running; }));
            settle(); step(2);
            CHECK(wait([&] { return m->findChild<QWidget *>("verify_box")->isVisible(); }));
            fitsDialog(m, (QString(lang) + "-verify").toUtf8());
            m->findChild<QPushButton *>("manual_btn")->click();
            fitsDialog(m, (QString(lang) + "-manual").toUtf8());
            m->reject(); delete m;
        }
        text_set_turkish(true); texts.chinese = false; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents();
    }

    /* The settings window can be deleted while the comparison is open. */
    {
        QDialog *d = compare_window(&library, &s, "71", "2.5", sw);
        d->show(); CHECK(wait([&] { return d->findChild<QPushButton *>("done")->isVisible() && d->findChild<QPushButton *>("done")->isEnabled(); }));
        CHECK(s.trying("71"));
        delete sw; sw = nullptr;
        CHECK(!s.trying("71"));
    }
    s.stop();
}

/* ---- 4. What stays behind: interrupted comparisons, incomplete readings, both halves of a swap ---- */

static void compareEnds(const QJsonObject &models, const QJsonObject &untested, AppTexts &texts)
{
    const QHash<QString, Model> all = models_read(models, untested);

    /* The start value has no word (096ac1: 3), so the first step has to change something. Without a change it is asked again; else every
     * later value could be taken for that of the step before, and the last question could not show it. */
    {
        const Model m = all.value(C096);
        QMap<QString, QJsonValue> s = { { "2.1", true }, { "2.3", 0 }, { "2.5", true }, { "2.11", 3 } };
        Compare c(m, m, "2.11", s);
        CHECK(c.record(s) == Compare::NoChange && c.stepNumber() == 1 && c.stepCount() == 3);
        s["2.11"] = 2; CHECK(c.record(s) == Compare::Next && c.stepNumber() == 2);
    }

    /* A step without a change is no proof, even if every option ends up with a number of its own. */
    {
        const Model m = all.value(C302N); auto s = c302nStart();
        Compare c(m, m, "2.11", s);
        CHECK(c.record(s) == Compare::Next && c.record(s) == Compare::NoChange && c.acceptNoChange(s) == Compare::Next);
        s["2.11"] = 0; CHECK(c.record(s) == Compare::Next); s["2.11"] = 1; CHECK(c.record(s) == Compare::Done);
        CHECK(c.result().outcome == Compare::Unclear && !c.finalCorrection(true).compared && c.result().toRestore.value("2.11") == QJsonValue(2));
    }

    /* Two options are repeated: the one that turns the setting off comes first. The result does not count as compared. */
    {
        const Model m = all.value(C302N); auto s = c302nStart(); s["2.3"] = 1;
        Compare c(m, m, "2.3", s);
        CHECK(c.current() == QVariant("on") && c.firstUnchanged(s) && c.record(s) == Compare::Next && !c.firstUnchanged(s));
        while (c.stepNumber() < 4) { s["2.3"] = c.current() == QVariant("off") ? 0 : 2; CHECK(c.record(s) == Compare::Next); }
        CHECK(c.current() == QVariant("on")); s["2.3"] = 0; CHECK(c.record(s) == Compare::RepeatPair && c.current() == QVariant("off"));
        s["2.3"] = 1; CHECK(c.record(s) == Compare::Next && c.current() == QVariant("on"));
        s["2.3"] = 0; CHECK(c.record(s) == Compare::Done);
        CHECK(c.result().outcome == Compare::Different && !c.finalCorrection(true).compared);
    }

    /* After a swap the other half can be compared, too, and the first one keeps its mark. By hand takes only its own mark away. */
    {
        Corrections cols(all);
        Correction swap; swap.kind = Correction::Swap; swap.with = "2.7"; swap.withCompared = true;
        CHECK(cols.set(C302N, "2.5", swap));
        Correction half; half.kind = Correction::Meaning; half.name = "low_light_colour"; half.compared = true;
        CHECK(cols.set(C302N, "2.5", half));
        const auto standing = [&](const char *id) { return cols.model(C302N)->property(id)->standing; };
        CHECK(cols.model(C302N)->property("2.5")->name == "low_light_colour" && standing("2.5") == Setting::Compared);
        CHECK(cols.model(C302N)->property("2.7")->name == "time_stamp" && standing("2.7") == Setting::Compared);
        half.name = "time_stamp"; half.compared = false;
        CHECK(cols.set(C302N, "2.7", half) && standing("2.7") == Setting::Untested && standing("2.5") == Setting::Compared);
        /* another meaning than that of the swap would leave two settings with one name */
        half.name = "low_light_colour"; half.inverted = true;
        CHECK(!cols.set(C302N, "2.5", half) && cols.model(C302N)->property("2.7")->name == "time_stamp" && !cols.model(C302N)->property("2.5")->inverted);
    }
    /* A swap that was made with another definition: the user can say that the new one is right. */
    {
        settings().setValue(QString("correction/%1/2.5").arg(C302N), "swap 2.7 / untested hdr low_light_colour / by_hand by_hand");
        Corrections cols(all); CHECK(cols.model(C302N)->property("2.5")->lock == Setting::Outdated);
        Correction right; right.kind = Correction::Meaning; right.name = "time_stamp"; right.compared = true;
        CHECK(cols.set(C302N, "2.5", right) && cols.model(C302N)->property("2.5")->lock == Setting::Free && cols.model(C302N)->property("2.5")->standing == Setting::Compared && cols.model(C302N)->property("2.7")->name == "low_light_colour");
    }

    fresh();
    Library library; Connector connector(&library, qApp);
    FakeCell a("81", "Ahir", 2); a.cam.model = C302N;
    FakeCell b("82", "Balkon", 2); b.cam.model = C201;
    const QMap<QString, QJsonValue> base = c302nStart();
    for (auto it = base.constBegin(); it != base.constEnd(); ++it) { put((QString("81/") + it.key()).toUtf8(), it.value()); put((QString("82/") + it.key()).toUtf8(), it.value()); }
    CameraSettings s(models, nullptr, untested);
    connector.step(now);
    auto settle = [&] { QCoreApplication::processEvents(); CHECK(wait([&] { return !s.busy(); }, 60000)); };
    auto step = [&](int sec = 0) { now = now.addSecs(sec); s.step(); settle(); };
    auto rest = [&] { step(); step(11); step(); };              /* longer than the camera is watched after a comparison */
    auto value = [](const char *id) { QMutexLocker l(&cloud.lock); return cloud.values.value(id); };
    auto button = [](QDialog *d, const char *name) { return d->findChild<QPushButton *>(name); };
    auto shownText = [](QDialog *d) { QString t; for (const QLabel *l : d->findChildren<QLabel *>()) if (l->isVisible()) t += l->text() + '\n'; return t; };
    auto asked = [&](QDialog *d) { return wait([&] { return button(d, "done")->isVisible() && button(d, "done")->isEnabled(); }); };
    s.read("81"); settle(); s.read("82"); settle();

    /* The user has done the step in the Mi Home app and closes the window without telling it: the old value stays within reach. */
    {
        QDialog *d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); CHECK(asked(d));
        put("81/2.3", 1); delete d; settle(); rest();
        CHECK(s.trial("81", "night_vision").state == CameraSettings::Trial::Unfinished && s.trial("81", "night_vision").before == QJsonValue(0) && s.takeUnfinished().isEmpty());     /* no message: the user has just closed the window */
        settings().sync(); CHECK(!onDisk().contains("\\before\\2.5=") && onDisk().contains("\n81\\before\\2.3=held 0 0\n"));
        CHECK(s.goBack("81", "night_vision")); settle(); step(2); CHECK(!s.tried("81") && value("81/2.3") == QJsonValue(0));
    }
    /* the same if the value arrives some seconds later, but not for ever */
    {
        QDialog *d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); CHECK(asked(d)); delete d; settle(); step(3); CHECK(!s.tried("81"));
        put("81/2.3", 2); rest(); CHECK(s.trial("81", "night_vision").state == CameraSettings::Trial::Unfinished);
        /* the user sets it back with the Mi Home app */
        put("81/2.3", 0); s.read("81"); settle(); settings().sync(); CHECK(!s.tried("81") && !onDisk().contains("\\before\\"));
        d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); CHECK(asked(d)); delete d; settle(); rest(); settings().sync(); CHECK(!onDisk().contains("\\before\\"));
        put("81/2.3", 1); s.read("81"); settle(); CHECK(!s.tried("81")); put("81/2.3", 0); s.read("81"); settle();
    }

    /* Every step of night_vision as the camera really has it. Then the old value is written. */
    auto steps = [&](QDialog *d) {
        const QMap<QString, int> real = { { setting_value_text("night_vision", "off"), 0 }, { setting_value_text("night_vision", "on"), 2 }, { setting_value_text("night_vision", "auto"), 1 } };
        for (int i = 0; i < 9 && asked(d); i++) {
            put("81/2.3", real[d->findChild<QLabel *>("target")->text()]); button(d, "done")->click();
            CHECK(wait([&] { return !button(d, "done")->isVisible() || button(d, "done")->isEnabled(); }));
            if (!button(d, "done")->isVisible()) break;
        }
        CHECK(wait([&] { return s.restoreState("81").state == CameraSettings::Restore::Running; })); settle();
    };

    /* No change at the first step: the camera is asked once more after a while, and a value that comes until then counts. */
    for (const bool comes : { false, true }) {
        QDialog *d = compare_window(&library, &s, "81", "2.11", nullptr);
        d->show(); button(d, "start")->click(); CHECK(asked(d));
        const int before = s.readCount("81"); button(d, "done")->click();
        CHECK(wait([&] { return s.readCount("81") == before + 2; }));
        if (comes) put("81/2.11", 0);
        CHECK(asked(d) && s.readCount("81") == before + (comes ? 4 : 3));
        CHECK(d->findChild<QLabel *>("so_far")->text().contains(U("hen\xC3\xBCz de\xC4\x9Fi\xC5\x9Fmedi")) == !comes);
        delete d; put("81/2.11", 2); settle(); rest(); CHECK(!s.tried("81"));
    }

    /* The window is closed while the old values are written: they arrive, and nothing is said to be left behind. */
    for (const bool works : { true, false }) {
        { QMutexLocker l(&cloud.lock); cloud.keeps = !works; }
        QDialog *d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); steps(d); CHECK(value("81/2.3") != QJsonValue(0) || works);
        if (works) put("81/2.3", 1);                            /* it takes the camera some time */
        delete d; settle(); step(2); CHECK(!s.tried("81"));
        if (works) put("81/2.3", 0);
        step(3); step(5); rest();
        CHECK(s.restoreState("81").state == (works ? CameraSettings::Restore::Done : CameraSettings::Restore::Failed));
        CHECK(s.trial("81", "night_vision").state == (works ? CameraSettings::Trial::None : CameraSettings::Trial::Unfinished));
        { QMutexLocker l(&cloud.lock); cloud.keeps = false; }
        if (!works) { CHECK(s.goBack("81", "night_vision")); settle(); step(2); }
        settings().sync(); CHECK(!s.tried("81") && !onDisk().contains("\\before\\"));
    }

    /* The old value was not taken: what was found can be saved, but does not count as compared, and the way back stays. */
    {
        { QMutexLocker l(&cloud.lock); cloud.keeps = true; }
        QDialog *d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); steps(d); step(2); step(3); step(5);
        CHECK(wait([&] { return button(d, "save")->isVisible(); }) && !d->findChild<QWidget *>("verify_box")->isVisible());
        CHECK(d->findChild<QLabel *>("bad")->text().contains(U("(0)")));
        button(d, "save")->click(); CHECK(d->result() == QDialog::Accepted); delete d;
        { QMutexLocker l(&cloud.lock); cloud.keeps = false; }
        settle(); rest();
        const Setting *n = s.model("81")->property("2.3");
        CHECK(n->corrected && n->toCamera("auto") == QJsonValue(1) && n->standing == Setting::Untested && s.trial("81", "night_vision").state == CameraSettings::Trial::Unfinished);
        CHECK(s.goBack("81", "night_vision")); settle(); step(2); CHECK(!s.tried("81") && value("81/2.3") == QJsonValue(0));
        CHECK(s.uncorrect(C302N)); settle();
    }

    /* A change that waits is sent after the comparison only, and no trial is taken back in the middle of it. */
    {
        a.con.state = 2; CHECK(s.want("81", "low_light_colour", true) == false && CameraSettings::understood(C302N) == false); s.understand(C302N);
        CHECK(s.want("81", "low_light_colour", true)); settle(); step(2); step(3); step(5);
        CHECK(s.beginCompare("81", "2.3") && s.beginCompare("82", "2.3")); { QMutexLocker l(&cloud.lock); cloud.sent.clear(); }
        CHECK(!s.goBack("81", "low_light_colour") && s.want("82", "status_light", false)); settle(); step(5); CHECK(setCount() == 0);
        s.endCompare("81"); s.endCompare("82"); settle(); CHECK(setLines() == QStringList("82 4.1=false")); step(2);
        CHECK(s.goBack("81", "low_light_colour")); settle(); step(2); CHECK(!s.tried("81"));
    }

    /* A change that the camera has not shown yet: the comparison waits for it. Else the value from before would be the start value, and written back. */
    {
        { QMutexLocker l(&cloud.lock); cloud.keeps = true; }
        CHECK(value("82/4.1") == QJsonValue(false) && s.want("82", "status_light", true)); settle(); s.read("82"); settle();
        CHECK(s.change("82", "status_light").state == CameraSettings::Sending && s.snapshot("82").value("4.1") == QJsonValue(false) && !s.beginCompare("82", "2.3"));
        QDialog *d = compare_window(&library, &s, "82", "2.3", nullptr);
        d->show(); pause(300); CHECK(!button(d, "done")->isVisible() && !button(d, "read_again")->isVisible() && !s.trying("82"));
        put("82/4.1", true); step(2); CHECK(asked(d)); delete d; settle(); rest(); settings().sync();
        CHECK(!s.tried("82") && !onDisk().contains("\n82\\before\\") && value("82/4.1") == QJsonValue(true));
        /* the camera goes away meanwhile: the window does not wait for ever */
        put("82/4.1", false); CHECK(s.want("82", "status_light", true)); settle();
        d = compare_window(&library, &s, "82", "2.3", nullptr); d->show(); b.con.state = 11; CHECK(wait([&] { return button(d, "read_again")->isVisible(); }) && shownText(d).contains(U("\xC3\xA7" "evrimd\xC4\xB1\xC5\x9F\xC4\xB1")));
        b.con.state = 2; put("82/4.1", true); step(2); step(3); button(d, "read_again")->click(); CHECK(asked(d)); delete d; settle(); rest();
        CHECK(!s.tried("82"));
        /* a change that goes out while the first values are read */
        { QMutexLocker l(&cloud.lock); cloud.keeps = false; cloud.delay = 100; }
        d = compare_window(&library, &s, "82", "2.3", nullptr); d->show(); CHECK(s.reading("82") && s.want("82", "status_light", false)); CHECK(wait([&] { return s.change("82", "status_light").state == CameraSettings::Sending && !s.reading("82") && !s.busy(); }));
        { QMutexLocker l(&cloud.lock); cloud.delay = 0; cloud.keeps = true; } pause(200); CHECK(!button(d, "done")->isVisible()); step(2); CHECK(asked(d)); delete d; settle(); rest(); CHECK(!s.tried("82") && value("82/4.1") == QJsonValue(false)); put("82/4.1", true); s.read("82"); settle();
        /* nor if the camera never takes the change */
        CHECK(s.want("82", "status_light", false)); settle();
        d = compare_window(&library, &s, "82", "2.3", nullptr); d->show(); CHECK(wait([&] { return button(d, "read_again")->isVisible(); }, 60000) && !s.trying("82"));
        { QMutexLocker l(&cloud.lock); cloud.keeps = false; }         /* it was cancelled on its way, or had no answer: it can arrive for some seconds all the same */
        s.cancel("82"); step(2); CHECK(!s.beginCompare("82", "2.3")); step(3); CHECK(!s.beginCompare("82", "2.3")); step(6); button(d, "read_again")->click(); CHECK(asked(d)); delete d; settle(); rest(); CHECK(!s.tried("82"));
        { QMutexLocker l(&cloud.lock); cloud.deaf = true; } CHECK(s.want("82", "status_light", false)); settle(); s.read("82"); settle(); CHECK(!s.beginCompare("82", "2.3")); s.cancel("82"); step(11); CHECK(s.beginCompare("82", "2.3")); s.endCompare("82"); settle(); rest();
        { QMutexLocker l(&cloud.lock); cloud.deaf = false; } put("82/4.1", true); s.read("82"); settle(); CHECK(!s.tried("82"));
        /* cancelled before the answer is there; and one that is refused does not arrive */
        { QMutexLocker l(&cloud.lock); cloud.keeps = true; cloud.delay = 50; } CHECK(s.want("82", "status_light", false)); s.cancel("82"); settle(); { QMutexLocker l(&cloud.lock); cloud.delay = 0; } s.read("82"); settle(); CHECK(!s.beginCompare("82", "2.3")); step(11);
        /* the clock is set back meanwhile */
        CHECK(s.want("82", "status_light", false)); settle(); s.cancel("82"); CHECK(!s.beginCompare("82", "2.3")); now = now.addDays(-1); CHECK(s.beginCompare("82", "2.3")); s.endCompare("82"); settle(); now = now.addDays(1); step(11); rest();
        { QMutexLocker l(&cloud.lock); cloud.keeps = false; cloud.refuses = -704030023; } CHECK(s.want("82", "status_light", false)); settle(); s.read("82"); settle(); CHECK(s.beginCompare("82", "2.3")); s.endCompare("82"); s.cancel("82"); settle(); rest(); { QMutexLocker l(&cloud.lock); cloud.refuses = 0; } CHECK(!s.tried("82"));
        /* for a moment the cloud says that the camera is offline, but the app does not: that does not keep it from a comparison for minutes */
        CHECK(s.want("82", "status_light", false)); settle(); { QMutexLocker l(&cloud.lock); cloud.codes["82/4.1"] = -704042011; } step(2); { QMutexLocker l(&cloud.lock); cloud.codes.clear(); } step(9);
        d = compare_window(&library, &s, "82", "2.3", nullptr); d->show(); CHECK(asked(d)); delete d; settle(); rest(); s.cancel("82"); step(300); CHECK(!s.tried("82") && value("82/4.1") == QJsonValue(false)); s.read("82"); settle();
    }

    /* A reading that lacks a setting, or has a value without a meaning: what was known before is not taken for the start value. */
    {
        CHECK(s.known("82", "tracking").value == false);
        put("82/2.9", true); put("82/2.3", 9); { QMutexLocker l(&cloud.lock); cloud.codes["82/2.9"] = -704053100; }
        s.read("82"); settle(); const QMap<QString, QJsonValue> now = s.snapshot("82");
        CHECK(!now.contains("2.9") && now.value("2.3") == QJsonValue(9) && now.value("2.5") == QJsonValue(true));
        CHECK(!s.beginCompare("82", "2.9") && !s.beginCompare("82", "2.3") && s.beginCompare("82", "2.5"));
        settings().sync(); CHECK(!onDisk().contains("\n82\\before\\2.9=") && !onDisk().contains("\n82\\before\\2.3=") && onDisk().contains("\n82\\before\\2.5=held true true\n"));
        { QMutexLocker l(&cloud.lock); cloud.codes.clear(); } s.read("82"); settle(); s.endCompare("82"); s.read("82"); settle(); CHECK(!s.tried("82"));
        put("82/2.3", 0); s.read("82"); settle();
    }

    /* When the old values cannot be stored, nothing of them is written later either. */
    {
        settings().sync(); const std::wstring fn = settings().fileName().toStdWString();
        CHECK(SetFileAttributesW(fn.c_str(), FILE_ATTRIBUTE_READONLY)); CHECK(!s.beginCompare("81", "2.3"));
        SetFileAttributesW(fn.c_str(), FILE_ATTRIBUTE_NORMAL); settings().setValue("other", 1); settings().sync();
        CHECK(onDisk().contains("other=1") && !onDisk().contains("\\before\\"));
    }

    /* Cancel in the middle: the window says what to set back and closes with the next click. */
    {
        QDialog *d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); CHECK(asked(d)); button(d, "cancel")->click();
        CHECK(d->isVisible() && !button(d, "done")->isVisible() && !button(d, "missing")->isVisible() && d->findChild<QLabel *>("prompt")->text() == U("Mi Home\x27" "da ayar\xC4\xB1 eski h\xC3\xA2line getirin. Ba\xC5\x9Ftaki de\xC4\x9F" "er: Kapal\xC4\xB1 (0)."));
        CHECK(!s.trying("81")); button(d, "cancel")->click(); CHECK(!d->isVisible()); delete d; settle(); rest();
        /* on the way to the other page, too */
        d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); CHECK(asked(d)); button(d, "manual_btn")->click();
        const QLabel *n = d->findChild<QLabel *>("manual_back_note"); CHECK(n && n->isVisible() && n->text().endsWith(U("Kapal\xC4\xB1 (0).")));
        button(d, "manual_cancel")->click(); CHECK(!d->isVisible()); delete d; settle(); rest();
        for (const char *lang : { "tr", "en", "zh" }) {
            text_set_turkish(*lang == 't'); texts.chinese = *lang == 'z'; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents();
            d = compare_window(&library, &s, "81", "2.11", nullptr); d->show(); button(d, "start")->click(); CHECK(asked(d));
            button(d, "cancel")->click(); fitsDialog(d, (QString(lang) + "-stopped").toUtf8());
            button(d, "manual_btn")->click(); fitsDialog(d, (QString(lang) + "-stopped-manual").toUtf8()); delete d; settle(); rest();
        }
        text_set_turkish(true); texts.chinese = false; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents();
    }

    /* Offline at first: after "Read again" it still warns before a comparison that stops the recording. */
    {
        a.con.state = 11; QDialog *d = compare_window(&library, &s, "81", "2.11", nullptr);
        d->show(); CHECK(!button(d, "start")->isVisible() && button(d, "read_again")->isVisible());
        a.con.state = 2; button(d, "read_again")->click(); CHECK(button(d, "start")->isVisible() && !s.trying("81"));
        delete d; settle();
    }

    /* The camera was away for a moment while the reading waited for its turn: the window does not wait for ever. */
    {
        QDialog *d = compare_window(&library, &s, "81", "2.3", nullptr);
        d->show(); CHECK(asked(d));
        { QMutexLocker l(&cloud.lock); cloud.delay = 100; } s.read("82"); button(d, "done")->click(); a.con.state = 11;
        QElapsedTimer away; away.start(); while (away.elapsed() < 60000 && s.reading("81")) { QCoreApplication::sendPostedEvents(); Sleep(5); }
        { QMutexLocker l(&cloud.lock); cloud.delay = 0; } a.con.state = 2;
        CHECK(!s.reading("81") && asked(d) && !d->findChild<QLabel *>("status")->text().isEmpty());
        delete d; settle(); rest();
    }
    s.stop();
}

/* ---- 5. Report logic, privacy, preview dialog and clipboard copy ---- */

static void reportTests(const QJsonObject &models, const QJsonObject &untested, AppTexts &texts)
{
    const QHash<QString, Model> all = models_read(models, untested);
    const Model orig = all.value(C302N);

    /* Nothing checked -> empty report */
    {
        ReportInput empty; empty.model = C302N; empty.original = orig; empty.current = orig;
        CHECK(!report_has_content(empty) && report_settings(empty).isEmpty());
        /* A value that the definition has is not reported, even if it is given as an unexpected one. */
        empty.observations["2.1"].unexpected = false;
        empty.observations["2.3"].unexpected = 0;
        empty.observations["5.2"].unexpected = 17;
        empty.observations["5.4"].unexpected = "07:41:23";
        CHECK(!report_has_content(empty) && report_settings(empty).isEmpty());
    }

    /* All result kinds, privacy masking, and English output */
    {
        Corrections cols(all);
        Correction right; right.kind = Correction::Meaning; right.name = "night_vision"; right.choices = { { "off", 0 }, { "on", 1 }, { "auto", 2 } }; right.compared = true;
        Correction diff; diff.kind = Correction::Meaning; diff.name = "card_recording"; diff.choices = { { "never", 0 }, { "motion", 1 }, { "always", 2 } }; diff.compared = true;
        Correction other; other.kind = Correction::Meaning; other.name = "hdr"; other.compared = false;
        Correction useless; useless.kind = Correction::Useless;
        Correction inv; inv.kind = Correction::Meaning; inv.name = "status_light"; inv.inverted = true; inv.compared = false;
        CHECK(cols.set(C302N, "2.3", right) && cols.set(C302N, "2.11", diff) && cols.set(C302N, "2.5", other) && cols.set(C302N, "2.9", useless) && cols.set(C302N, "4.1", inv));

        ReportInput in;
        in.model = C302N;
        in.original = orig;
        in.current = *cols.model(C302N);
        in.observations["5.4"].unexpected = "07:41";
        in.observations["5.5"].unexpected = "2026-12-25 SecretHome 19:22:11 extra_long_string_here";
        in.observations["5.2"].unexpected = 99999;
        in.observations["2.7"].writeCode = -704030023;
        in.observations["2.7"].unexpected = "secret_wifi_pass";
        in.observations["2.4"].unexpected = 7;
        in.observations["5.1"].readCode = -704040003;

        CHECK(report_has_content(in));
        const QString text = report_settings(in);
        CHECK(text.startsWith(QString("Settings report, XiaomiCameraViewerPatch %1\nModel: xiaomi.camera.c302n\nFirmware:").arg(QLatin1String(PATCH_VERSION))));
        CHECK(text.contains("| 2.3 | night_vision | right, compared with Mi Home | off=0 on=1 auto=2 |"));
        CHECK(text.contains("| 2.11 | card_recording, doubtful | values are different, compared with Mi Home | never=0 motion=1 always=2 (listed: always=0 motion=1 never=2) |"));
        CHECK(text.contains("| 2.5 | time_stamp | is another setting: hdr, set by hand |  |"));
        CHECK(text.contains("| 2.9 | tracking | does nothing, set by hand |  |"));
        CHECK(text.contains("| 4.1 | status_light | values are different, set by hand | inverted (listed: normal) |"));
        CHECK(text.contains("| 5.4 | motion_from | unexpected value | form 99:99 |"));
        CHECK(text.contains("| 5.5 | motion_to | unexpected value | form 9999-99-99 aaaaaaaaaa 99:99:99 a |"));
        CHECK(text.contains("| 5.2 | motion_interval | unexpected value | out of range |"));
        CHECK(text.contains("| 2.7 | low_light_colour | unexpected value | another type: text |"));
        CHECK(text.contains("| 2.7 | low_light_colour | not accepted when written | code -704030023 |"));
        CHECK(text.contains("| 2.4 | flip | unexpected value | value 7 |"));
        CHECK(text.contains("| 5.1 | motion_detection | not given when read | code -704040003 |"));
        CHECK(text.contains("Not checked: power, motion_sensitivity"));
        /* None of the values themselves is in it. */
        for (const char *secret : { "07:41", "19:22", "2026", "SecretHome", "extra_long", "99999", "secret_wifi_pass", "card_status", "card_total" }) {
            CHECK(!text.contains(secret));
        }
    }

    /* End-to-end in SettingsWindow: button disabled before any check, enabled after, preview & clipboard copy & zero PII */
    fresh();
    Library library; Connector connector(&library, qApp);
    FakeCell a("987654321", "SecretSalonCamera", 2); a.cam.model = C302N;
    const QMap<QString, QJsonValue> base = c302nStart();
    for (auto it = base.constBegin(); it != base.constEnd(); ++it) put((QString("987654321/") + it.key()).toUtf8(), it.value());
    put("987654321/2.1", false); put("987654321/5.2", 17); put("987654321/5.4", "07:41:23"); put("987654321/5.5", "19:22:11");
    CameraSettings s(models, nullptr, untested);
    connector.step(now);
    auto settle = [&] { QCoreApplication::processEvents(); CHECK(wait([&] { return !s.busy(); }, 60000)); };
    QWidget *sw = settings_window(&library, &s);
    sw->show(); QApplication::setActiveWindow(sw); pause(250); settle(); pause(250);

    QPushButton *repBtn = sw->findChild<QPushButton *>("report");
    CHECK(repBtn && repBtn->isVisible() && !repBtn->isEnabled());

    /* Add a compared correction, an unexpected read value, a read error, and a comparison unlisted value */
    Correction diff; diff.kind = Correction::Meaning; diff.name = "card_recording"; diff.choices = { { "never", 0 }, { "motion", 1 }, { "always", 2 } }; diff.compared = true;
    CHECK(s.correct(C302N, "2.11", diff)); settle();                  /* it reads the camera again, and that has to be over before the values change */
    put("987654321/5.4", "07:41");                                      /* unexpected time format */
    { QMutexLocker l(&cloud.lock); cloud.codes["987654321/2.9"] = -704040003; }
    s.noteUnlisted("987654321", "2.3", 7);
    s.read("987654321"); settle(); pause(250);
    CHECK(repBtn->isEnabled());

    /* Open preview dialog in all 3 languages, verify clipboard copy, plain-text URL, fit, and zero personal data */
    for (const char *lang : { "tr", "en", "zh" }) {
        text_set_turkish(*lang == 't'); texts.chinese = *lang == 'z'; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents(); pause(150);
        QString copied;
        QTimer::singleShot(50, [&] {
            for (QWidget *x : QApplication::topLevelWidgets()) if (x->objectName() == "report_window") {
                QDialog *dlg = static_cast<QDialog *>(x);
                fitsDialog(dlg, (QString(lang) + "-report").toUtf8());
                QPlainTextEdit *ed = dlg->findChild<QPlainTextEdit *>("report_text");
                QLabel *url = dlg->findChild<QLabel *>("report_url");
                QPushButton *copy = dlg->findChild<QPushButton *>("report_copy");
                QLabel *done = dlg->findChild<QLabel *>("copied");
                CHECK(ed && ed->isReadOnly() && url && url->textFormat() == Qt::PlainText && !url->openExternalLinks() && url->text().contains(report_form_url()));
                CHECK(copy && done && !done->isVisible());
                copy->click(); QCoreApplication::processEvents();
                CHECK(done->isVisible());
                copied = QApplication::clipboard()->text();
                CHECK(copied == ed->toPlainText());
                dlg->findChild<QPushButton *>("report_close")->click();
            }
        });
        repBtn->click();
        CHECK(copied.startsWith(QString("Settings report, XiaomiCameraViewerPatch %1\nModel: xiaomi.camera.c302n\n").arg(QLatin1String(PATCH_VERSION))));
        CHECK(copied.contains("| 2.11 | card_recording, doubtful | values are different, compared with Mi Home |"));
        CHECK(copied.contains("| 2.3 | night_vision | unexpected value | value 7 |"));
        CHECK(copied.contains("| 5.4 | motion_from | unexpected value | form 99:99 |"));
        CHECK(copied.contains("| 2.9 | tracking | not given when read | code -704040003 |"));
        for (const char *secret : { "SecretSalonCamera", "987654321", "07:41", "19:22", "12:00", "2026", "17", "false" }) {
            CHECK(!copied.contains(secret));
        }
    }
    text_set_turkish(true); texts.chinese = false; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents();
    s.stop(); delete sw;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    cover[0] = 1; setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config");
    { QSettings x(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); x.setValue("folder", dir + "/clips"); x.setValue("language/turkish", true); }
    QApplication application(argc, argv); application.setFont(QFont("Tahoma", 8));
    AppTexts texts; QCoreApplication::installTranslator(&texts);
    BYTE *base = reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) - 0x400000;
    CHECK(put_cloud(base, cover, cover + sizeof cover)); if (fails) return 1;
    text_init(GetModuleHandleW(nullptr)); text_app_language_changed();
    CameraSettings::clock = [] { return now; };

    const QJsonObject models = loadJson("models.json"), untested = loadJson("untested.json");
    const QHash<QString, Model> all = models_read(models, untested);
    compareLogic(all);
    cameraCompareCore(models, untested);
    compareWindowUi(models, untested, texts);
    compareEnds(models, untested, texts);
    reportTests(models, untested, texts);

    CHECK(!cloud.wrong && !cloud.nested && cloud.gone == cloud.made);
    printf("%d checks, %d failed\n", checks, fails); fflush(stdout);
    return fails != 0;
}
