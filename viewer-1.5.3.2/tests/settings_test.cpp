/* Checks src/models.cpp, src/cloud.cpp and src/camera_settings.cpp with cells like the app's and a cloud of its own.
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
    S(const QJsonObject &m, QObject *parent) : CameraSettings(m, parent) { all << this; }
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
template <class F> static bool wait(F f, int ms = 5000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(2); } return f(); }
/* Until nothing is on its way any more, and what was answered has arrived. */
static void settle() { QCoreApplication::processEvents(); CHECK(wait([] { for (const S *s : S::all) if (s->busy()) return false; return true; }, 20000)); }
static void step(S &s, int seconds = 0) { pass(seconds); s.step(); settle(); }
static QString line(const Sent &r)
{
    QStringList l;
    for (const QJsonValue &v : r.params) { const QJsonObject o = v.toObject(); l << QString("%1.%2%3").arg(o.value("siid").toInt()).arg(o.value("piid").toInt()).arg(o.contains("value") ? "=" + o.value("value").toVariant().toString() : QString()); }
    l.sort();
    return r.path.mid(15) + ' ' + l.join(' ');
}
static QString stored(const char *what) { return settings().value(QString("camera/11/") + what).toString(); }
static void fresh() { settings().clear(); QMutexLocker l(&cloud.lock); cloud.sent.clear(); cloud.values.clear(); cloud.codes.clear(); cloud.done = cloud.code = cloud.delay = 0; cloud.silent = cloud.keeps = cloud.cuts = cloud.both = cloud.foreign = cloud.odd = false; }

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
    BYTE *p = base() + F_SEND + 4; *p ^= 1; CHECK(s.want("11", "power", false)); wait([] { return false; }, 100); CHECK(count() == 1 && cloud.made == made && !s.available() && !s.read("11") && s.change("11", "power").state == S::Waiting && s.change("11", "power").problem == S::NoProblem); *p ^= 1;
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
    wait([] { return false; }, 100); s.step(); s.read("11"); wait([] { return false; }, 100); CHECK(count() == 1 && stored("wanted/power") == "false");       /* sent again at the next start */
    fresh(); S u(models(), nullptr); u.read("11"); u.stop(); wait([] { return false; }, 50); CHECK(count() <= 1); { S v(models(), nullptr); v.stop(); v.read("11"); wait([] { return false; }, 50); CHECK(count() <= 1); }
    { S w(models(), nullptr); w.read("11"); settle(); QElapsedTimer q; q.start(); w.stop(); CHECK(q.elapsed() < 1000); const int n = count(); w.read("11"); wait([] { return false; }, 50); CHECK(count() == n); }       /* nothing on its way */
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
    definitions(); catalogue(); reading(); oneByOne(); writing(); slow(); offline(); retries(); otherVersion(); gone(); ending();
    CHECK(!cloud.wrong && !cloud.nested && cloud.gone == cloud.made);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
