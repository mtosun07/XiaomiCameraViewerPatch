/* Checks src/models.cpp, src/corrections.cpp, src/cloud.cpp and src/camera_settings.cpp with cells like the app's and a cloud of its own.
 * Usage: settings_test <empty folder>, with models.json, untested.json and camera-profiles.json in the current one */
#include "../src/camera_settings.h"
#include "../src/connect.h"
#include "../src/library.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include "fake_cell.h"
#include "fake_cloud.h"
#include <cstdio>

static int fails, checks;
#define CHECK(...) do { checks++; if (!(__VA_ARGS__)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

unsigned dl_cameras(dl_camera *, unsigned) { return 0; }
unsigned dl_clips(const char *, dl_clip *, unsigned) { return 0; }
unsigned dl_jobs(dl_job *, unsigned) { return 0; }
int dl_paused() { return 0; }
void dl_cancel(unsigned) {}
void dl_forget(const char *, DWORD, unsigned) {}
int dl_move(unsigned, const WCHAR *) { return 1; }
unsigned dl_add(const char *, dl_clip, const WCHAR *, int, int) { return 0; }

static BYTE cover[0x200000];
static BYTE *base() { return reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) - 0x400000; }
/* Known to settle() until it is stopped. */
struct S : CameraSettings {
    static QVector<S *> all;
    S(const QJsonObject &m, QObject *parent, const QJsonObject &u = QJsonObject()) : CameraSettings(m, parent, u) { all << this; }
    ~S() override { all.removeAll(this); }
    void stop() { all.removeAll(this); CameraSettings::stop(); }
};
QVector<S *> S::all;
static QDateTime now(QDate(2026, 12, 7), QTime(12, 0));
static void pass(int seconds) { now = now.addSecs(seconds); }
static QJsonDocument file(const char *name) { QFile f(name); return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()) : QJsonDocument(); }
static QJsonObject models() { return file("models.json").object(); }
static QJsonObject untested() { return file("untested.json").object(); }
static QJsonObject json(const QByteArray &text) { return QJsonDocument::fromJson(text).object(); }
static int count() { QMutexLocker l(&cloud.lock); return cloud.sent.size(); }
static Sent last() { QMutexLocker l(&cloud.lock); return cloud.sent.isEmpty() ? Sent() : cloud.sent.last(); }
template <class F> static bool wait(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(2); } return f(); }
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(5); QCoreApplication::processEvents(); } }
/* Until nothing is on its way any more, and what was answered has arrived. */
static void settle() { QCoreApplication::processEvents(); CHECK(wait([] { for (const S *s : S::all) if (s->busy()) return false; return true; }, 60000)); }
static void step(S &s, int seconds = 0) { pass(seconds); s.step(); settle(); }
static QString line(const Sent &r)
{
    QStringList l;
    for (const QJsonValue &v : r.params) { const QJsonObject o = v.toObject(); l << QString("%1.%2%3").arg(o.value("siid").toInt()).arg(o.value("piid").toInt()).arg(o.contains("value") ? "=" + o.value("value").toVariant().toString() : QString()); }
    l.sort();
    return r.path.mid(15) + ' ' + l.join(' ');
}
static QString stored(const char *what) { return settings().value(QString("camera/11/") + what).toString(); }
static void fresh() { settings().clear(); QMutexLocker l(&cloud.lock); cloud.sent.clear(); cloud.values.clear(); cloud.codes.clear(); cloud.done = cloud.code = cloud.delay = 0; cloud.silent = cloud.keeps = cloud.cuts = cloud.both = cloud.foreign = cloud.odd = cloud.deaf = false; cloud.refuses = 0; cloud.hates.clear(); cloud.then = nullptr; }

static QString described(const Model &m)
{
    QStringList l;
    for (const Setting &s : m.settings) {
        QString t = QString("%1:%2.%3").arg(s.name).arg(s.siid).arg(s.piid);
        if (s.type == Setting::Choice) for (const auto &c : s.choices) t += QString(",%1=%2").arg(c.second).arg(c.first);
        else if (s.type == Setting::Number) t += QString(",%1-%2").arg(s.from).arg(s.to);
        else t += s.type == Setting::Bool ? ",bool" : ",time";
        for (qint64 n : s.other) t += QString(",%1=?").arg(n);
        l << t + (s.readOnly ? ",ro" : "") + (s.doubt ? ",doubt" : "");
    }
    l.sort();
    return l.join(' ');
}

/* The catalogue: home.miot-spec.com/spec/<model>, 2026-12-23. */
static void definitions()
{
    const QHash<QString, Model> m = models_read(models());
    const auto text = [&](const char *model) { return described(m.value(model)); };
    CHECK(m.size() == 3);
    CHECK(text("chuangmi.camera.ipc019") == "card_recording:2.7,1=never,2=motion,3=always flip:2.2,0=0,180=180 hdr:2.5,bool low_light_colour:2.6,bool "
          "night_vision:2.3,0=auto,1=off,2=on power:2.1,bool time_stamp:2.4,bool tracking:2.8,bool,ro");
    CHECK(text("chuangmi.camera.026c02") == "card_free:4.3,0-134217728,ro card_recording:2.7,0=always,1=motion,2=never "
          "card_status:4.1,0=normal,1=missing,2=full,3=broken,4=formatting,5=ejected,6=repairing,7=ejecting,ro card_total:4.2,0-134217728,ro card_used:4.4,0-134217728,ro "
          "flip:2.2,0=0,180=180 hdr:2.5,bool low_light_colour:2.6,bool motion_detection:5.1,bool motion_from:5.4,time motion_interval:5.2,0-30 "
          "motion_sensitivity:5.3,0=low,1=high motion_to:5.5,time night_vision:2.3,0=on,1=off,2=auto power:2.1,bool status_light:3.1,bool time_stamp:2.9,bool tracking:2.8,bool");
    CHECK(text("xiaomi.camera.c201") == "card_ejected_notice:3.5,bool,ro card_free:3.3,0-2147483648,ro card_recording:2.11,0=never,1=motion,2=always "
          "card_status:3.1,0-100,ro card_total:3.2,0-2147483648,ro card_used:3.4,0-2147483648,ro flip:2.4,0=0,90=90,180=180,270=270 low_light_colour:2.7,bool "
          "motion_detection:5.1,bool motion_from:5.4,time motion_interval:5.2,1-30 motion_sensitivity:5.3,0=low,1=medium,2=high motion_to:5.5,time "
          "night_vision:2.3,0=off,1=on,2=auto power:2.1,bool status_light:4.1,bool time_stamp:2.5,bool tracking:2.9,bool");

    const Model c = m.value("xiaomi.camera.c201"); const Setting power = *c.find("power"), night = *c.find("night_vision"), every = *c.find("motion_interval"), from = *c.find("motion_from"), total = *c.find("card_total");
    CHECK(!c.find("nothing"));
    CHECK(power.toCamera(true) == QJsonValue(true) && power.toCamera(1).isUndefined() && power.toCamera("true").isUndefined() && !power.fromCamera(1).isValid() && power.fromCamera(false) == QVariant(false) && !power.fromText("1").isValid());
    CHECK(night.toCamera("on") == QJsonValue(1) && night.toCamera(1).isUndefined() && night.toCamera("ON").isUndefined() && night.fromCamera(2) == QVariant("auto") && !night.fromCamera(3).isValid() && !night.fromCamera(1.5).isValid() && !night.fromCamera("1").isValid() && !night.fromCamera(true).isValid());
    CHECK(c.find("flip")->fromCamera(180) == QVariant("180") && !c.find("flip")->fromCamera(100).isValid());
    CHECK(every.toCamera(1) == QJsonValue(1) && every.toCamera(30) == QJsonValue(30) && every.toCamera(0).isUndefined() && every.toCamera(31).isUndefined() && every.toCamera("5").isUndefined() && every.fromText("30") == QVariant(30ll) && !every.fromText("31").isValid() && !every.fromText("x").isValid() && !every.fromText("").isValid());
    CHECK(total.fromCamera(2147483648.0) == QVariant(2147483648ll) && !total.fromCamera(1e300).isValid());
    for (const char *t : { "00:00:00", "23:59:59", "09:30:00" }) CHECK(from.toCamera(t) == QJsonValue(t));
    for (const char *t : { "24:00:00", "12:60:00", "12:00:60", "9:30:00", "12-00-00", "12:00", "", "1a:00:00" }) CHECK(from.toCamera(t).isUndefined());

    /* a model with a mistake is left out, the others stay */
    const char *const bad[] = { R"({"id":"2","type":"bool"})", R"({"id":"2.0","type":"bool"})", R"({"id":"2.x","type":"bool"})", R"({"id":"2.1","type":"text"})", R"({"id":"2.1","type":"number"})", R"({"id":"2.1","type":"number","range":[5,1]})",
                                R"({"id":"2.1","type":"choice"})", R"({"id":"2.1","type":"choice","values":{"a":1,"b":1}})", R"({"id":"2.1","type":"choice","values":{"a":"1"}})" };
    for (const char *b : bad) CHECK(models_read(QJsonDocument::fromJson(QByteArray(R"({"good":{"a":{"id":"2.1","type":"bool"}},"bad":{"a":)") + b + "}}").object()).keys() == QStringList("good"));
    CHECK(models_read(QJsonDocument::fromJson(R"({"twice":{"a":{"id":"2.1","type":"bool"},"b":{"id":"2.1","type":"bool"}},"empty":{}})").object()).isEmpty());
}

/* The file of the settings that were not compared with a camera, against the catalogue of 2026-12-24 as it was read by hand. */
static void catalogue()
{
    const QJsonObject tested = models(), more = untested(); const QHash<QString, Model> m = models_read(QJsonObject(), more);
    QStringList known, doubts; for (const QJsonValue &v : file("camera-profiles.json").array()) known << v.toObject().value("model").toString();
    int settings = 0; for (const QString &k : more.keys()) { CHECK(known.contains(k) && !tested.contains(k) && m.value(k).settings.size() == more.value(k).toObject().size()); settings += m.value(k).settings.size(); }
    CHECK(m.size() == 36 && settings == 627 && known.size() == 37);      /* the one that is left is in models.json */
    for (QHash<QString, Model>::const_iterator i = m.constBegin(); i != m.constEnd(); ++i) for (const Setting &s : i->settings) {
        CHECK(s.untested && s.readOnly == (s.name == "card_status" || s.name == "card_total" || s.name == "card_free" || s.name == "card_used" || s.name == "card_ejected_notice"));
        if (s.doubt) doubts << i.key().section('.', 2) + '/' + s.name;
    }
    doubts.sort(); CHECK(doubts == QStringList({ "080ao1/card_recording", "090ac1/card_recording", "091ac1/card_recording", "096ac1/card_recording", "700sa/motion_sensitivity", "92ac1/card_recording", "c01a01/card_recording", "c01a02/card_recording",
                                                "c302n/card_recording", "c500a/card_recording", "hlc6/card_recording", "hlc8/motion_sensitivity", "hlc9a/motion_sensitivity", "mod11/night_vision", "mod13/night_vision" }));
    const QString motion = "motion_detection:5.1,bool motion_from:5.4,time motion_interval:5.2,1-30 motion_sensitivity:5.3,%1 motion_to:5.5,time ", usual = motion.arg("0=low,1=medium,2=high");
    const auto text = [&](const char *model) { return described(m.value(model)); };
    CHECK(text("isa.camera.hlc6") == "card_recording:2.5,1=never,2=always,3=motion,doubt flip:2.2,0=0,180=180 night_vision:2.3,0=auto,1=off,2=on power:2.1,bool time_stamp:2.4,bool");
    CHECK(text("mxiang.camera.mod11") == "card_free:3.3,0-99999999999999,ro card_recording:2.7,0=always,1=motion,2=never card_status:3.1,0=normal,1=missing,2=full,3=broken,4=formatting,5=ejected,ro card_total:3.2,0-99999999999999,ro card_used:3.4,0-99999999999999,ro "
          "flip:2.2,0=0,180=180 hdr:2.5,bool " + QString(usual).replace("1-30", "1-60") + "night_vision:2.3,0=off,1=on,2=auto,doubt status_light:4.1,bool time_stamp:2.4,bool");
    CHECK(text("xiaomi.camera.096ac1") == "card_ejected_notice:3.5,bool,ro card_free:3.3,0-2147483648,ro card_recording:2.11,0=always,1=motion,2=never,3=?,doubt "
          "card_status:3.1,0=normal,1=missing,2=full,3=broken,4=formatting,5=ejected,8=uninitialized,9=too_small,10=file_error,11=incompatible,ro card_total:3.2,0-2147483648,ro card_used:3.4,0-2147483648,ro "
          "low_light_colour:2.7,bool " + usual + "night_vision:2.3,0=off,1=on,2=auto power:2.1,bool time_stamp:2.5,bool tracking:2.9,bool");
    CHECK(text("isa.camera.hlzoom") == "card_free:4.3,0-268435456,ro card_recording:2.7,0=never,1=motion,2=always "
          "card_status:4.1,0=normal,1=missing,2=full,3=broken,4=formatting,5=ejected,6=uninitialized,7=too_small,8=incompatible,9=file_error,ro card_total:4.2,0-268435456,ro card_used:4.4,0-268435456,ro "
          "flip:2.2,0=0,180=180 " + motion.arg("1=low,2=medium,3=high") + "night_vision:6.24,0=off,1=on,2=auto power:2.1,bool status_light:3.1,bool time_stamp:2.4,bool tracking:2.8,bool");
    CHECK(text("xiaomi.camera.082ac1") == "card_ejected_notice:3.5,bool,ro card_free:3.3,0-2147483648,ro card_recording:2.11,0=never,1=motion,2=always "
          "card_status:3.1,0=normal,1=missing,2=full,3=broken,4=formatting,5=ejected,6=repairing,7=ejecting,8=uninitialized,10=file_error,11=incompatible,9=?,ro card_total:3.2,0-2147483648,ro card_used:3.4,0-2147483648,ro "
          "flip:2.4,0=0,180=180 low_light_colour:2.7,bool " + usual + "night_vision:2.3,0=on,1=off,2=auto,3=on_colour,4=auto_colour,5=smart_colour power:2.22,bool status_light:4.1,bool time_stamp:2.5,bool tracking:2.9,bool");
    CHECK(text("mxiang.camera.c500ch") == "card_ejected_notice:3.5,bool,ro card_free:3.3,0-2147483648,ro card_recording:2.11,0=never,1=motion,2=always card_status:3.1,0-100,ro card_total:3.2,0-2147483648,ro card_used:3.4,0-2147483648,ro "
          "flip:2.4,0=0,90=90,180=180,270=270 hdr:2.13,bool human_tracking:2.9,bool low_light_colour:2.7,bool " + usual + "night_vision:2.3,0=off,1=on,2=auto power:2.1,bool status_light:4.1,bool time_stamp:2.5,bool tracking:2.8,bool wdr:2.6,bool");
    /* the names and the words of models.json are known here too: corrections are made of them */
    for (const Model &x : models_read(tested)) for (const Setting &s : x.settings) { CHECK(setting_can_be(s.name, s.type) && !s.untested && !s.doubt); for (const auto &c : s.choices) CHECK(setting_words(s.name).contains(c.first)); }

    /* what is not known here is not taken: the model is left out, the others and the tested ones stay */
    const char *const bad[] = { R"("reboot":{"id":"2.1","type":"bool"})", R"("power":{"id":"2.1","type":"number","range":[0,1]})", R"("night_vision":{"id":"2.1","type":"choice","values":{"sometimes":1}})", R"("power":{"id":"2.1","type":"bool","tested":true})",
                                R"("power":{"id":"2.1","type":"bool","doubt":"no"})", R"("power":{"id":"2.1","type":"bool","read_only":1})", R"("card_status":{"id":"2.1","type":"number","range":[0,9]})", R"("card_total":{"id":"2.1","type":"number","range":[0,9],"read_only":false})",
                                R"("card_recording":{"id":"2.1","type":"choice","values":{"always":1},"other":[1]})", R"("card_recording":{"id":"2.1","type":"choice","values":{"always":1},"other":["2"]})", R"("card_recording":{"id":"2.1","type":"choice","values":{"always":1},"other":2})", R"("power":{"id":"2.1","type":"bool","other":[2]})",
                                R"("power":{"id":"2.1","type":"bool"},"hdr":{"id":"2.1","type":"bool"})", R"("power":{"id":"2.0","type":"bool"})" };
    for (const char *b : bad) { const auto x = models_read(tested, json(QByteArray(R"({"good":{"power":{"id":"2.1","type":"bool"}},"bad":{)") + b + "}}")); CHECK(x.size() == 4 && x.contains("good") && !x.contains("bad") && described(x.value("xiaomi.camera.c201")) == described(models_read(tested).value("xiaomi.camera.c201"))); }
    /* one model in both files: what was tested wins, by its name and by its property; the rest is added */
    const auto both = models_read(json(R"({"x":{"hdr":{"id":"2.5","type":"bool"},"power":{"id":"2.1","type":"bool"}}})"), json(R"({"x":{"hdr":{"id":"2.9","type":"bool"},"wdr":{"id":"2.1","type":"bool"},"tracking":{"id":"2.8","type":"bool"}}})")).value("x");
    CHECK(described(both) == "hdr:2.5,bool power:2.1,bool tracking:2.8,bool" && !both.find("hdr")->untested && both.find("tracking")->untested);
}

struct Cam : FakeCell { Cam(const char *did, int state, const char *model = "chuangmi.camera.026c02") : FakeCell(did, "n", state) { cam.model = model; } };

static void reading()
{
    fresh();
    Cam a("11", 2), none("12", 2, "some.camera"), off("13", 11), late("14", 1), odd("1/5", 2);
    S s(models(), nullptr);
    CHECK(s.available() && s.model("11") && !s.model("12") && !s.model("99") && !s.model("1/5"));
    CHECK(!s.known("11", "power").value.isValid() && !s.read("12") && !s.read("13") && !s.read("99") && !s.read("1/5") && !s.want("12", "power", true)); settle(); CHECK(count() == 0);
    cloud.values = { { "11/2.1", true }, { "11/2.3", 0 }, { "11/2.7", 9 }, { "11/2.9", 1 }, { "11/4.2", 62352000 }, { "11/5.4", "00:00:00" }, { "11/5.2", 10 } }; cloud.codes = { { "11/5.2", -4004 } };
    const int v = s.version(); CHECK(s.read("11") && s.reading("11") && s.read("11") && s.version() != v); settle();
    CHECK(count() == 1 && !s.reading("11") && last().thread != GetCurrentThreadId());
    CHECK(line(last()) == "get 2.1 2.2 2.3 2.5 2.6 2.7 2.8 2.9 3.1 4.1 4.2 4.3 4.4 5.1 5.2 5.3 5.4 5.5" && last().path == "/miotspec/prop/get" && last().params[0].toObject().value("did") == QJsonValue("11"));
    CHECK(s.known("11", "power").value == QVariant(true) && s.known("11", "power").read == now && s.known("11", "night_vision").value == QVariant("on") && s.known("11", "card_total").value == QVariant(62352000ll) && s.known("11", "motion_from").value == QVariant("00:00:00"));
    CHECK(!s.known("11", "card_recording").value.isValid() && !s.known("11", "time_stamp").value.isValid() && !s.known("11", "motion_interval").value.isValid());     /* not a value of it, not a bool, and not read */
    CHECK(cloud.size == 8 && cloud.made == 1 && wait([] { return cloud.gone == 1; }) && !cloud.wrong);
    /* what was known stays when it cannot be read, with its time, also after a restart; what no definition allows does not count */
    const QDateTime first = now; pass(100); cloud.values["11/2.1"] = false; cloud.codes["11/2.3"] = -704042011; s.read("11"); settle(); CHECK(s.known("11", "power").value == QVariant(false) && s.known("11", "power").read == now && s.known("11", "night_vision").value == QVariant("on") && s.known("11", "night_vision").read == first);
    settings().setValue("camera/11/known/flip", "90"); settings().setValue("camera/11/read/flip", 5); settings().setValue("camera/11/known/hdr", "true"); settings().setValue("camera/11/read/hdr", "x");
    { S t(models(), nullptr); CHECK(t.known("11", "power").value == QVariant(false) && t.known("11", "power").read == now && t.known("11", "night_vision").read == first && !t.known("11", "flip").value.isValid() && !t.known("11", "flip").read.isValid() && !t.known("11", "hdr").value.isValid()); }
    /* the camera goes offline before the answer: the cloud sends old values as if they were new */
    pass(10); cloud.values["11/2.1"] = true; cloud.delay = 100; s.read("11"); CHECK(wait([] { return count() == 3; })); a.con.state = 11; wait([] { return cloud.done == 3; }); settle(); CHECK(s.known("11", "power").value == QVariant(false) && s.known("11", "power").read == now.addSecs(-10)); cloud.delay = 0; a.con.state = 2;
    /* no answer at all, or no success */
    cloud.silent = true; s.read("11"); settle(); cloud.silent = false; cloud.code = -8; s.read("11"); settle(); cloud.code = 0; CHECK(count() == 5 && s.known("11", "power").value == QVariant(false) && !s.reading("11"));
    /* nor what comes with an error, for another camera, or with a code that is no number */
    cloud.values["11/2.1"] = true; cloud.codes["11/2.1"] = -4004; cloud.both = true; s.read("11"); settle(); CHECK(s.known("11", "power").value == QVariant(false)); cloud.both = false; cloud.codes.clear();
    cloud.foreign = true; s.read("11"); settle(); CHECK(s.known("11", "power").value == QVariant(true)); cloud.foreign = false; cloud.values["11/2.1"] = false; cloud.odd = true; s.read("11"); settle(); CHECK(s.known("11", "power").value == QVariant(true)); cloud.odd = false; cloud.sent.resize(5);
    /* one whose state is not known yet is read as soon as it is; the next one does not wait for it, and one that turns out to be offline is not read */
    a.con.state = 1; CHECK(s.read("11") && s.read("14")); late.con.state = 11; settle(); CHECK(count() == 5 && s.reading("11")); step(s); CHECK(count() == 5 && !s.reading("14") && s.reading("11")); a.con.state = 3; step(s); CHECK(count() == 6 && !s.reading("11"));
}

/* ---- corrections ---- */

static const char C302N[] = "xiaomi.camera.c302n", C201[] = "xiaomi.camera.c201";
static QString corrected(const char *model, const char *id) { return settings().value(QString("correction/%1/%2").arg(model, id)).toString(); }
static void write(const char *model, const char *id, const QString &line) { settings().setValue(QString("correction/%1/%2").arg(model, id), line); }
static QVector<QPair<QString, qint64>> words(const char *text) { QVector<QPair<QString, qint64>> v; for (const QString &w : QString(text).split(' ')) v << qMakePair(w.section('=', 0, 0), w.section('=', 1).toLongLong()); return v; }
static Correction named(const char *name, const char *values = nullptr, bool compared = false, bool inverted = false) { Correction c; c.name = name; if (values) c.choices = words(values); c.compared = compared; c.inverted = inverted; return c; }
static Correction swapped(const char *with, bool compared = false, bool withCompared = false) { Correction c; c.kind = Correction::Swap; c.with = with; c.compared = compared; c.withCompared = withCompared; return c; }
static Correction plainly(Correction::Kind k) { Correction c; c.kind = k; return c; }
/* What a property is now: "name words standing lock". */
static QString now_(const Model *m, const char *id)
{
    const Setting *s = m ? m->property(id) : nullptr; if (!s) return "none";
    QString t = s->name; for (const auto &c : s->choices) t += QString(" %1=%2").arg(c.second).arg(c.first); for (qint64 n : s->other) t += QString(" %1=?").arg(n); if (s->inverted) t += " inverted";
    static const char *const standings[] = { "tested", "compared", "untested" }, *const locks[] = { "", " doubtful", " useless", " unlisted", " invalid", " clash", " outdated" };
    return t + ' ' + standings[s->standing] + locks[s->lock] + (s->corrected ? " corrected" : "");
}

static void correcting()
{
    const QHash<QString, Model> m = models_read(models(), untested());
    /* the lines of the file, and what they do */
    settings().clear();
    {
        Corrections c(m); CHECK(c.model(C302N) && !c.model("some.model") && c.count(C302N) == 0 && now_(c.model(C302N), "2.11") == "card_recording 0=always 1=motion 2=never untested doubtful" && now_(c.model(C302N), "2.3") == "night_vision 0=off 1=on 2=auto untested");
        CHECK(now_(c.model("isa.camera.cw701"), "2.7") == "none" && now_(c.model("xiaomi.camera.cw701"), "2.7") == "card_recording 0=never 1=motion 2=always untested doubtful" && !c.model("xiaomi.camera.cw701")->property("2.7")->doubt);     /* recording to the card always has to be compared first */
        CHECK(c.set(C302N, "2.11", named("card_recording", "never=0 motion=1 always=2", true)) && c.set(C302N, "2.7", plainly(Correction::Useless)) && c.set(C302N, "5.1", swapped("2.5", false, true)) && c.count(C302N) == 3);
        CHECK(corrected(C302N, "2.11") == "card_recording never=0 motion=1 always=2 / untested card_recording always=0 motion=1 never=2 doubt / compared" && corrected(C302N, "2.7") == "none / untested low_light_colour / by_hand");
        CHECK(corrected(C302N, "2.5") == "swap 5.1 / untested time_stamp motion_detection / compared by_hand" && corrected(C302N, "5.1").isEmpty());      /* one line for both, at the lower number */
        CHECK(c.takeNews().isEmpty() && now_(c.original(C302N), "2.5") == "time_stamp untested");
    }
    for (int i = 0; i < 2; i++) {                               /* after each start */
        Corrections c(m); const Model *n = c.model(C302N);
        CHECK(now_(n, "2.11") == "card_recording 0=never 1=motion 2=always compared corrected" && now_(n, "2.7") == "2.7 untested useless corrected" && now_(n, "2.5") == "motion_detection compared corrected" && now_(n, "5.1") == "time_stamp untested corrected");
        CHECK(n->property("2.7")->origin == "low_light_colour" && !n->property("2.7")->writable() && n->property("2.11")->toCamera("always") == QJsonValue(2) && n->settings.size() == c.original(C302N)->settings.size() && c.count(C302N) == 3 && c.takeNews().isEmpty());
    }
    {
        Corrections c(m); CHECK(c.remove(C302N, "5.1") && corrected(C302N, "2.5").isEmpty() && now_(c.model(C302N), "2.5") == "time_stamp untested" && now_(c.model(C302N), "5.1") == "motion_detection untested" && !c.remove(C302N, "5.1"));     /* the swap goes as a whole, from either side */
        CHECK(c.remove(C302N) && !c.remove(C302N) && settings().allKeys().isEmpty() && now_(c.model(C302N), "2.11") == "card_recording 0=always 1=motion 2=never untested doubtful" && !c.remove("some.model") && !c.remove("some.model", "2.1"));
        /* on and off exchanged; the camera gets the other value */
        CHECK(c.set(C302N, "2.5", named("time_stamp", nullptr, false, true)) && corrected(C302N, "2.5") == "time_stamp inverted / untested time_stamp / by_hand"); const Setting *s = c.model(C302N)->property("2.5");
        CHECK(s->toCamera(true) == QJsonValue(false) && s->toCamera(false) == QJsonValue(true) && s->fromCamera(true) == QVariant(false) && s->fromCamera(false) == QVariant(true) && !s->fromCamera(1).isValid() && s->lists(true) && !s->lists(1));
        /* another name that no property has; what is said last counts */
        CHECK(c.set(C302N, "2.5", named("wdr")) && now_(c.model(C302N), "2.5") == "wdr untested corrected" && c.set(C302N, "2.5", plainly(Correction::Unlisted)) && corrected(C302N, "2.5").startsWith("other / ") && now_(c.model(C302N), "2.5") == "2.5 untested unlisted corrected" && c.count(C302N) == 1);
        /* a name is free once its property is none of the known settings */
        CHECK(!c.set(C302N, "2.9", named("motion_detection")) && c.set(C302N, "5.1", plainly(Correction::Unlisted)) && c.set(C302N, "2.9", named("motion_detection")) && now_(c.model(C302N), "2.9") == "motion_detection untested corrected"); c.remove(C302N);
        /* a word that the app of the camera does not have: its number is no choice any more */
        CHECK(c.set(C302N, "2.3", named("night_vision", "off=1 on=0", true)) && now_(c.model(C302N), "2.3") == "night_vision 0=on 1=off 2=? compared corrected" && c.model(C302N)->property("2.3")->lists(2) && !c.model(C302N)->property("2.3")->lists(3)); c.remove(C302N);
        /* two lists of choices with the same numbers */
        CHECK(c.set(C302N, "2.3", swapped("5.3", true, true)) && now_(c.model(C302N), "2.3") == "motion_sensitivity 0=low 1=medium 2=high compared corrected" && now_(c.model(C302N), "5.3") == "night_vision 0=off 1=on 2=auto compared corrected"); c.remove(C302N);
    }
    /* by hand nothing is unlocked: neither what the catalogue is not sure of, nor recording under another name or place */
    {
        Corrections c(m);
        CHECK(c.set(C302N, "2.11", named("card_recording", "never=0 motion=1 always=2")) && now_(c.model(C302N), "2.11") == "card_recording 0=never 1=motion 2=always untested doubtful corrected");
        CHECK(c.set(C302N, "2.11", named("card_recording", "always=0 motion=1 never=2")) && now_(c.model(C302N), "2.11") == "card_recording 0=always 1=motion 2=never untested doubtful" && c.count(C302N) == 0);
        CHECK(c.set(C302N, "2.11", swapped("2.3")) && now_(c.model(C302N), "2.11") == "night_vision 0=off 1=on 2=auto untested doubtful corrected" && now_(c.model(C302N), "2.3") == "card_recording 0=always 1=motion 2=never untested doubtful corrected");
        CHECK(c.set(C302N, "2.11", named("card_recording", "always=0 motion=1 never=2", true)) && now_(c.model(C302N), "2.11") == "card_recording 0=always 1=motion 2=never compared" && c.count(C302N) == 0 && now_(c.model(C302N), "2.3") == "night_vision 0=off 1=on 2=auto untested");     /* it is right: no correction, but a note */
        /* a tested setting: right changes nothing, another meaning does */
        CHECK(c.set(C201, "2.11", named("card_recording", "never=0 motion=1 always=2", true)) && now_(c.model(C201), "2.11") == "card_recording 0=never 1=motion 2=always tested" && c.model(C201)->property("2.11")->plain() && c.count(C201) == 0);
        CHECK(c.set(C201, "2.11", named("card_recording", "never=2 motion=1 always=0")) && now_(c.model(C201), "2.11") == "card_recording 0=always 1=motion 2=never untested doubtful corrected" && c.set(C201, "2.5", named("hdr")) && now_(c.model(C201), "2.5") == "hdr untested corrected" && c.set(C201, "2.5", named("hdr", nullptr, true)) && now_(c.model(C201), "2.5") == "hdr compared corrected");
    }
    /* what cannot be is refused, and nothing changes; from the file it locks the setting, the others stay */
    settings().clear();
    {
        Corrections c(m); const QString was = described(*c.model(C302N)); Correction nothing = named("night_vision");
        CHECK(!c.set("some.model", "2.1", named("hdr")) && !c.set(C302N, "9.9", named("hdr")) && !c.set(C302N, "2.5", swapped("9.9")) && !c.set(C302N, "2.5", swapped("2.5")) && !c.set(C302N, "2.5", swapped("2.3")) && !c.set(C302N, "2.3", swapped("2.4")) && !c.set(C302N, "2.3", nothing));
        CHECK(!c.set(C302N, "2.5", named("tracking")) && !c.set(C302N, "2.5", named("night_vision", "off=0")) && !c.set(C302N, "2.5", named("reboot")) && !c.set(C302N, "2.3", named("night_vision", "off=0 on=1 auto=1")) && !c.set(C302N, "2.3", named("night_vision", "off=0 off=1")) && !c.set(C302N, "2.3", named("night_vision", "off=0 on=1 auto=3")) && !c.set(C302N, "2.3", named("night_vision", "off=0 low=1")) && !c.set(C302N, "2.3", named("night_vision", "off=0 on=1", false, true)));
        CHECK(!c.set(C302N, "3.1", plainly(Correction::Useless)) && !c.set(C302N, "3.5", named("wdr")) && !c.set(C302N, "2.5", swapped("3.5")) && !c.set(C302N, "2.5", named("card_ejected_notice")) && !c.set("xiaomi.camera.096ac1", "2.11", named("card_recording", "always=3 motion=1", true)));      /* the state of the card; a number without a meaning */
        CHECK(described(*c.model(C302N)) == was && settings().allKeys().isEmpty() && !c.keep(C302N, "2.5"));
    }
    const QString old = " / untested night_vision off=0 on=1 auto=2 / by_hand";
    for (const QString &line : QStringList{ QString(), "x", "night_vision off=1 on=0 auto=2", "night_vision off=1 on=0 auto=2 / by_hand", "night_vision off=1 on=0 auto=2" + old + " / by_hand", "night_vision off=1 on=1 auto=2" + old, "night_vision off=1 on=x" + old, "night_vision off=1 on=7" + old, "night_vision off=1 on" + old, "night_vision off=1 =0" + old,
                                 "night_vision off=1 sometimes=0" + old, "night_vision" + old, "reboot off=1" + old, "hdr" + old, "night_vision off=1 on=0 inverted" + old, " " + old, "none more" + old, "swap 2.5" + old, "swap" + old, QString(old).replace("by_hand", "perhaps").prepend("none"), QString(old).replace("by_hand", "compared compared").prepend("none"), QString("none / night_vision off=0 on=1 auto=2 / by_hand"), QString("none / untested / by_hand"), QString("none / untested off=0 / by_hand") }) {
        settings().clear(); write(C302N, "2.3", line); Corrections c(m); const Model *n = c.model(C302N);
        CHECK(now_(n, "2.3") == "night_vision 0=off 1=on 2=auto untested invalid" && !n->property("2.3")->writable() && n->property("2.3")->obscure() && now_(n, "2.9") == "tracking untested" && corrected(C302N, "2.3") == line && c.count(C302N) == 1);
        CHECK(c.remove(C302N, "2.3") && now_(c.model(C302N), "2.3") == "night_vision 0=off 1=on 2=auto untested" && settings().allKeys().isEmpty());
    }
    settings().clear(); write(C302N, "2.5", "swap 9.9 / untested time_stamp hdr / by_hand by_hand"); write(C302N, "2.7", "low_light_colour"); write(C302N, "9.8", "none"); write("some.model", "2.1", "none"); write(C302N, "5.1", "swap 2.9 / untested motion_detection tracking / by_hand by_hand");
    { Corrections c(m); const Model *n = c.model(C302N); CHECK(now_(n, "2.5").endsWith("outdated") && now_(n, "2.7").endsWith("invalid") && now_(n, "5.1").endsWith("invalid") && now_(n, "2.9") == "tracking untested invalid" && !n->property("9.8") && !corrected(C302N, "9.8").isEmpty()); }      /* half of a swap is gone; the wrong order of a swap locks both; what there is no property for is left alone */
    settings().clear(); write(C302N, "2.5", "swap 5.1 / untested time_stamp motion_detection / by_hand by_hand"); write(C302N, "5.1", "motion_detection inverted / untested motion_detection / by_hand");
    { Corrections c(m); CHECK(now_(c.model(C302N), "2.5") == "time_stamp untested invalid" && now_(c.model(C302N), "5.1") == "motion_detection untested invalid"); }       /* one property in two lines */

    /* one name twice would write two properties with one click */
    const auto clash = [&](std::initializer_list<const char *> locked, const char *free) { Corrections c(m); QSet<QString> names; for (const Setting &s : c.model(C302N)->settings) names << s.name; CHECK(names.size() == c.model(C302N)->settings.size()); for (const char *id : locked) CHECK(now_(c.model(C302N), id) == now_(c.original(C302N), id) + " clash"); CHECK(!now_(c.model(C302N), free).endsWith("clash")); };
    settings().clear(); write(C302N, "2.5", "tracking / untested time_stamp / by_hand"); clash({ "2.5", "2.9" }, "2.7");                                                /* a line and the definition */
    { Corrections c(m); CHECK(c.remove(C302N, "2.9") && now_(c.model(C302N), "2.9") == "tracking untested" && now_(c.model(C302N), "2.5") == "time_stamp untested"); }       /* the one without a line can be put right, too */
    settings().clear(); write(C302N, "2.5", "wdr / untested time_stamp / by_hand"); write(C302N, "2.7", "wdr / untested low_light_colour / compared"); clash({ "2.5", "2.7" }, "2.9");       /* two lines */
    write(C302N, "2.9", "time_stamp / untested tracking / by_hand"); clash({ "2.5", "2.7", "2.9" }, "5.1");                                                                 /* a third one, only after the first two have their names back */
    settings().clear(); write(C302N, "2.5", "swap 5.1 / untested time_stamp motion_detection / compared compared"); write(C302N, "2.9", "time_stamp / untested tracking / by_hand"); clash({ "2.5", "5.1", "2.9" }, "2.7");      /* a swap goes as a whole */

    /* a new version of the module has another definition */
    const auto next = [&](const char *id, const QString &line, const char *definition, bool tested) {
        settings().clear(); write("x", id, line); const QJsonObject o = json(QByteArray(R"({"x":{"power":{"id":"2.1","type":"bool"},)") + definition + "}}"); return Corrections(tested ? models_read(o) : models_read(QJsonObject(), o)); };
    const char *const night = R"("night_vision":{"id":"2.3","type":"choice","values":{"off":0,"on":1,"auto":2}})", *const other = R"("night_vision":{"id":"2.3","type":"choice","values":{"off":1,"on":0,"auto":2}})", *const third = R"("night_vision":{"id":"2.3","type":"choice","values":{"off":2,"on":0,"auto":1}})";
    const QString mine = "night_vision on=0 off=1 auto=2 / untested night_vision off=0 on=1 auto=2 / ", right = "night_vision off=0 on=1 auto=2 / untested night_vision off=0 on=1 auto=2 / ";
    { auto c = next("2.3", mine + "compared", R"("night_vision":{"id":"2.3","type":"choice","values":{"off":0,"on":1,"auto":2},"doubt":true})", false); CHECK(now_(c.model("x"), "2.3") == "night_vision 0=on 1=off 2=auto compared corrected" && c.takeNews().isEmpty()); }        /* the same meaning */
    for (const char *how : { "compared", "by_hand" }) {
        const bool compared = *how == 'c';
        { auto c = next("2.3", mine + how, other, false); const auto n = c.takeNews(); CHECK(n.size() == 1 && n[0].model == "x" && n[0].name == "night_vision" && c.takeNews().isEmpty() && c.count("x") == 0 && now_(c.model("x"), "2.3") == QString("night_vision 0=on 1=off 2=auto ") + (compared ? "compared" : "untested"));    /* what the user has said */
          CHECK(corrected("x", "2.3") == (compared ? "night_vision on=0 off=1 auto=2 / untested night_vision on=0 off=1 auto=2 / compared" : "")); Corrections again(models_read(QJsonObject(), json(QByteArray(R"({"x":{"power":{"id":"2.1","type":"bool"},)") + other + "}}"))); CHECK(again.takeNews().isEmpty() && now_(again.model("x"), "2.3") == now_(c.model("x"), "2.3")); }
        { auto c = next("2.3", mine + how, other, true); CHECK(c.takeNews().size() == 1 && now_(c.model("x"), "2.3") == "night_vision 0=on 1=off 2=auto tested"); }
        { auto c = next("2.3", right + how, night, true); CHECK(c.takeNews().isEmpty() && corrected("x", "2.3").isEmpty() && now_(c.model("x"), "2.3") == "night_vision 0=off 1=on 2=auto tested"); }        /* it was compared for everybody now */
        /* it is tested now and still says the opposite, or it says something else: neither of them is taken without asking */
        for (int i = 0; i < 3; i++) {
            auto c = next("2.3", (i == 2 ? right : mine) + how, i ? third : night, !i); const QString line = corrected("x", "2.3");
            CHECK(now_(c.model("x"), "2.3") == now_(c.original("x"), "2.3") + " outdated" && c.takeNews().isEmpty() && c.count("x") == 1 && line == (i == 2 ? right : mine) + how);
            CHECK(c.keep("x", "2.3") && now_(c.model("x"), "2.3") == QString(i == 2 ? "night_vision 0=off 1=on 2=auto " : "night_vision 0=on 1=off 2=auto ") + (compared ? "compared" : "untested") + " corrected" && !c.keep("x", "2.3") && corrected("x", "2.3").contains(i ? "untested night_vision on=0 auto=1 off=2" : " tested night_vision off=0 on=1 auto=2"));
            write("x", "2.3", line); auto d = next("2.3", line, i ? third : night, !i); CHECK(d.remove("x", "2.3") && now_(d.model("x"), "2.3") == now_(d.original("x"), "2.3"));
        }
    }
    { auto c = next("2.3", mine + "compared", R"("night_vision":{"id":"2.3","type":"choice","values":{"off":4,"on":5}})", false); CHECK(now_(c.model("x"), "2.3").endsWith("outdated") && !c.keep("x", "2.3") && now_(c.model("x"), "2.3").endsWith("outdated")); }        /* it cannot be kept: there are no such numbers */
    { auto c = next("2.5", "swap 2.9 / untested time_stamp hdr / compared by_hand", R"("hdr":{"id":"2.5","type":"bool"},"time_stamp":{"id":"2.9","type":"bool"})", false); CHECK(c.takeNews().size() == 2 && now_(c.model("x"), "2.5") == "hdr compared" && now_(c.model("x"), "2.9") == "time_stamp untested" && corrected("x", "2.5") == "hdr / untested hdr / compared" && corrected("x", "2.9").isEmpty()); }
    { auto c = next("2.5", "swap 2.9 / untested time_stamp hdr / compared by_hand", R"("time_stamp":{"id":"2.5","type":"bool"})", false); CHECK(now_(c.model("x"), "2.5") == "time_stamp untested outdated"); }
    { auto c = next("2.5", "none / untested time_stamp / by_hand", R"("time_stamp":{"id":"2.5","type":"bool"})", true); CHECK(now_(c.model("x"), "2.5") == "time_stamp tested outdated" && c.keep("x", "2.5") && now_(c.model("x"), "2.5") == "2.5 tested useless corrected"); }
    /* half of the swap was compared for everybody */
    { settings().clear(); const auto y = models_read(json(R"({"x":{"time_stamp":{"id":"2.5","type":"bool"}}})"), json(R"({"x":{"hdr":{"id":"2.9","type":"bool"}}})")); { Corrections c(y); CHECK(c.set("x", "2.9", swapped("2.5")) && corrected("x", "2.5") == "swap 2.9 / tested time_stamp untested hdr / by_hand by_hand"); } Corrections c(y); CHECK(now_(c.model("x"), "2.5") == "hdr untested corrected" && now_(c.model("x"), "2.9") == "time_stamp untested corrected"); }
    settings().clear();
}

/* The same in use: what is known and what waits belongs to the old meaning. */
static void corrections()
{
    fresh(); const QJsonObject more = untested();
    Cam a("11", 2, C201), b("12", 11, C201), other("13", 2), u("14", 2, C302N); S s(models(), nullptr, more);
    cloud.values = { { "11/2.1", true }, { "11/2.5", true }, { "11/2.7", false }, { "11/2.11", 0 }, { "11/2.3", 2 } }; s.read("11"); settle();
    CHECK(s.known("11", "card_recording").value == QVariant("never") && s.known("11", "card_recording").raw == QJsonValue(0) && s.want("12", "card_recording", "never") && s.want("12", "time_stamp", false) && s.want("13", "hdr", true)); settle(); const int n = count(); const int v = s.version();
    settings().setValue("camera/88/known/card_recording", "never"); settings().setValue("camera/88/read/card_recording", 5); settings().setValue("camera/88/wanted/card_recording", "never");      /* of a camera that is not there now */
    CHECK(!s.correct(C201, "2.11", named("card_recording", "never=2 motion=1 always=7")) && !s.correct("some.model", "2.1", named("hdr")) && s.version() == v && count() == n);
    CHECK(s.correct(C201, "2.11", named("card_recording", "never=2 motion=1 always=0", true)) && s.version() != v && !s.known("11", "card_recording").value.isValid() && s.known("11", "time_stamp").value == QVariant(true) && s.reading("11") && !s.reading("12")); settle();
    CHECK(count() == n + 1 && line(last()).startsWith("get 2.1 2.11 ") && s.known("11", "card_recording").value == QVariant("always") && stored("known/card_recording").isEmpty() && stored("known/2.11") == "0" && stored("known/time_stamp") == "true");
    { const auto d = s.takeDropped(); CHECK(d.size() == 1 && d[0].did == "12" && d[0].name == "card_recording" && s.takeDropped().isEmpty() && s.change("12", "card_recording").state == S::Settled && s.change("12", "time_stamp").value == QVariant(false) && !settings().contains("camera/12/wanted/card_recording") && settings().contains("camera/12/wanted/time_stamp")); }
    { Cam late("88", 11, C201); CHECK(!s.known("88", "card_recording").value.isValid() && s.change("88", "card_recording").state == S::Settled && !settings().contains("camera/88/wanted/card_recording")); }
    /* the camera gets the number of the new meaning. Such a change waits for the camera, but not over a restart */
    step(s, 5); s.takeApplied(); CHECK(s.want("11", "card_recording", "never") && !settings().contains("camera/11/wanted/card_recording")); settle(); CHECK(line(last()) == "set 2.11=2"); step(s, 5); CHECK(s.known("11", "card_recording").value == QVariant("never") && s.takeApplied().size() == 1);
    CHECK(s.want("12", "card_recording", "always") && s.change("12", "card_recording").state == S::Waiting && !settings().contains("camera/12/wanted/card_recording"));
    settings().setValue("camera/12/wanted/card_recording", "never"); { S t(models(), nullptr, more); CHECK(t.change("12", "card_recording").state == S::Settled && t.change("12", "time_stamp").state == S::Waiting && !settings().contains("camera/12/wanted/card_recording") && t.known("11", "card_recording").value == QVariant("never")); }
    b.con.state = 2; step(s); { bool sent = false; for (const Sent &r : cloud.sent) sent = sent || line(r).contains("2.11=0"); CHECK(sent); } step(s, 5); s.takeApplied();
    /* names that go to another property */
    CHECK(s.correct(C201, "2.5", swapped("2.7"))); settle(); CHECK(s.known("11", "time_stamp").value == QVariant(false) && s.known("11", "low_light_colour").value == QVariant(true) && s.known("11", "time_stamp").raw == QJsonValue(false));
    CHECK(s.uncorrect(C201, "2.7")); settle(); CHECK(s.known("11", "time_stamp").value == QVariant(true) && stored("known/time_stamp") == "true" && !s.uncorrect(C201, "2.7") && s.uncorrect(C201) && !s.uncorrect(C201) && !s.uncorrect("some.model")); settle(); CHECK(s.known("11", "card_recording").value == QVariant("always") && s.corrections().count(C201) == 0);
    /* one that is locked is read, and is never written */
    CHECK(s.correct(C201, "2.5", plainly(Correction::Useless))); settle(); CHECK(s.known("11", "2.5").value == QVariant(true) && !s.want("11", "2.5", false) && !s.want("11", "time_stamp", false)); s.uncorrect(C201); settle();
    /* nor one that nobody has compared, so far */
    s.read("14"); settle(); CHECK(!s.want("14", "power", true) && !s.want("14", "card_recording", "never"));
    /* values without a meaning, unexpected ones, and those that the camera does not give */
    { QMutexLocker l(&cloud.lock); cloud.values["14/2.11"] = 3; cloud.values["14/2.3"] = 9; cloud.values["14/5.4"] = "8:00"; cloud.values["14/2.5"] = true; cloud.codes["14/2.9"] = -704040003; } s.read("14"); settle();
    CHECK(!s.known("14", "card_recording").value.isValid() && s.known("14", "card_recording").raw == QJsonValue(3) && s.known("14", "night_vision").raw == QJsonValue(9) && !s.known("14", "night_vision").value.isValid() && s.known("14", "motion_from").raw == QJsonValue("8:00") && s.known("14", "tracking").code == -704040003 && s.known("14", "time_stamp").value == QVariant(true));
    CHECK(settings().value("camera/14/known/2.5").toString() == "true" && !settings().contains("camera/14/known/2.3") && !settings().contains("camera/14/known/5.4") && !settings().contains("camera/14/known/2.11") && !settings().contains("camera/14/known/time_stamp"));       /* 3 is not listed for this model */
    CHECK(s.known("11", "power").code == 0);

    b.con.state = 11;
    /* an answer that was asked for with the old meaning, and the camera is asked again */
    const auto late = [&](const char *did, std::function<void()> begin, std::function<void()> change) { { QMutexLocker l(&cloud.lock); cloud.sent.clear(); cloud.done = 0; cloud.delay = 80; } begin(); CHECK(wait([] { return count() == 1; })); change(); wait([] { return cloud.done >= 1; }); { QMutexLocker l(&cloud.lock); cloud.delay = 0; } settle(); CHECK(last().path.endsWith("get") && last().params[0].toObject().value("did") == QJsonValue("11") && cloud.sent[0].params[0].toObject().value("did") == QJsonValue(did)); };
    late("11", [&] { s.read("11"); }, [&] { CHECK(s.correct(C201, "2.5", named("time_stamp", nullptr, true, true))); }); CHECK(count() == 2 && s.known("11", "time_stamp").value == QVariant(false));
    s.takeApplied(); late("11", [&] { s.want("11", "time_stamp", true); }, [&] { CHECK(s.uncorrect(C201)); }); step(s, 5); step(s, 50); CHECK(count() == 2 && s.takeApplied().isEmpty() && s.change("11", "time_stamp").state == S::Settled && s.takeDropped().size() == 1 && s.known("11", "time_stamp").value == QVariant(false));
    late("13", [&] { s.read("13"); }, [&] { CHECK(s.correct(C201, "2.5", named("time_stamp", nullptr, true, true))); }); CHECK(count() == 2);        /* another model */
}

/* ---- trials ---- */

static void put(const char *id, const QJsonValue &v) { QMutexLocker l(&cloud.lock); cloud.values[id] = v; }
static int sets() { QMutexLocker l(&cloud.lock); int n = 0; for (const Sent &r : cloud.sent) n += r.path.endsWith("set"); return n; }
static Sent lastSet() { QMutexLocker l(&cloud.lock); for (int i = cloud.sent.size() - 1; i >= 0; i--) if (cloud.sent[i].path.endsWith("set")) return cloud.sent[i]; return Sent(); }
static QByteArray onDisk() { QFile f(settings().fileName()); return f.open(QIODevice::ReadOnly) ? f.readAll().replace("\r\n", "\n") : QByteArray(); }
static QString before(const char *id) { return stored((QByteArray("before/") + id).constData()); }
static void usual() { fresh(); for (const auto &v : QVector<QPair<const char *, QJsonValue>>{ { "2.1", true }, { "2.3", 0 }, { "2.4", 0 }, { "2.5", true }, { "2.7", false }, { "2.9", false }, { "2.11", 2 }, { "3.1", 0 }, { "3.2", 1000 }, { "3.3", 500 }, { "3.4", 500 }, { "3.5", true }, { "4.1", true }, { "5.1", true }, { "5.2", 5 }, { "5.3", 1 }, { "5.4", "08:00:00" }, { "5.5", "20:00:00" } }) put((QByteArray("11/") + v.first).constData(), v.second); }
/* A camera of an untested model, and settings that have read it. */
struct T { Cam a; S s; T() : a("11", 2, C302N), s(models(), nullptr, untested()) { s.understand(C302N); s.read("11"); settle(); { QMutexLocker l(&cloud.lock); cloud.sent.clear(); cloud.done = 0; } } S::Trial of(const char *name) { return s.trial("11", name); } void looks() { step(s, 2); step(s, 3); step(s, 5); } };

static void trying()
{
    /* what has to be there first */
    usual();
    {
        Cam a("11", 2, C302N); S s(models(), nullptr, untested()); CHECK(!s.want("11", "time_stamp", false)); s.read("11"); settle(); CHECK(s.known("11", "time_stamp").value == QVariant(true));
        CHECK(!S::understood(C302N) && !s.want("11", "time_stamp", false)); const int v = s.version(); s.understand(C302N); CHECK(S::understood(C302N) && !S::understood("isa.camera.hlc6") && s.version() != v);
        a.con.state = 11; CHECK(!s.want("11", "time_stamp", false)); a.con.state = 1; CHECK(!s.want("11", "time_stamp", false)); a.con.state = 2;
        CHECK(!s.want("11", "time_stamp", true) && !s.want("11", "time_stamp", 0) && !s.want("11", "card_recording", "never") && !s.want("11", "card_status", "full") && !s.goBack("11", "time_stamp") && !s.keep("11", "time_stamp"));        /* it has this value already; not a value; to be compared first; nothing to go back to */
        put("11/2.3", 7); cloud.codes["11/2.5"] = -704040003; s.read("11"); settle(); CHECK(!s.want("11", "night_vision", "on") && !s.want("11", "time_stamp", false)); cloud.codes.clear();
        step(s, 4000); CHECK(sets() == 0 && !settings().allKeys().join(' ').contains("before") && !settings().allKeys().join(' ').contains("wanted") && !s.trying("11") && !s.tried("11"));
    }
    /* the whole way: all is read, the old value is on the disk, then one request, then three looks whatever they show; and back */
    usual();
    {
        T t; static bool good; good = false; cloud.then = [](const QJsonArray &) { good = onDisk().contains("\n11\\before\\2.5=sent true false\n"); };
        CHECK(t.s.want("11", "time_stamp", false) && t.of("time_stamp").state == S::Trial::Running && t.s.trying("11") && t.s.change("11", "time_stamp").state == S::Sending && t.s.change("11", "time_stamp").value == QVariant(false) && !t.s.want("11", "low_light_colour", true) && !t.s.want("11", "time_stamp", true)); settle();
        CHECK(count() == 2 && cloud.sent[0].path.endsWith("get") && cloud.sent[0].params.size() == 18 && line(last()) == "set 2.5=false" && good && before("2.5") == "sent true false" && t.s.tried("11"));
        for (int look : { 2, 3, 5 }) { CHECK(t.of("time_stamp").state == S::Trial::Running && !t.s.keep("11", "time_stamp") && !t.s.goBack("11", "time_stamp")); const int n = count(); step(t.s, look - 1); CHECK(count() == n); step(t.s, 1); CHECK(count() == n + 1 && last().params.size() == 18 && last().path.endsWith("get")); }
        const S::Trial r = t.of("time_stamp"); CHECK(r.state == S::Trial::Done && !r.back && r.before == QJsonValue(true) && r.tried == QJsonValue(false) && r.also.isEmpty() && !r.off && !r.recording && r.seconds == -1 && !t.s.trying("11") && t.s.tried("11") && t.s.takeApplied().isEmpty() && t.s.change("11", "time_stamp").state == S::Settled && t.s.known("11", "time_stamp").value == QVariant(false));
        step(t.s, 100000); CHECK(sets() == 1 && count() == 5 && t.of("time_stamp").state == S::Trial::Done && before("2.5") == "sent true false" && t.s.takeUnfinished().isEmpty());
        /* another trial of the same setting, and of a second one: the first value stays */
        CHECK(t.s.want("11", "time_stamp", true)); settle(); t.looks(); CHECK(before("2.5") == "sent true true" && t.of("time_stamp").before == QJsonValue(true)); CHECK(t.s.want("11", "time_stamp", false)); settle(); t.looks();
        cloud.then = nullptr; CHECK(t.s.want("11", "night_vision", "auto")); settle(); t.looks(); CHECK(before("2.3") == "sent 0 2" && before("2.5") == "sent true false" && t.of("night_vision").state == S::Trial::Done && t.of("time_stamp").state == S::Trial::Done);
        CHECK(t.s.keep("11", "time_stamp") && before("2.5").isEmpty() && t.of("time_stamp").state == S::Trial::None && !t.s.keep("11", "time_stamp") && t.s.tried("11"));
        const int n = count(); CHECK(t.s.goBack("11", "night_vision") && t.s.change("11", "night_vision").value == QVariant("off") && t.of("night_vision").back); settle(); CHECK(count() == n + 1 && line(last()) == "set 2.3=0" && before("2.3") == "sent 0 2"); step(t.s, 2);
        CHECK(count() == n + 2 && before("2.3").isEmpty() && t.of("night_vision").state == S::Trial::None && !t.s.tried("11") && t.s.known("11", "night_vision").value == QVariant("off")); step(t.s, 4000); CHECK(count() == n + 2);
    }
    /* the way back does not look at the meaning: this one was corrected in between, and is even locked now */
    usual();
    {
        T t; t.s.want("11", "night_vision", "auto"); settle(); t.looks(); CHECK(t.s.correct(C302N, "2.3", named("night_vision", "off=2 on=1 auto=0"))); settle(); CHECK(t.s.known("11", "night_vision").value == QVariant("off") && t.of("night_vision").before == QJsonValue(0));
        CHECK(t.s.correct(C302N, "2.3", plainly(Correction::Useless)) && t.of("2.3").state == S::Trial::Done && t.s.goBack("11", "2.3")); settle(); CHECK(line(lastSet()) == "set 2.3=0"); step(t.s, 2); CHECK(before("2.3").isEmpty());
    }
    /* a number without a meaning is no choice, but the way back to it is open */
    usual(); { T t; CHECK(t.s.correct(C302N, "2.3", named("night_vision", "on=1 auto=2"))); settle(); CHECK(!t.s.known("11", "night_vision").value.isValid() && t.s.want("11", "night_vision", "auto")); settle(); t.looks(); CHECK(t.s.goBack("11", "night_vision") && !t.s.change("11", "night_vision").value.isValid()); settle(); CHECK(line(last()) == "set 2.3=0"); }
}

/* Nothing is sent that is not on the disk before. */
static void notStored()
{
    usual(); T t; settings().sync(); const std::wstring f = settings().fileName().toStdWString(); CHECK(SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(t.s.want("11", "time_stamp", false)); settle(); step(t.s, 5); CHECK(sets() == 0 && t.of("time_stamp").state == S::Trial::Failed && t.of("time_stamp").problem == S::NotStored && t.of("time_stamp").before.isUndefined() && !t.s.trying("11") && !t.s.tried("11"));
    SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL); settings().sync(); CHECK(!onDisk().contains("before")); CHECK(t.s.want("11", "time_stamp", false)); settle(); CHECK(sets() == 1 && onDisk().contains("\n11\\before\\2.5=sent true false\n")); t.looks();
    /* one that is not written for the second time leaves the first one as it is */
    SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_READONLY); t.s.want("11", "time_stamp", true); settle(); step(t.s, 5); CHECK(sets() == 1 && t.of("time_stamp").problem == S::NotStored && t.of("time_stamp").before == QJsonValue(true)); SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL); settings().sync(); CHECK(t.s.goBack("11", "time_stamp")); settle(); CHECK(sets() == 2);
}

/* Whatever goes wrong, there is no second request, and the old value stays until the user decides. */
static void failing()
{
    struct Way { std::function<void()> begin; S::Trial::State state; S::Problem problem; int code; };
    const Way ways[] = {
        { [] { cloud.refuses = -704030023; }, S::Trial::Failed, S::Refused, -704030023 }, { [] { cloud.refuses = -704042011; }, S::Trial::Failed, S::Refused, -704042011 },
        { [] { cloud.keeps = true; }, S::Trial::Failed, S::NotTaken, 0 }, { [] { cloud.keeps = cloud.deaf = true; }, S::Trial::Failed, S::NoAnswer, 0 }, { [] { cloud.deaf = true; }, S::Trial::Done, S::NoProblem, 0 } };
    for (const Way &w : ways) {
        usual(); T t; w.begin(); CHECK(t.s.want("11", "time_stamp", false)); settle(); t.looks();
        const S::Trial r = t.of("time_stamp"); CHECK(r.state == w.state && r.problem == w.problem && r.code == w.code && r.before == QJsonValue(true) && before("2.5") == "sent true false" && t.s.change("11", "time_stamp").state == S::Settled); const int n = count();
        for (int i = 0; i < 6; i++) step(t.s, 300); t.a.con.state = 11; step(t.s, 5); t.a.con.state = 2; step(t.s, 5); step(t.s, 4000); CHECK(sets() == 1 && count() == n && before("2.5") == "sent true false");
    }
    /* nothing can be read: nothing is sent; or after it: the end is not known */
    usual(); { T t; cloud.silent = true; t.s.want("11", "time_stamp", false); settle(); step(t.s, 100); CHECK(count() == 1 && t.of("time_stamp").state == S::Trial::Failed && t.of("time_stamp").problem == S::NotRead && t.of("time_stamp").before.isUndefined() && before("2.5").isEmpty()); }
    usual(); { T t; put("11/2.5", 5); t.s.want("11", "time_stamp", false); settle(); CHECK(sets() == 0 && t.of("time_stamp").problem == S::NotRead); }
    usual(); { T t; cloud.then = [](const QJsonArray &) { cloud.silent = true; }; t.s.want("11", "time_stamp", false); settle(); t.looks(); CHECK(sets() == 1 && t.of("time_stamp").state == S::Trial::Failed && t.of("time_stamp").problem == S::NoAnswer && before("2.5") == "sent true false"); }
    /* the camera has it only at the last look, or loses it again */
    usual(); { T t; cloud.keeps = true; t.s.want("11", "time_stamp", false); settle(); step(t.s, 2); step(t.s, 3); put("11/2.5", false); step(t.s, 5); CHECK(t.of("time_stamp").state == S::Trial::Done); }
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); step(t.s, 2); step(t.s, 3); put("11/2.5", true); step(t.s, 5); CHECK(t.of("time_stamp").state == S::Trial::Failed && t.of("time_stamp").problem == S::NotTaken && t.s.tried("11")); }
    /* the way back fails: once, too; the user can ask for it again */
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); t.looks(); cloud.keeps = true; CHECK(t.s.goBack("11", "time_stamp")); settle(); t.looks(); step(t.s, 4000); const S::Trial r = t.of("time_stamp"); CHECK(sets() == 2 && r.state == S::Trial::Failed && r.back && r.problem == S::NotTaken && r.before == QJsonValue(true) && before("2.5") == "sent true false"); cloud.keeps = false; CHECK(t.s.goBack("11", "time_stamp")); settle(); step(t.s, 2); CHECK(sets() == 3 && !t.s.tried("11")); }

    /* the camera goes away before a second trial is sent: that has nothing to do with it, and the first value stays */
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); t.looks(); step(t.s, 100); cloud.delay = 80; t.s.want("11", "time_stamp", true); CHECK(wait([] { return count() == 6; })); t.a.con.state = 11; wait([] { return cloud.done == 6; }); settle(); cloud.delay = 0; step(t.s, 2); const S::Trial r = t.of("time_stamp"); CHECK(sets() == 1 && r.state == S::Trial::Failed && r.problem == S::Unreachable && !r.off && r.before == QJsonValue(true) && before("2.5") == "sent true false" && t.s.takeUnfinished().isEmpty()); }
    /* the camera goes away: before the request, after it, and on the way back */
    usual(); { T t; cloud.delay = 80; t.s.want("11", "time_stamp", false); CHECK(wait([] { return count() == 1; })); t.a.con.state = 11; wait([] { return cloud.done == 1; }); settle(); cloud.delay = 0; step(t.s, 2); CHECK(t.of("time_stamp").state == S::Trial::Failed && t.of("time_stamp").problem == S::Unreachable && !t.s.trying("11") && !t.s.goBack("11", "time_stamp")); t.a.con.state = 2; step(t.s, 5); step(t.s, 4000); CHECK(count() == 1 && before("2.5").isEmpty() && t.s.takeUnfinished().isEmpty()); }
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); t.a.con.state = 11; step(t.s, 2); const S::Trial r = t.of("time_stamp"); CHECK(r.state == S::Trial::Unfinished && r.off && r.seconds == -1 && !t.s.trying("11") && t.s.takeUnfinished() == QVector<QByteArray>{ "11" } && t.s.takeUnfinished().isEmpty() && !t.s.goBack("11", "time_stamp")); t.a.con.state = 2; step(t.s, 5); step(t.s, 4000); CHECK(sets() == 1 && count() == 2 && t.s.goBack("11", "time_stamp")); settle(); step(t.s, 2); CHECK(sets() == 2 && !t.s.tried("11")); }
    usual(); { T t; cloud.delay = 80; t.s.want("11", "time_stamp", false); CHECK(wait([] { return count() == 2; })); FakeCamera *c = t.a.camera; t.a.camera = nullptr; t.s.step(); wait([] { return cloud.done == 2; }); settle(); cloud.delay = 0; step(t.s, 2); t.a.camera = c; step(t.s, 5); CHECK(count() == 2 && t.of("time_stamp").state == S::Trial::Unfinished && !t.of("time_stamp").off && before("2.5") == "sent true false"); }        /* logged out while the request was on its way */
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); t.looks(); t.s.goBack("11", "time_stamp"); settle(); t.a.con.state = 11; step(t.s, 2); t.a.con.state = 2; step(t.s, 4000); CHECK(sets() == 2 && t.of("time_stamp").state == S::Trial::Unfinished && t.of("time_stamp").back && before("2.5") == "sent true false"); }
}

/* The app ends at any time. */
static void unfinished()
{
    const auto again = [](const QString &line, const QJsonValue &has, std::function<void(T &)> f) { usual(); settings().setValue("camera/11/before/2.5", line); put("11/2.5", has); T t; f(t); CHECK(sets() == 0); };
    again("sent true false", false, [](T &t) { CHECK(t.of("time_stamp").state == S::Trial::Unfinished && t.of("time_stamp").before == QJsonValue(true) && t.of("time_stamp").tried == QJsonValue(false) && t.s.takeUnfinished().size() == 1 && t.s.tried("11") && !t.s.trying("11")); step(t.s, 5); step(t.s, 4000); });       /* nothing is written without being asked for */
    again("sent true false", true, [](T &t) { CHECK(t.of("time_stamp").state == S::Trial::Unfinished && before("2.5") == "sent true false"); });      /* the camera can still take it */
    again("held true false", true, [](T &t) { CHECK(t.of("time_stamp").state == S::Trial::None && before("2.5").isEmpty() && t.s.takeUnfinished().isEmpty() && !t.s.tried("11")); });        /* it was never sent */
    again("held true false", false, [](T &t) { CHECK(t.of("time_stamp").state == S::Trial::Unfinished && before("2.5") == "held true false"); });
    for (const char *line : { "", "true false", "sent true", "gone true false", "sent 1 0", "sent yes no", "sent true false x", "sent  false" }) again(line, false, [](T &t) { CHECK(t.of("time_stamp").state == S::Trial::None && !t.s.goBack("11", "time_stamp") && !t.s.tried("11")); });
    usual(); settings().setValue("camera/11/before/2.3", "sent 7 1"); settings().setValue("camera/11/before/3.1", "sent 1 0"); settings().setValue("camera/11/before/9.9", "sent 1 0"); settings().setValue("camera/11/before/5.2", "sent 31 5"); { T t; CHECK(!t.s.tried("11") && !t.s.goBack("11", "night_vision") && !t.s.goBack("11", "card_status")); }        /* what no definition allows */
    /* before the camera was read, one that was not sent is not told; the camera with an old trial is found at the start */
    usual(); settings().setValue("camera/11/before/2.5", "held true false"); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); step(s); CHECK(s.trial("11", "time_stamp").state == S::Trial::None && !s.tried("11") && s.takeUnfinished().isEmpty()); }
    settings().setValue("camera/11/before/2.5", "sent true false"); { S s(models(), nullptr, untested()); step(s); CHECK(s.takeUnfinished().isEmpty()); Cam a("11", 11, C302N); step(s); CHECK(s.takeUnfinished().size() == 1 && count() == 0 && before("2.5") == "sent true false"); }
    /* The app ended in the middle of a comparison. Once the camera is there it is read, but not at once: the change can still be on its way. The user is told if something is still changed; nothing is written. */
    const auto compared = [](const QJsonValue &recording) { usual(); settings().setValue("camera/11/before/2.11", "held 2 2"); settings().setValue("camera/11/before/2.5", "held true true"); put("11/2.11", recording); };
    compared(0); { S s(models(), nullptr, untested()); Cam a("11", 11, C302N); step(s); step(s, 4000); CHECK(count() == 0 && s.takeUnfinished().isEmpty()); a.con.state = 2; step(s);
      CHECK(count() == 1 && last().path.endsWith("/get") && s.takeUnfinished() == QVector<QByteArray>{ "11" } && s.trial("11", "card_recording").state == S::Trial::Unfinished && before("2.11") == "held 2 2" && before("2.5").isEmpty());
      step(s, 5); step(s, 4000); CHECK(count() == 1 && s.takeUnfinished().isEmpty() && sets() == 0); }
    compared(2); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); step(s); step(s, 9); CHECK(count() == 0); step(s, 1); CHECK(count() == 1 && s.takeUnfinished().isEmpty() && !s.tried("11") && !settings().allKeys().join(' ').contains("before")); step(s, 4000); CHECK(count() == 1); }
    compared(0); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); s.read("11"); settle(); CHECK(s.takeUnfinished().size() == 1); step(s); CHECK(count() == 1 && before("2.5") == "held true true"); step(s, 10); CHECK(count() == 2 && s.takeUnfinished().isEmpty() && before("2.5").isEmpty() && before("2.11") == "held 2 2"); step(s, 4000); CHECK(count() == 2); }      /* the user was faster */
    for (const bool user : { false, true }) { compared(2); Cam a("11", 2, C302N); S s(models(), nullptr, untested()); step(s); if (user) { s.read("11"); settle(); } CHECK(before("2.11") == "held 2 2" && !s.tried("11")); put("11/2.11", 0); step(s, 10); step(s, 1); CHECK(s.takeUnfinished().size() == 1 && s.tried("11") && before("2.11") == "held 2 2"); }      /* the change arrives after the start */
    compared(0); settings().setValue("camera/11/before/2.5", "sent true false"); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); step(s); CHECK(s.takeUnfinished().size() == 1); step(s, 10); CHECK(count() == 1 && s.takeUnfinished().isEmpty() && s.trial("11", "card_recording").state == S::Trial::Unfinished); }      /* a trial, too: one message */
    compared(0); put("11/2.5", false); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); step(s); step(s, 10); CHECK(s.takeUnfinished().size() == 1 && s.trial("11", "time_stamp").state == S::Trial::Unfinished && s.trial("11", "card_recording").state == S::Trial::Unfinished); }      /* two settings, one message */
    compared(0); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); step(s); cloud.silent = true; step(s, 10); { QMutexLocker l(&cloud.lock); cloud.silent = false; } const int n = count(); a.con.state = 11; step(s, 30); step(s, 300); step(s, 1800); CHECK(count() == n && s.takeUnfinished().isEmpty()); a.con.state = 2; step(s); CHECK(count() > n && s.takeUnfinished().size() == 1); }      /* offline meanwhile: that does not count as asked */
    /* no answer, or one without this setting: again later, but not all the time */
    for (const bool silent : { true, false }) { compared(0); Cam a("11", 2, C302N); S s(models(), nullptr, untested()); { QMutexLocker l(&cloud.lock); cloud.silent = silent; if (!silent) cloud.codes["11/2.11"] = -704042011; } step(s); step(s, 10); const int n = count(); CHECK(n > 0); step(s, 5); step(s, 20); CHECK(count() == n && s.takeUnfinished().isEmpty() && before("2.11") == "held 2 2");
      step(s, 5); const int n2 = count(); CHECK(n2 > n); step(s, 299); CHECK(count() == n2); step(s, 1); const int n3 = count(); CHECK(n3 > n2); for (int k = 0; k < 2; k++) { const int c = count(); step(s, 1799); CHECK(count() == c); step(s, 1); CHECK(count() > c); }
      { QMutexLocker l(&cloud.lock); cloud.silent = false; cloud.codes.clear(); } step(s, 1800); CHECK(s.takeUnfinished().size() == 1); const int m = count(); step(s, 4000); CHECK(count() == m && sets() == 0); }
    /* really in the middle */
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); step(t.s, 2); } { T t; CHECK(t.of("time_stamp").state == S::Trial::Unfinished && t.s.goBack("11", "time_stamp")); settle(); step(t.s, 2); CHECK(line(lastSet()) == "set 2.5=true" && !t.s.tried("11")); }
    /* a change of a setting that was not compared is not taken from the file, even if a line there says that the user has compared it */
    usual(); settings().setValue("camera/11/wanted/time_stamp", "false"); settings().setValue("camera/11/wanted/card_recording", "always"); write(C302N, "2.11", "card_recording never=0 motion=1 always=2 / untested card_recording always=0 motion=1 never=2 doubt / compared");
    { T t; step(t.s, 5); step(t.s, 4000); CHECK(sets() == 0 && !settings().allKeys().join(' ').contains("wanted") && t.s.known("11", "card_recording").value == QVariant("always")); }
}

/* What else happens to the camera. */
static void sideEffects()
{
    usual(); { T t; cloud.then = [](const QJsonArray &) { cloud.values["11/2.7"] = true; cloud.values["11/3.3"] = 400; cloud.values["11/3.1"] = 2; }; t.s.want("11", "time_stamp", false); settle(); t.looks(); const S::Trial r = t.of("time_stamp"); CHECK(r.also.toSet() == QSet<QString>({ "low_light_colour", "card_status" }) && !r.off && !r.recording && r.seconds == -1); }        /* the space on the card says nothing */
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); step(t.s, 2); step(t.s, 3); CHECK(t.of("time_stamp").also.isEmpty()); put("11/2.11", 0); step(t.s, 5); CHECK(t.of("time_stamp").also == QStringList("card_recording") && t.of("time_stamp").recording && !t.of("time_stamp").off); t.s.goBack("11", "time_stamp"); put("11/2.11", 1); settle(); step(t.s, 2); CHECK(!t.s.tried("11")); }
    /* it turns the camera off, whatever its name is: after a minute the old value is written, once */
    for (int way = 0; way < 3; way++) {
        usual(); T t; if (!way) cloud.then = [](const QJsonArray &p) { cloud.values["11/2.1"] = p[0].toObject().value("value"); };
        CHECK(t.s.want("11", "time_stamp", false)); settle(); if (way == 1) t.a.con.state = 3; t.looks(); if (way == 2) { step(t.s, 40); CHECK(t.of("time_stamp").seconds == -1); t.a.con.state = 3; step(t.s, 5); }
        const int left = t.of("time_stamp").seconds; CHECK(t.of("time_stamp").off && left > 45 && left <= 60 && t.s.trying("11") && !t.s.want("11", "low_light_colour", true) && t.of("time_stamp").state == S::Trial::Done);
        step(t.s, left - 1); CHECK(sets() == 1 && t.of("time_stamp").seconds == 1); step(t.s, 1); CHECK(sets() == 2 && line(lastSet()) == "set 2.5=true"); step(t.s, 2); CHECK(!t.s.tried("11") && !t.s.trying("11")); step(t.s, 4000); CHECK(sets() == 2);
    }
    usual(); { T t; cloud.then = [](const QJsonArray &) { cloud.values["11/2.1"] = false; cloud.keeps = true; }; t.s.want("11", "time_stamp", false); settle(); t.looks(); step(t.s, 60); t.looks(); for (int i = 0; i < 5; i++) step(t.s, 61); CHECK(sets() == 2 && t.of("time_stamp").back && t.of("time_stamp").off && t.of("time_stamp").state == S::Trial::Failed && t.of("time_stamp").seconds == -1); }        /* once also if that fails */
    usual(); { T t; t.s.want("11", "time_stamp", false); settle(); t.looks(); step(t.s, 61); t.a.con.state = 3; step(t.s, 5); CHECK(!t.of("time_stamp").off && t.of("time_stamp").seconds == -1); }      /* much later that has another reason */
    usual(); { T t; t.a.con.state = 3; t.s.want("11", "time_stamp", false); settle(); t.looks(); step(t.s, 5); CHECK(!t.of("time_stamp").off); }        /* it was asleep before */

    /* "Camera on" itself: always */
    usual(); { T t; CHECK(t.s.want("11", "power", false)); settle(); CHECK(t.of("power").seconds == 60); t.looks(); CHECK(t.of("power").seconds == 50 && t.of("power").state == S::Trial::Done && !t.s.want("11", "power", true)); step(t.s, 49); CHECK(sets() == 1); step(t.s, 1); CHECK(line(lastSet()) == "set 2.1=true"); step(t.s, 2); CHECK(!t.s.tried("11")); }
    usual(); { T t; t.s.want("11", "power", false); settle(); t.looks(); CHECK(t.s.keep("11", "power") && !t.s.trying("11")); step(t.s, 100); CHECK(sets() == 1); }
    usual(); { T t; t.s.want("11", "power", false); settle(); t.looks(); CHECK(t.s.goBack("11", "power")); settle(); step(t.s, 2); CHECK(sets() == 2 && !t.s.tried("11")); step(t.s, 100); CHECK(sets() == 2); }
    usual(); { T t; cloud.refuses = -4003; t.s.want("11", "power", false); settle(); t.looks(); CHECK(t.of("power").seconds == -1 && t.of("power").state == S::Trial::Failed); step(t.s, 100); CHECK(sets() == 1); }
    usual(); { T t; t.s.want("11", "power", false); settle(); t.looks(); cloud.keeps = true; step(t.s, 50); t.looks(); CHECK(sets() == 2 && t.of("power").back && t.of("power").state == S::Trial::Failed && t.of("power").seconds == -1); for (int i = 0; i < 5; i++) step(t.s, 61); CHECK(sets() == 2); }        /* the way back fails: not again */
    usual(); { T t; t.s.want("11", "power", false); settle(); t.looks(); t.a.con.state = 11; step(t.s, 5); CHECK(t.of("power").state == S::Trial::Unfinished && t.of("power").seconds == -1 && t.s.takeUnfinished().size() == 1); t.a.con.state = 2; step(t.s, 5); step(t.s, 100); CHECK(sets() == 1 && before("2.1") == "sent true false"); }        /* offline: it is not made up for */
    usual(); { T t; t.s.want("11", "power", false); settle(); t.looks(); } { T t; step(t.s, 5); step(t.s, 100); CHECK(sets() == 0 && t.of("power").state == S::Trial::Unfinished && t.of("power").seconds == -1); }        /* nor after another start */
    /* under another name it is the same */
    usual(); { T t; CHECK(t.s.correct(C302N, "2.1", swapped("2.5"))); settle(); CHECK(t.s.risky("11", "power") && t.s.risky("11", "time_stamp") && t.s.want("11", "time_stamp", false)); settle(); CHECK(line(last()) == "set 2.1=false" && t.of("time_stamp").seconds == 60); t.looks(); t.s.keep("11", "time_stamp"); CHECK(t.s.want("11", "power", false)); settle(); CHECK(line(last()) == "set 2.5=false" && t.of("power").seconds == 60); }
    /* before which change the user is asked */
    usual(); { T t; for (const char *n : { "power", "card_recording", "motion_detection", "motion_from", "motion_to" }) CHECK(t.s.risky("11", n)); for (const char *n : { "time_stamp", "motion_interval", "nothing" }) CHECK(!t.s.risky("11", n));
      CHECK(t.s.correct(C302N, "2.11", named("card_recording", "always=0 motion=1 never=2", true))); settle(); CHECK(!t.s.risky("11", "motion_detection") && !t.s.risky("11", "card_recording") && t.s.risky("11", "power")); put("11/2.11", 1); t.s.read("11"); settle(); CHECK(t.s.risky("11", "motion_from")); Cam c("12", 2, C201); CHECK(!t.s.risky("12", "power") && !t.s.risky("99", "power")); }
}

/* Trials beside the rest: changes of tested settings, corrections, and a camera that refuses everything because of one property. */
static void beside()
{
    const QJsonObject tested = json(R"({"some.camera":{"hdr":{"id":"2.1","type":"bool"},"wdr":{"id":"2.2","type":"bool"}}})"), more = json(R"({"some.camera":{"time_stamp":{"id":"2.3","type":"bool"},"tracking":{"id":"3.1","type":"bool"}}})");
    fresh(); { Cam a("11", 2, "some.camera"); S s(tested, nullptr, more); s.understand("some.camera"); put("11/2.1", false); put("11/2.2", false); put("11/2.3", false); put("11/3.1", false); s.read("11"); settle();
      s.want("11", "hdr", true); settle(); CHECK(s.want("11", "time_stamp", true) && s.want("11", "wdr", true)); settle(); CHECK(sets() == 2 && line(lastSet()) == "set 2.3=true" && s.change("11", "wdr").state == S::Waiting); step(s, 2); step(s, 3); CHECK(sets() == 2 && s.trial("11", "time_stamp").also.isEmpty() && s.known("11", "hdr").value == QVariant(true)); step(s, 5); CHECK(s.trial("11", "time_stamp").state == S::Trial::Done && line(lastSet()) == "set 2.2=true" && s.trial("11", "hdr").state == S::Trial::None); step(s, 5); CHECK(s.takeApplied().size() == 2); }
    /* a change that the user has made a moment ago is no side effect, even if the camera makes it only now */
    fresh(); { Cam a("11", 2, "some.camera"); S s(tested, nullptr, more); s.understand("some.camera"); put("11/2.1", false); put("11/2.2", false); put("11/2.3", false); put("11/3.1", false); s.read("11"); settle(); cloud.keeps = true; s.want("11", "hdr", true); settle(); cloud.keeps = false;
      CHECK(s.want("11", "time_stamp", true)); settle(); put("11/2.1", true); step(s, 2); put("11/2.2", true); step(s, 3); step(s, 5); CHECK(s.trial("11", "time_stamp").state == S::Trial::Done && s.trial("11", "time_stamp").also == QStringList("wdr") && s.takeApplied().size() == 1); }
    /* the meaning changes while the value is read: it was chosen with the old one, so it is not sent. Later the trial goes on */
    usual(); { T t; cloud.delay = 80; t.s.want("11", "time_stamp", false); CHECK(wait([] { return count() == 1; })); CHECK(t.s.correct(C302N, "2.5", named("time_stamp", nullptr, false, true))); settle(); cloud.delay = 0; step(t.s, 5); step(t.s, 5); CHECK(sets() == 0 && t.of("time_stamp").state == S::Trial::None && t.s.takeDropped().size() == 1 && !t.s.trying("11") && before("2.5").isEmpty()); }
    usual(); { T t; cloud.delay = 80; t.s.want("11", "time_stamp", false); CHECK(wait([] { return count() == 1; })); CHECK(t.s.correct(C302N, "2.7", named("low_light_colour", nullptr, false, true))); settle(); cloud.delay = 0; settle(); CHECK(sets() == 1); t.looks(); CHECK(t.of("time_stamp").state == S::Trial::Done && t.s.takeDropped().isEmpty()); }       /* another setting: the answer is thrown away, and it is read once more */
    usual(); { T t; cloud.delay = 80; t.s.want("11", "time_stamp", false); CHECK(wait([] { return count() == 2; })); CHECK(t.s.correct(C302N, "2.5", named("time_stamp", nullptr, false, true))); settle(); cloud.delay = 0; settle(); t.looks(); CHECK(sets() == 1 && t.of("time_stamp").state == S::Trial::Done && t.of("time_stamp").before == QJsonValue(true) && t.s.known("11", "time_stamp").value == QVariant(true)); }

    /* one request for each service, and from then on at once */
    const auto gets = [] { QStringList l; QMutexLocker x(&cloud.lock); for (const Sent &r : cloud.sent) if (r.path.endsWith("get")) l << QString::number(r.params.size()); return l.join(' '); };
    usual(); { cloud.hates = "4.1"; Cam a("11", 2, C302N); S s(models(), nullptr, untested()); s.understand(C302N); s.read("11"); settle(); CHECK(gets() == "18 7 5 1 5" && s.known("11", "motion_from").value == QVariant("08:00:00") && s.known("11", "power").value == QVariant(true) && s.known("11", "status_light").code == -704040003 && !s.known("11", "status_light").value.isValid() && !s.reading("11"));
      s.read("11"); settle(); CHECK(gets() == "18 7 5 1 5 7 5 1 5"); CHECK(s.want("11", "time_stamp", false) && !s.want("11", "status_light", false)); settle(); CHECK(sets() == 1); step(s, 2); step(s, 3); step(s, 5); CHECK(s.trial("11", "time_stamp").state == S::Trial::Done && s.trial("11", "time_stamp").also.isEmpty()); }
    usual(); { Cam a("11", 2, C302N); S s(models(), nullptr, untested()); cloud.code = -8; s.read("11"); settle(); CHECK(count() == 5); cloud.code = 0; s.read("11"); settle(); CHECK(count() == 6 && s.known("11", "power").value == QVariant(true)); cloud.code = -704042011; s.read("11"); settle(); CHECK(count() == 7); cloud.silent = true; s.read("11"); settle(); CHECK(count() == 8); }
    usual(); { cloud.hates = "4.1"; Cam a("11", 2, C201); S s(models(), nullptr, untested()); s.read("11"); settle(); CHECK(count() == 1); }        /* not for the tested ones */
    usual(); { cloud.hates = "4.1"; cloud.delay = 60; Cam a("11", 2, C302N); S s(models(), nullptr, untested()); s.read("11"); CHECK(wait([] { return count() == 3; })); a.con.state = 11; settle(); CHECK(count() == 3 && !s.known("11", "power").value.isValid()); cloud.delay = 0; }        /* offline in the middle: nothing of it counts */
}

/* Whatever stands in the file and whatever is clicked: the camera only gets what the files of the module list. */
static void anything()
{
    static const QHash<QString, Model> all = models_read(models(), untested()); static int wrong, written; quint32 seed = 7;
    const auto r = [&](int n) { seed = seed * 1103515245 + 12345; return int((seed >> 16) % quint32(n)); };
    const char *const cams[] = { C302N, C201, "xiaomi.camera.096ac1", "mxiang.camera.c500ch" }; const QStringList ids = { "2.1", "2.3", "2.4", "2.5", "2.7", "2.9", "2.11", "2.13", "3.1", "3.5", "4.1", "5.1", "5.2", "5.3", "5.4", "5.5", "9.9" }, values = { "true", "false", "0", "1", "2", "3", "31", "180", "08:00:00", "x" };
    const QStringList firsts = { "none", "other", "swap 5.1", "swap 2.5", "swap 5.3", "hdr", "wdr inverted", "time_stamp", "night_vision off=1 on=0 auto=2", "night_vision off=7", "card_recording never=0 motion=1 always=2", "power", "tracking" };
    for (int round = 0; round < 40; round++) {
        usual(); const char *model = cams[r(4)];
        cloud.then = [](const QJsonArray &p) { for (const QJsonValue &x : p) { const QJsonObject o = x.toObject(); const Setting *s = all[o.value("did").toString() == "11" ? QString(settings().property("model").toString()) : QString()].property(QString("%1.%2").arg(o.value("siid").toInt()).arg(o.value("piid").toInt())); written++; if (!s || s->readOnly || !s->lists(o.value("value"))) wrong++; } };
        settings().setProperty("model", QString(model)); const Model &m = all[model];
        for (int i = r(4); i > 0; i--) { const QString id = ids[r(ids.size())], first = firsts[r(firsts.size())]; const Setting *s = m.property(id); QString d = s ? s->name : "power"; if (s) for (const auto &c : s->choices) d += QString(" %1=%2").arg(c.first).arg(c.second); write(model, id.toLatin1(), first + " / " + (s && !s->untested ? "tested " : "untested ") + d + (first.startsWith("swap") ? " " + (m.property(first.mid(5)) ? m.property(first.mid(5))->name : QString("x")) + " / compared by_hand" : r(2) ? QString(" / compared") : QString(" / by_hand"))); }
        for (int i = r(4); i > 0; i--) settings().setValue("camera/11/before/" + ids[r(ids.size())], QString(r(3) ? "sent " : "held ") + values[r(values.size())] + ' ' + values[r(values.size())]);
        for (int i = r(3); i > 0; i--) settings().setValue("camera/11/wanted/" + m.settings[r(m.settings.size())].name, values[r(values.size())]);
        Cam a("11", 2, model); S s(models(), nullptr, untested()); s.understand(model); s.read("11"); settle();
        for (int i = 0; i < 6; i++) {
            const Model now_ = *s.model("11"); const Setting &x = now_.settings[r(now_.settings.size())];
            const QVariant v = x.type == Setting::Bool ? QVariant(!s.known("11", x.name).value.toBool()) : x.type == Setting::Choice ? QVariant(x.choices[r(x.choices.size())].first) : x.type == Setting::Number ? QVariant(r(40)) : QVariant(values[r(values.size())]);
            const bool could = s.want("11", x.name, v); CHECK(!could || x.writable()); if (r(3) == 0) s.goBack("11", x.name); settle(); step(s, 2); step(s, 3); step(s, 5); if (r(2)) s.goBack("11", x.name); step(s, 61); step(s, 5);
        }
        cloud.then = nullptr;
    }
    CHECK(wrong == 0 && written > 60); if (wrong || written <= 60) printf("%d of %d\n", wrong, written);
}

/* Requests do not begin inside one another, although the app waits in an event loop. */
static void oneByOne()
{
    fresh(); cloud.delay = 60;
    Cam a("11", 2), b("12", 2), c("13", 2); S s(models(), nullptr);
    CHECK(s.read("11") && s.read("12") && s.read("13") && s.want("11", "power", false) && s.reading("13")); CHECK(wait([] { return count() == 4; })); settle();
    CHECK(count() == 4 && cloud.nested == 0 && cloud.sent[1].path.endsWith("set") && cloud.sent[2].params[0].toObject().value("did") == QJsonValue("12") && cloud.sent[3].params[0].toObject().value("did") == QJsonValue("13"));
    for (const Sent &r : cloud.sent) CHECK(r.thread == cloud.sent[0].thread && r.thread != GetCurrentThreadId());
}

static void writing()
{
    fresh();
    Cam a("11", 2), fixed("12", 2, "chuangmi.camera.ipc019"); S s(models(), nullptr); cloud.values = { { "11/2.7", 1 } }; s.read("11"); settle();
    CHECK(!s.want("11", "card_status", "normal") && !s.want("11", "nothing", true) && !s.want("11", "card_recording", "sometimes") && !s.want("11", "card_recording", 0) && !s.want("12", "tracking", true)); settle(); CHECK(count() == 1 && !settings().childGroups().contains("wanted"));
    /* "always" is 0 for this model; it counts once the camera has it, 2 s later */
    CHECK(s.want("11", "card_recording", "always") && s.change("11", "card_recording").state == S::Sending && stored("wanted/card_recording") == "always"); settle();
    CHECK(line(last()) == "set 2.7=0" && last().path == "/miotspec/prop/set" && s.change("11", "card_recording").state == S::Sending && s.known("11", "card_recording").value == QVariant("motion") && s.takeApplied().isEmpty());
    step(s, 1); CHECK(count() == 2); step(s, 1); CHECK(count() == 3 && line(last()) == "get 2.7" && s.change("11", "card_recording").state == S::Settled && s.known("11", "card_recording").value == QVariant("always") && s.known("11", "card_recording").read == now && stored("wanted/card_recording").isEmpty() && stored("known/card_recording") == "always");
    { const auto v = s.takeApplied(); CHECK(v.size() == 1 && v[0].did == "11" && v[0].name == "card_recording" && v[0].value == QVariant("always") && s.takeApplied().isEmpty()); }
    step(s, 100); CHECK(count() == 3);
    /* changed again while the first is on its way: only the last one counts */
    cloud.delay = 80; s.want("11", "hdr", true); CHECK(wait([] { return count() == 4; })); s.want("11", "hdr", false); CHECK(s.change("11", "hdr").value == QVariant(false) && s.change("11", "hdr").state == S::Waiting); wait([] { return cloud.done == 5; }); settle(); cloud.delay = 0;
    CHECK(count() == 5 && line(last()) == "set 2.5=false" && s.change("11", "hdr").state == S::Sending); step(s, 5); CHECK(s.takeApplied().size() == 1 && s.known("11", "hdr").value == QVariant(false) && count() == 6);
    /* the same between the two requests */
    s.want("11", "hdr", true); settle(); s.want("11", "hdr", false); settle(); step(s, 5); CHECK(s.change("11", "hdr").state == S::Settled && s.takeApplied().size() == 1 && cloud.values["11/2.5"] == QJsonValue(false)); const int n = count();
    /* cancelled while it is on its way: it is not taken back, but what the camera has now is read */
    cloud.delay = 80; s.want("11", "flip", "180"); CHECK(wait([&] { return count() == n + 1; })); s.cancel("11", "flip"); CHECK(s.change("11", "flip").state == S::Settled && stored("wanted/flip").isEmpty()); wait([&] { return cloud.done == n + 1; }); settle(); cloud.delay = 0; step(s, 5);
    CHECK(count() == n + 2 && line(last()) == "get 2.2" && s.known("11", "flip").value == QVariant("180") && s.takeApplied().isEmpty()); step(s, 4000); CHECK(count() == n + 2);
    /* what is read because of an earlier change is no try of the next one */
    cloud.delay = 80; s.want("11", "flip", "180"); CHECK(wait([&] { return count() == n + 3; })); { QMutexLocker l(&cloud.lock); cloud.codes["11/2.2"] = -4003; } s.want("11", "flip", "0"); settle(); cloud.delay = 0; cloud.codes.clear(); cloud.values["11/2.2"] = 180;
    CHECK(stored("tries/flip") == "1 1 -4003"); step(s, 5); CHECK(line(last()) == "get 2.2" && stored("tries/flip") == "1 1 -4003" && s.change("11", "flip").state == S::Waiting); step(s, 25); step(s, 5); CHECK(s.known("11", "flip").value == QVariant("0") && s.takeApplied().size() == 1);
}

/* A camera that needs a while: it is asked again, and that is no failure. The next change begins with the first look again. */
static void slow()
{
    fresh(); Cam a("11", 2); S s(models(), nullptr); cloud.values["11/2.5"] = false; cloud.keeps = true;
    for (int i = 0; i < 2; i++) {
        s.want("11", "hdr", true); settle(); step(s, 2); step(s, 3); CHECK(s.change("11", "hdr").state == S::Sending && s.change("11", "hdr").problem == S::NoProblem && s.known("11", "hdr").value == QVariant(false) && stored("tries/hdr").isEmpty() && s.takeApplied().isEmpty());
        cloud.values["11/2.5"] = true; step(s, 5); CHECK(count() == 4 * (i + 1) && s.change("11", "hdr").state == S::Settled && s.known("11", "hdr").value == QVariant(true) && s.takeApplied().size() == 1); cloud.values["11/2.5"] = false;
    }
    /* the looks are counted anew for the next try */
    s.want("11", "hdr", true); settle(); step(s, 2); step(s, 3); step(s, 5); CHECK(s.change("11", "hdr").state == S::Waiting && s.change("11", "hdr").problem == S::NotTaken); step(s, 30); step(s, 2); step(s, 3); CHECK(s.change("11", "hdr").state == S::Sending); cloud.values["11/2.5"] = true; step(s, 5); CHECK(s.change("11", "hdr").state == S::Settled); cloud.keeps = false; s.takeApplied();
    /* that it cannot be read is a failure at once */
    s.want("11", "hdr", false); settle(); cloud.codes["11/2.5"] = -4004; step(s, 2); CHECK(s.change("11", "hdr").state == S::Waiting && s.change("11", "hdr").problem == S::Refused && s.change("11", "hdr").code == -4004); cloud.codes.clear();
}

static void offline()
{
    fresh();
    Cam a("11", 11); cloud.values = { { "11/2.1", true }, { "11/2.3", 2 } };
    {
        S s(models(), nullptr);
        CHECK(s.want("11", "night_vision", "on") && s.want("11", "power", false) && s.want("11", "power", true) && s.want("11", "hdr", true) && s.want("11", "flip", "0")); for (int i = 0; i < 5; i++) step(s, 100000);
        CHECK(count() == 0 && s.change("11", "night_vision").state == S::Waiting && s.change("11", "power").value == QVariant(true));
        s.cancel("11", "hdr"); CHECK(s.change("11", "hdr").state == S::Settled && s.change("11", "flip").state == S::Waiting);
    }
    /* another start of the app; the file has what no definition allows, or cannot be changed */
    const char *const wrong[][2] = { { "low_light_colour", "perhaps" }, { "card_status", "normal" }, { "card_recording", "1" }, { "reboot", "true" } }; for (const auto &p : wrong) settings().setValue(QString("camera/11/wanted/") + p[0], p[1]);
    settings().setValue("camera/../wanted/power", "false"); settings().setValue("camera/77/wanted/power", "false");
    {
        S s(models(), nullptr); step(s); CHECK(count() == 0 && s.change("11", "night_vision").state == S::Waiting && s.change("11", "low_light_colour").state == S::Settled); for (const char *n : { "card_status", "card_recording", "reboot" }) CHECK(s.change("11", n).state == S::Settled);
        a.con.state = 1; step(s); CHECK(count() == 0); a.con.state = 2; step(s); CHECK(count() == 1 && line(last()) == "set 2.1=true 2.2=0 2.3=0");
        /* offline again before it is asked: the old values of the cloud prove nothing */
        a.con.state = 11; step(s, 50); CHECK(count() == 1 && s.change("11", "power").state == S::Sending); a.con.state = 10; cloud.delay = 80; s.step(); CHECK(wait([] { return count() == 2; })); a.con.state = 11; wait([] { return cloud.done == 2; }); settle(); cloud.delay = 0;
        CHECK(s.takeApplied().isEmpty() && s.change("11", "power").state == S::Sending && !s.known("11", "power").value.isValid()); a.con.state = 2; step(s); CHECK(count() == 3 && line(last()) == "get 2.1 2.2 2.3" && s.takeApplied().size() == 3 && s.known("11", "power").value == QVariant(true));
        /* all of them */
        a.con.state = 11; s.want("11", "power", false); s.want("11", "hdr", true); s.cancel("11"); CHECK(s.change("11", "power").state == S::Settled && !settings().allKeys().join(' ').contains("camera/11/wanted")); a.con.state = 2; step(s, 100); CHECK(count() == 3);
    }
    /* the cloud says that it is offline, and the app does not know yet: no try is used up, however often */
    {
        S s(models(), nullptr); cloud.codes["11/2.1"] = -704042011; s.want("11", "power", false); settle(); CHECK(count() == 4 && s.change("11", "power").state == S::Waiting);
        for (int i = 0; i < 6; i++) { step(s, 299); CHECK(count() == 4 + i); step(s, 1); CHECK(count() == 5 + i); } CHECK(s.change("11", "power").state == S::Waiting && s.change("11", "power").problem == S::NoProblem && stored("tries/power").isEmpty());
        a.con.state = 11; step(s, 2); a.con.state = 2; cloud.codes.clear(); step(s, 2); CHECK(count() == 11 && line(last()) == "set 2.1=false");       /* back: at once */
        cloud.codes["11/2.1"] = -704042011; step(s, 5); CHECK(count() == 12 && s.change("11", "power").state == S::Sending); step(s, 299); CHECK(count() == 12); cloud.codes.clear(); step(s, 1); CHECK(count() == 13 && line(last()) == "get 2.1" && s.takeApplied().size() == 1);
        cloud.code = -704042011; s.want("11", "power", true); settle(); CHECK(s.change("11", "power").state == S::Waiting && s.change("11", "power").problem == S::NoProblem); cloud.code = 0;
    }
    /* the user logs out, and in again */
    { S s(models(), nullptr); FakeCamera *c = a.camera; a.camera = nullptr; step(s, 400); CHECK(count() == 14 && !s.model("11")); a.camera = c; step(s); CHECK(count() == 15 && line(last()) == "set 2.1=true"); a.camera = nullptr; step(s, 5); a.camera = c; step(s); CHECK(count() == 16 && s.takeApplied().size() == 1); }
    /* what is still to be read is read at once when it is back, too */
    { fresh(); S s(models(), nullptr); s.want("11", "hdr", true); settle(); cloud.codes["11/2.5"] = -704042011; step(s, 5); CHECK(count() == 2); cloud.codes.clear(); a.con.state = 11; step(s, 2); a.con.state = 2; step(s, 2); CHECK(count() == 3 && line(last()) == "get 2.5" && s.takeApplied().size() == 1); }
    /* a cell that was never shown is asked for its state */
    { fresh(); settings().setValue("camera/21/wanted/power", "true"); Cam b("21", 2); S s(models(), nullptr); step(s); CHECK(b.shows == 1 && count() == 1); }
}

static void retries()
{
    /* 30 s, 5 min, 30 min, then it has failed; the user sees why, also after a restart */
    const auto run = [](S::Problem problem, int code, std::function<void()> begin, bool accepted) {
        fresh(); begin(); Cam a("11", 2); int n = 1;
        const auto finish = [&](S &s) { if (accepted) for (int look : { 2, 3, 5 }) { CHECK(s.change("11", "power").state == S::Sending); step(s, look - 1); CHECK(count() == n); step(s, 1); n++; } };
        {
            S s(models(), nullptr); s.want("11", "power", false); settle(); finish(s);
            for (int wait : { 30, 300, 1800 }) {
                const S::Change c = s.change("11", "power"); CHECK(count() == n && c.state == S::Waiting && c.problem == problem && c.code == code);
                step(s, wait - 1); CHECK(count() == n); step(s, 1); n++; finish(s); CHECK(count() == n && last().path.endsWith(accepted ? "get" : "set"));
            }
            CHECK(s.change("11", "power").state == S::Failed);
        }
        S s(models(), nullptr); S::Change c = s.change("11", "power"); CHECK(c.state == S::Failed && c.problem == problem && c.code == code && c.value == QVariant(false)); n = count();
        step(s, 100000); a.con.state = 11; step(s); a.con.state = 2; step(s); CHECK(count() == n); S t(models(), nullptr); step(t); c = t.change("11", "power"); CHECK(count() == n && c.state == S::Failed && c.problem == problem && c.code == code);
        /* the user wants it once more */
        cloud.silent = cloud.keeps = cloud.cuts = false; cloud.code = 0; cloud.codes.clear(); CHECK(t.want("11", "power", false) && t.change("11", "power").problem == S::NoProblem && stored("tries/power").isEmpty()); settle(); step(t, 5); CHECK(t.change("11", "power").state == S::Settled && t.takeApplied().size() == 1);
    };
    run(S::Refused, -4003, [] { cloud.codes["11/2.1"] = -4003; }, false);
    run(S::Refused, -8, [] { cloud.code = -8; }, false);
    run(S::NoAnswer, 0, [] { cloud.silent = true; }, false);
    run(S::NoAnswer, 0, [] { cloud.cuts = true; }, false);
    run(S::NotTaken, 0, [] { cloud.keeps = true; cloud.values["11/2.1"] = true; }, true);
    /* the start of the app is a reason to try at once, but the tries are counted on */
    { fresh(); cloud.silent = true; Cam a("11", 2); { S s(models(), nullptr); s.want("11", "power", false); settle(); CHECK(count() == 1); } for (int i = 2; i <= 4; i++) { S s(models(), nullptr); CHECK(s.change("11", "power").state == S::Waiting && s.change("11", "power").problem == S::NoAnswer); step(s); CHECK(count() == i); } S s(models(), nullptr); step(s); CHECK(count() == 4 && s.change("11", "power").state == S::Failed); }
    /* one setting of a request fails, the others do not; a broken note of the tries counts as none */
    fresh(); cloud.codes["11/2.5"] = -4003; Cam a("11", 11); S s(models(), nullptr); s.want("11", "hdr", true); s.want("11", "power", true); a.con.state = 2; step(s); step(s, 5); CHECK(s.change("11", "hdr").state == S::Waiting && s.change("11", "power").state == S::Settled && stored("tries/hdr") == "1 1 -4003");
    for (const char *t : { "9 7 0", "x", "9 0 0", "-1 1 1", "9 1" }) { settings().setValue("camera/11/tries/hdr", t); S u(models(), nullptr); CHECK(u.change("11", "hdr").state == S::Waiting && u.change("11", "hdr").problem == S::NoProblem); }
}

/* Every byte that is compared counts, and it is looked at before each request. */
static void otherVersion()
{
    const struct { DWORD at; int size; } all[] = { { F_NEW, 8 }, { F_API, 7 }, { F_SEND, 5 } };
    for (const auto &e : all) for (int i = 0; i < e.size; i++) { BYTE *p = base() + e.at + i; *p ^= 1; CHECK(!Cloud::there()); *p ^= 1; }
    CHECK(Cloud::there());
    { DWORD old; BYTE *p = base() + F_API; VirtualProtect(p, 32, PAGE_READWRITE, &old); CHECK(!Cloud::there()); VirtualProtect(p, 32, PAGE_EXECUTE_READWRITE, &old); }
    fresh(); Cam a("11", 2); S s(models(), nullptr); s.read("11"); settle(); CHECK(count() == 1); const int made = cloud.made;
    BYTE *p = base() + F_SEND + 4; *p ^= 1; CHECK(s.want("11", "power", false)); pause(100); CHECK(count() == 1 && cloud.made == made && !s.available() && !s.read("11") && s.change("11", "power").state == S::Waiting && s.change("11", "power").problem == S::NoProblem); *p ^= 1;
    step(s, 4000); CHECK(count() == 1 && !s.available() && stored("wanted/power") == "false");        /* it stays off, and the change stays */
}

/* The camera is taken out of the account, or the user is logged out: what was known of it stays, but nothing can be changed. */
static void gone()
{
    fresh(); cloud.values = { { "11/2.1", true } }; Cam *a = new Cam("11", 2); Cam b("12", 2); S s(models(), nullptr); s.read("11"); settle(); a->con.state = 11; CHECK(s.want("11", "power", false) && count() == 1);
    const int v = s.version(); delete a; CHECK(!s.model("11") && S::reach("11") == S::Gone && !s.want("11", "power", true) && !s.want("11", "hdr", true) && !s.want("11", "nothing", true) && s.version() == v);
    CHECK(s.known("11", "power").value == QVariant(true) && s.change("11", "power").value == QVariant(false) && s.change("11", "hdr").state == S::Settled && stored("wanted/power") == "false" && !settings().contains("camera/11/wanted/hdr"));
    step(s, 4000); CHECK(count() == 1 && s.want("12", "power", false)); settle(); CHECK(count() == 2);          /* the others go on */
    { Cam back("11", 2); CHECK(s.want("11", "hdr", true)); settle(); CHECK(line(last()) == "set 2.1=false 2.5=true"); }     /* and so does this one, once it is back */
}

/* At the end the request on its way is waited for, and nothing begins any more. */
static void ending()
{
    fresh(); Cam a("11", 2), b("12", 2); S s(models(), nullptr); cloud.delay = 400;
    s.want("11", "power", false); s.read("12"); CHECK(wait([] { return count() == 1; }));
    QElapsedTimer t; t.start(); s.stop(); CHECK(t.elapsed() >= 250 && t.elapsed() < 3000 && cloud.done == 1 && cloud.full && cloud.gone == cloud.made); s.stop();
    pause(100); s.step(); s.read("11"); pause(100); CHECK(count() == 1 && stored("wanted/power") == "false");       /* sent again at the next start */
    fresh(); S u(models(), nullptr); u.read("11"); u.stop(); pause(50); CHECK(count() <= 1); { S v(models(), nullptr); v.stop(); v.read("11"); pause(50); CHECK(count() <= 1); }
    { S w(models(), nullptr); w.read("11"); settle(); QElapsedTimer q; q.start(); w.stop(); CHECK(q.elapsed() < 1000); const int n = count(); w.read("11"); pause(50); CHECK(count() == n); }       /* nothing on its way */
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QString::fromLocal8Bit(argv[1]) + "/config");
    cover[0] = 1;
    CHECK(put_cloud(base(), cover, cover + sizeof cover)); if (fails) return 1;
    QApplication app(argc, argv);
    S::clock = [] { return now; };
    definitions(); catalogue(); correcting(); reading(); corrections(); trying(); notStored(); failing(); unfinished(); sideEffects(); beside(); anything(); oneByOne(); writing(); slow(); offline(); retries(); otherVersion(); gone(); ending();
    CHECK(!cloud.wrong && !cloud.nested && cloud.gone == cloud.made);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
