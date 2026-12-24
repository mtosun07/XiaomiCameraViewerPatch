/* Checks src/settings_window.cpp with the real settings, cells like the app's and a cloud of its own.
 * Usage: settings_window_test <empty folder>, with models.json in the current one */
#include "../src/settings_window.h"
#include "../src/connect.h"
#include "../src/text.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTranslator>
#include <QWheelEvent>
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
template <class F> static bool wait(F f, int ms = 5000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(5); } return f(); }
static void pause(int ms) { wait([] { return false; }, ms); }

class AppTexts : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *s, const char *, int) const override { return strcmp(s, "Cancel") ? QString() : chinese ? U("\xE5\x8F\x96\xE6\xB6\x88") : QString("Cancel"); }
    bool chinese = false;
};

static const char IPC[] = "chuangmi.camera.ipc019", C02[] = "chuangmi.camera.026c02", C201[] = "xiaomi.camera.c201";
static CameraSettings *s;
static QWidget *w;
static FakeCell *a, *b, *c, *d;                                 /* in the order of the list */

static QStringList sent()
{
    QMutexLocker l(&cloud.lock); QStringList all;
    for (const Sent &r : cloud.sent) for (const QJsonValue &v : r.params) if (r.path.endsWith("/set")) { const QJsonObject o = v.toObject(); all << QString("%1 %2.%3=%4").arg(o.value("did").toString()).arg(o.value("siid").toInt()).arg(o.value("piid").toInt()).arg(o.value("value").toVariant().toString()); }
    cloud.sent.clear(); return all;
}
static int reads(const char *did) { QMutexLocker l(&cloud.lock); int n = 0; for (const Sent &r : cloud.sent) n += r.path.endsWith("/get") && r.params[0].toObject().value("did").toString() == did; return n; }
static void settle() { QCoreApplication::processEvents(); CHECK(wait([] { return !s->busy(); }, 20000)); }
static void step(int seconds = 0) { now = now.addSecs(seconds); s->step(); settle(); }
static void look() { pause(250); Sleep(25); QCoreApplication::processEvents(); }      /* the window looks every 100 ms here; the last look also comes if the computer was busy until now */
static void value(const char *id, const QJsonValue &v) { QMutexLocker l(&cloud.lock); cloud.values[id] = v; }

static QListWidget *cards() { return w->findChild<QListWidget *>("cameras"); }
static QString card(int i) { return cards()->item(i) ? cards()->item(i)->text() : QString(); }
static QLabel *text_of(const char *name) { return w->findChild<QLabel *>(name); }
static QString said(const char *name) { QLabel *l = text_of(name); return l && l->isVisible() ? l->text() : QString(); }
static QPushButton *button(const char *name) { return w->findChild<QPushButton *>(name); }
static QWidget *row(const char *name) { return w->findChild<QScrollArea *>()->widget()->findChild<QWidget *>(QString("row_") + name); }
static QString note(const char *name) { return row(name)->findChild<QLabel *>("note")->text(); }
static QString kind(const char *name) { return row(name)->findChild<QLabel *>("note")->property("kind").toString(); }
static QString fixed(const char *name) { QLabel *l = row(name)->findChild<QLabel *>("fixed"); return l ? l->text() : QString("none"); }
static QPushButton *in(const char *name, const char *which) { return row(name)->findChild<QPushButton *>(which); }
template <class T> static T *control(const char *name) { return row(name) ? row(name)->findChild<T *>("control") : nullptr; }
static void pick(int camera) { cards()->setCurrentRow(camera); QCoreApplication::processEvents(); settle(); look(); }
/* As a click on an entry of the list. */
static void pick(const char *setting, const char *value) { QComboBox *b = control<QComboBox>(setting); const int i = b->findData(value); CHECK(i >= 0); b->setCurrentIndex(i); emit b->activated(i); }
static void type(QWidget *box, const char *keys) { for (const char *k = keys; *k; k++) { QKeyEvent e(QEvent::KeyPress, *k == '\r' ? Qt::Key_Return : 0, Qt::NoModifier, *k == '\r' ? QString("\r") : QString(QLatin1Char(*k))); QCoreApplication::sendEvent(box, &e); } }

/* The menu of a row; choose: click on its entry. */
static QString menu(const char *setting, bool choose, bool *enabled = nullptr)
{
    QString entries;
    QTimer::singleShot(0, [&] {
        for (QWidget *x : QApplication::topLevelWidgets()) if (x->objectName() == "setting_menu") {
            QMenu *m = static_cast<QMenu *>(x); for (QAction *y : m->actions()) entries += y->text() + '|';
            if (enabled) *enabled = m->actions()[0]->isEnabled();
            if (!choose) { m->close(); return; }
            m->setActiveAction(m->actions()[0]); QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier); QCoreApplication::sendEvent(m, &e);
        }
    });
    QContextMenuEvent e(QContextMenuEvent::Mouse, QPoint(5, 5), row(setting)->mapToGlobal(QPoint(5, 5)));
    QCoreApplication::sendEvent(row(setting), &e); QCoreApplication::processEvents(); settle();
    return entries;
}

static void fill_cloud(const char *did, const char *model)
{
    const QString p = QString(did) + '/';
    const auto put = [&](const char *id, const QJsonValue &v) { value((p + id).toUtf8(), v); };
    put("2.1", true); put("2.2", 0); put("2.3", 0); put("2.4", true); put("2.5", false); put("2.6", true); put("2.7", 2); put("2.8", false);
    if (model == C02) { put("2.9", true); put("2.7", 1); put("2.3", 2); put("3.1", true); put("4.1", 0); put("4.2", 62352000); put("4.3", 52000); put("4.4", 62300000); put("5.1", true); put("5.2", 10); put("5.3", 0); put("5.4", "00:00:00"); put("5.5", "23:59:00"); }
    if (model == C201) { put("2.4", 180); put("2.5", true); put("2.7", true); put("2.9", false); put("2.11", 1); put("2.3", 2); put("3.1", 3); put("3.2", 31457280); put("3.3", 1048576); put("3.4", 30408704); put("3.5", true); put("4.1", false); put("5.1", false); put("5.2", 5); put("5.3", 1); put("5.4", "08:30:15"); put("5.5", "20:00:00"); }
}

/* Every text that is shown has the room it needs, and everything lies inside the window. */
static void fits(const char *picture)
{
    QCoreApplication::processEvents(); QCoreApplication::processEvents();
    for (QWidget *x : w->findChildren<QWidget *>()) {
        if (!x->isVisible()) continue;
        const QLabel *l = qobject_cast<QLabel *>(x);
        if (l && l->text().isEmpty()) continue;
        const bool good = l && l->wordWrap() ? l->height() >= l->heightForWidth(l->width()) && l->width() >= l->fontMetrics().horizontalAdvance("MMMM") : l || qobject_cast<QAbstractButton *>(x) || qobject_cast<QComboBox *>(x) || qobject_cast<QAbstractSpinBox *>(x) ? x->width() >= x->sizeHint().width() : true;
        if (!good) printf("%s: %s \"%s\" %dx%d\n", picture, x->metaObject()->className(), l ? l->text().toUtf8().constData() : "", x->width(), x->height());
        CHECK(good);
    }
    QSet<int> names; for (const QLabel *l : w->findChildren<QLabel *>("name")) if (l->isVisible()) names.insert(l->width()); CHECK(names.size() <= 1);      /* the controls are in one line below each other */
    const QScrollArea *area = w->findChild<QScrollArea *>(); if (area->widget()->width() > area->viewport()->width()) printf("%s: page %d of %d\n", picture, area->widget()->width(), area->viewport()->width()); CHECK(area->widget()->width() <= area->viewport()->width());
    for (int i = 0; i < cards()->count(); i++) {
        const QRect r = cards()->visualItemRect(cards()->item(i)); int wide = 0; const QStringList lines = card(i).split('\n');
        for (const QString &x : lines) wide = qMax(wide, cards()->fontMetrics().horizontalAdvance(x));
        if (wide > r.width() - 30) printf("%s: card \"%s\" %d of %d\n", picture, card(i).toUtf8().constData(), wide, r.width());
        CHECK(wide <= r.width() - 30 && r.height() - 6 >= lines.size() * cards()->fontMetrics().height());
    }
    w->grab().save(picture);
    w->findChild<QScrollArea *>()->widget()->grab().save(QString(picture).replace(".png", "-page.png"));
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    cover[0] = 1; setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config");
    { QSettings x(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); x.setValue("folder", dir + "/clips"); x.setValue("language/turkish", true); }
    QApplication application(argc, argv); application.setFont(QFont("Tahoma", 8));       /* as in the app: smaller than the text of the window */
    AppTexts texts; QCoreApplication::installTranslator(&texts);
    BYTE *base = reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) - 0x400000;
    CHECK(put_cloud(base, cover, cover + sizeof cover)); if (fails) return 1;
    text_init(GetModuleHandleW(nullptr)); text_app_language_changed();                      /* as after the app has installed its own texts */
    CameraSettings::clock = [] { return now; };
    QFile f("models.json"); CHECK(f.open(QIODevice::ReadOnly)); const QJsonObject models = QJsonDocument::fromJson(f.readAll()).object();
    Library library; Connector connector(&library, &application);
    s = new CameraSettings(models, nullptr);
    QDir().mkpath(dir);

    /* no camera, and then one that comes while the window is open */
    w = settings_window(&library, s); w->show(); QApplication::setActiveWindow(w); QCoreApplication::processEvents();
    CHECK(w->windowTitle() == U("Kamera ayarlar\xC4\xB1") && said("none") == U("Hen\xC3\xBCz kamera yok") && !button("read")->isVisible() && !w->testAttribute(Qt::WA_QuitOnClose));
    a = new FakeCell("11", U("Bah\xC3\xA7" "e <b>"), 2); a->cam.model = IPC; b = new FakeCell("22", "Garaj", 10); b->cam.model = C02; c = new FakeCell("33", "Salon", 11); c->cam.model = C201; d = new FakeCell("44", "Yabanci", 2); d->cam.model = "some.model";
    fill_cloud("11", IPC); fill_cloud("22", C02); fill_cloud("33", C201);
    connector.step(now); look(); settle(); look();
    CHECK(cards()->count() == 4 && cards()->currentRow() == 0 && card(0) == U("Bah\xC3\xA7" "e <b>\n\xC3\x87" "evrimi\xC3\xA7i") && card(1) == U("Garaj\n\xC3\x87" "evrimi\xC3\xA7i, canl\xC4\xB1 g\xC3\xB6r\xC3\xBCnt\xC3\xBC a\xC3\xA7\xC4\xB1k") && card(2) == U("Salon\n\xC3\x87" "evrimd\xC4\xB1\xC5\x9F\xC4\xB1"));
    CHECK(reads("11") == 1 && !reads("22") && !reads("33") && !reads("44"));                    /* only the camera that is shown is asked, once */
    CHECK(cards()->item(0)->toolTip().contains("&lt;b&gt;") && text_of("title")->textFormat() == Qt::PlainText && said("title").contains("chuangmi.camera.ipc019") && said("title").contains("<b>"));

    /* the values that it has, and when they were read; what cannot be changed has no control */
    CHECK(said("applied").isEmpty() && said("error").isEmpty());
    QStringList hints; for (QLabel *l : w->findChildren<QLabel *>("hint")) if (l->isVisible()) hints << l->text(); CHECK(hints.contains("Son okuma: 2026-12-07 12:00"));
    CHECK(control<QCheckBox>("power")->isChecked() && control<QCheckBox>("power")->text() == U("A\xC3\xA7\xC4\xB1k") && !control<QCheckBox>("hdr")->isChecked() && control<QCheckBox>("hdr")->text() == U("Kapal\xC4\xB1") && control<QCheckBox>("hdr")->checkState() == Qt::Unchecked);
    CHECK(control<QComboBox>("night_vision")->currentText() == "Otomatik" && control<QComboBox>("card_recording")->currentText() == U("Yaln\xC4\xB1zca hareket olunca") && control<QComboBox>("flip")->currentText() == U("0\xC2\xB0") && control<QComboBox>("flip")->count() == 2);
    CHECK(fixed("tracking") == U("Kapal\xC4\xB1") && note("tracking") == U("Buradan de\xC4\x9Fi\xC5\x9Ftirilemez") && !row("tracking")->findChild<QWidget *>("control") && !in("tracking", "cancel") && menu("tracking", false).isEmpty() && note("power").isEmpty() && !row("status_light") && !row("card_status"));
    { QStringList l; for (int i = 0; i < 3; i++) l << control<QComboBox>("card_recording")->itemText(i); CHECK(l == QStringList({ U("S\xC3\xBCrekli"), U("Yaln\xC4\xB1zca hareket olunca"), U("Kapal\xC4\xB1") })); }
    /* the camera itself is not taken for its live video */
    CHECK(std::any_of(hints.begin(), hints.end(), [](const QString &x) { return x.contains(U("\xE2\x80\x9CT\xC3\xBCm kameralar\xC4\xB1 kapat\xE2\x80\x9D")) && x.contains(U("yaln\xC4\xB1zca uygulamadaki canl\xC4\xB1 g\xC3\xB6r\xC3\xBCnt\xC3\xBCy\xC3\xBC")); }));

    /* every setting of every model has a line with a name of its own */
    const QStringList together = { "card_free", "card_used" };
    for (int i : { 1, 0 }) {
        pick(i); const QJsonObject m = models.value(i ? C02 : IPC).toObject(); QSet<QString> names; int lines = 0;
        for (const QString &k : m.keys()) if (!together.contains(k)) { QWidget *r = row(k.toUtf8()); CHECK(r); if (!r) continue; lines++; const QString n = r->findChild<QLabel *>("name")->text(); CHECK(n != k && !names.contains(n)); names << n; CHECK(!r->findChild<QWidget *>("control") == m.value(k).toObject().value("read_only").toBool()); }
        CHECK(w->findChild<QScrollArea *>()->widget()->findChildren<QWidget *>(QRegularExpression("^row_")).size() == lines);
    }
    pick(3); CHECK(said("none") == U("Bu model i\xC3\xA7in ayar tan\xC4\xB1m\xC4\xB1 yok.") && !reads("44") && !button("read")->isVisible() && !row("power")); fits("unknown.png");
    pick(1); CHECK(fixed("card_status") == "Sorunsuz" && fixed("card_total") == U("0,0 GB bo\xC5\x9F, 59,4 GB dolu, toplam 59,5 GB") && control<QSpinBox>("motion_interval")->value() == 10 && control<QTimeEdit>("motion_to")->time() == QTime(23, 59) && control<QComboBox>("motion_sensitivity")->count() == 2);

    /* a change is sent at once, is shown until the camera was asked again, and is then told */
    sent(); pick(0); now = now.addSecs(600); control<QCheckBox>("time_stamp")->click();
    CHECK(note("time_stamp") == U("Uygulan\xC4\xB1yor... Kameradaki de\xC4\x9F" "er: A\xC3\xA7\xC4\xB1k (2026-12-07 12:00)") && kind("time_stamp") == "quiet" && !in("time_stamp", "cancel")->isVisible() && !control<QCheckBox>("time_stamp")->isChecked() && control<QCheckBox>("time_stamp")->text() == U("Kapal\xC4\xB1") && card(0).endsWith(U("\xE2\x97\x8F 1 bekliyor")));
    /* until then it cannot be changed again, the others can; the next key does not change another setting */
    CHECK(!control<QCheckBox>("time_stamp")->isEnabled() && control<QCheckBox>("hdr")->isEnabled() && control<QComboBox>("night_vision")->isEnabled()); control<QCheckBox>("time_stamp")->click(); CHECK(s->change("11", "time_stamp").value == false);
    settle(); CHECK(sent() == QStringList("11 2.4=false")); look(); CHECK(note("time_stamp").startsWith(U("Uygulan\xC4\xB1yor...")) && said("applied").isEmpty() && !control<QCheckBox>("time_stamp")->isEnabled());
    step(6); CHECK(settings_news(&library, s, w).isEmpty()); look(); CHECK(said("applied") == U("Uyguland\xC4\xB1: Bah\xC3\xA7" "e <b> - Saat damgas\xC4\xB1: Kapal\xC4\xB1") && note("time_stamp") == "Okuma: 2026-12-07 12:10" && !card(0).contains("bekliyor") && settings_news(&library, s, w).isEmpty() && control<QCheckBox>("time_stamp")->isEnabled());
    control<QCheckBox>("time_stamp")->click(); settle(); CHECK(sent() == QStringList("11 2.4=true")); step(6);
    /* a list: the number is that of the model */
    pick("night_vision", "on"); settle(); CHECK(sent() == QStringList("11 2.3=2")); step(6); pick("card_recording", "always"); settle(); CHECK(sent() == QStringList("11 2.7=3")); step(6); pick("card_recording", "motion"); settle(); CHECK(sent() == QStringList("11 2.7=2")); step(6); pick(1); pick("night_vision", "on"); settle(); CHECK(sent() == QStringList("22 2.3=0")); step(6); pick("card_recording", "always"); settle(); CHECK(sent() == QStringList("22 2.7=0")); step(6);

    /* nor for ever: it is free again when the camera goes offline or does not come to a result, and then the last change counts */
    { QMutexLocker l(&cloud.lock); cloud.sent.clear(); } control<QCheckBox>("status_light")->click(); settle(); look(); CHECK(!control<QCheckBox>("status_light")->isEnabled()); b->con.state = 11; look(); CHECK(control<QCheckBox>("status_light")->isEnabled() && s->change("22", "status_light").state == CameraSettings::Sending); b->con.state = 10; look(); CHECK(!control<QCheckBox>("status_light")->isEnabled());
    now = now.addSecs(29); look(); CHECK(!control<QCheckBox>("status_light")->isEnabled()); now = now.addSecs(1); look(); CHECK(control<QCheckBox>("status_light")->isEnabled()); control<QCheckBox>("status_light")->click(); settle(); step(6); look(); CHECK(sent() == QStringList({ "22 3.1=false", "22 3.1=true" }) && s->known("22", "status_light").value == true && s->change("22", "status_light").state == CameraSettings::Settled);
    w->activateWindow(); QApplication::setActiveWindow(w); control<QComboBox>("card_recording")->setFocus(); CHECK(w->focusWidget() == control<QComboBox>("card_recording")); pick("card_recording", "never"); CHECK(w->focusWidget() == w->findChild<QScrollArea *>()); settle(); step(6); pick("card_recording", "always"); settle(); step(6); look(); sent();

    /* a refusal, in our own words and with the number; again, and given up */
    const struct { int code; const char *text; } codes[] = { { -704030023, "kamera bu de\xC4\x9Fi\xC5\x9Fikli\xC4\x9F" "e izin vermiyor (-704030023)" }, { -4005, "kamera bu de\xC4\x9F" "eri kabul etmiyor (-4005)" }, { -704083036, "kamera zaman\xC4\xB1nda yan\xC4\xB1t vermedi (-704083036)" }, { -704053100, "kameran\xC4\xB1n \xC5\x9Fu anki durumunda bu yap\xC4\xB1lam\xC4\xB1yor (-704053100)" }, { -704030992, "\xC3\xA7ok s\xC4\xB1k istek g\xC3\xB6nderildi (-704030992)" }, { -12, "kamera kabul etmedi (-12)" } };
    for (const auto &x : codes) {
        { QMutexLocker l(&cloud.lock); cloud.codes["22/2.5"] = x.code; }
        control<QCheckBox>("hdr")->click(); settle(); look();
        CHECK(note("hdr") == U("\xE2\x97\x8F Yeniden denenecek: ") + U(x.text) + U(". Kameradaki de\xC4\x9F" "er: Kapal\xC4\xB1 (") + "2026-12-07 " + s->known("22", "hdr").read.toString("HH:mm") + ")" && kind("hdr") == "waiting" && in("hdr", "cancel")->isVisible() && !in("hdr", "again")->isVisible() && control<QCheckBox>("hdr")->isEnabled());
        in("hdr", "cancel")->click(); CHECK(note("hdr").isEmpty() || note("hdr").startsWith("Okuma")); CHECK(s->change("22", "hdr").state == CameraSettings::Settled && !control<QCheckBox>("hdr")->isChecked() && !in("hdr", "cancel")->isVisible());
    }
    control<QCheckBox>("hdr")->click(); settle(); step(31); step(301); step(1801); look();
    CHECK(note("hdr").startsWith(U("Uygulanmad\xC4\xB1: kamera kabul etmedi (-12). Kameradaki de\xC4\x9F" "er: Kapal\xC4\xB1")) && kind("hdr") == "bad" && in("hdr", "again")->isVisible() && in("hdr", "cancel")->isVisible() && card(1).endsWith(U("1 uygulanmad\xC4\xB1")) && !card(1).contains("bekliyor") && !button("cancel_waiting")->isVisible() && control<QCheckBox>("hdr")->isChecked());
    { QMutexLocker l(&cloud.lock); cloud.codes.clear(); cloud.keeps = true; } sent(); in("hdr", "again")->click(); settle(); CHECK(sent() == QStringList("22 2.5=true")); step(2); step(3); step(5); look(); CHECK(note("hdr").contains(U("kamera ba\xC5\x9Fka bir de\xC4\x9F" "erde kald\xC4\xB1")));
    { QMutexLocker l(&cloud.lock); cloud.keeps = false; cloud.silent = true; } step(31); look(); CHECK(note("hdr").contains(U("yan\xC4\xB1t gelmedi")));
    /* reading does not work either, and then it does */
    button("read")->click(); settle(); look(); CHECK(said("error") == U("Ayarlar okunamad\xC4\xB1.")); { QMutexLocker l(&cloud.lock); cloud.silent = false; } now = now.addSecs(60); button("read")->click(); CHECK(!button("read")->isEnabled() && button("read")->text() == "Okunuyor..."); settle(); look(); CHECK(said("error").isEmpty() && button("read")->isEnabled() && button("read")->text() == "Yeniden oku");
    in("hdr", "cancel")->click(); QCoreApplication::processEvents(); sent();

    { FakeCell e("55", "Zil", 11); e.cam.model = C201; connector.step(now); look(); pick(4); QSpinBox *n = control<QSpinBox>("motion_interval"); CHECK(n->text() == U("\xE2\x80\x93")); n->stepUp(); pause(1400); CHECK(s->change("55", "motion_interval").value == 1); s->cancel("55"); control<QCheckBox>("tracking")->click(); CHECK(s->change("55", "tracking").value == true); s->cancel("55"); }     /* the lowest value can be chosen when nothing is known, and the first click means on */
    connector.step(now); look();
    /* offline: what was read before stays, changes wait, one by one they can be cancelled, and the state changes by itself */
    pick(2); CHECK(!reads("33") && !button("read")->isEnabled() && note("power") == U("Hen\xC3\xBCz okunmad\xC4\xB1") && control<QCheckBox>("power")->checkState() == Qt::PartiallyChecked && control<QCheckBox>("power")->text().isEmpty() && control<QComboBox>("flip")->currentIndex() == -1 && control<QSpinBox>("motion_interval")->text() == U("\xE2\x80\x93") && control<QTimeEdit>("motion_from")->text() == U("\xE2\x80\x93") && fixed("card_total") == U("Hen\xC3\xBCz okunmad\xC4\xB1"));
    { bool on = true; menu("power", false, &on); CHECK(!on); }                                    /* nothing is known that could be applied */
    c->con.state = 2; look(); settle(); look(); CHECK(reads("33") == 1 && card(2) == U("Salon\n\xC3\x87" "evrimi\xC3\xA7i") && said("title").endsWith(U("\xC3\x87" "evrimi\xC3\xA7i")) && control<QComboBox>("flip")->currentText() == U("180\xC2\xB0") && fixed("card_status") == U("Kod 3, anlam\xC4\xB1 bilinmiyor") && control<QTimeEdit>("motion_from")->text() == "08:30:15" && control<QSpinBox>("motion_interval")->text() == "5" && fixed("card_ejected_notice") == U("A\xC3\xA7\xC4\xB1k"));
    c->con.state = 3; look(); CHECK(card(2) == "Salon\nUykuda"); c->con.state = 11; look(); CHECK(card(2) == U("Salon\n\xC3\x87" "evrimd\xC4\xB1\xC5\x9F\xC4\xB1"));
    sent(); now = now.addSecs(60); control<QCheckBox>("status_light")->click(); pick("flip", "0"); pick("night_vision", "off"); QCoreApplication::processEvents(); step();
    CHECK(sent().isEmpty() && note("flip").startsWith(U("\xE2\x97\x8F Kamera \xC3\xA7" "evrimi\xC3\xA7i olunca uygulan\xC4\xB1r. Kameradaki de\xC4\x9F" "er: 180\xC2\xB0 (")) && card(2).endsWith(U("\xE2\x97\x8F 3 bekliyor")) && said("waiting") == U("Bekleyen de\xC4\x9Fi\xC5\x9Fiklik: 3. Kamera \xC3\xA7" "evrimi\xC3\xA7i olunca uygulan\xC4\xB1r.") && button("cancel_waiting")->isVisible());
    in("flip", "cancel")->click(); CHECK(control<QComboBox>("flip")->currentText() == U("180\xC2\xB0") && said("waiting").contains(": 2."));
    button("cancel_waiting")->click(); CHECK(said("waiting").isEmpty() && !button("cancel_waiting")->isVisible() && s->change("33", "status_light").state == CameraSettings::Settled && s->change("33", "night_vision").state == CameraSettings::Settled);
    c->con.state = 2; step(); step(6); CHECK(sent().isEmpty()); c->con.state = 11; look();

    /* the wheel, a number and a time: one change for some clicks, nothing is lost and nothing is disturbed */
    pick(1); sent(); step(10); QSpinBox *n = control<QSpinBox>("motion_interval"); const auto wheel = [](QWidget *x) { QWheelEvent e(QPointF(5, 5), x->mapToGlobal(QPoint(5, 5)), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false); QCoreApplication::sendEvent(x, &e); };
    n->setFocus(); const int top = w->findChild<QScrollArea *>()->verticalScrollBar()->value(); w->resize(940, 420); QCoreApplication::processEvents(); wheel(n); wheel(control<QComboBox>("night_vision")); wheel(control<QTimeEdit>("motion_to")); pause(1400); settle(); CHECK(n->value() == 10 && sent().isEmpty() && w->findChild<QScrollArea *>()->verticalScrollBar()->value() > top); w->resize(940, 700);
    n->stepUp(); n->stepUp(); n->stepUp(); pause(300); settle(); CHECK(sent().isEmpty() && n->value() == 13); pause(1200); settle(); CHECK(sent() == QStringList("22 5.2=13")); step(6); look();
    n->setFocus(); n->selectAll(); type(n, "2"); pause(1400); settle(); CHECK(n->text() == "2" && sent().isEmpty()); value("22/5.2", 20); now = now.addSecs(1); s->read("22"); settle(); look(); CHECK(n->text() == "2" && s->known("22", "motion_interval").value == 20); type(n, "5\r"); settle(); CHECK(sent() == QStringList("22 5.2=25")); step(6); look(); value("22/5.2", 21); now = now.addSecs(1); s->read("22"); settle(); look(); CHECK(n->value() == 21); n->selectAll(); type(n, "21\r"); value("22/5.2", 22); now = now.addSecs(1); s->read("22"); settle(); look(); CHECK(n->value() == 22); sent();       /* and it is no longer kept from now on */
    n->selectAll(); type(n, "7"); pick(0); CHECK(sent() == QStringList("22 5.2=7")); step(6); pick(1); CHECK(control<QSpinBox>("motion_interval")->value() == 7); control<QSpinBox>("motion_interval")->stepUp(); menu("motion_interval", true); CHECK(sent() == QStringList("22 5.2=8") && s->change("33", "motion_interval").value == 8 && s->change("33", "motion_interval").state == CameraSettings::Waiting); s->cancel("33"); step(6);       /* another camera was chosen before Enter */
    QTimeEdit *time = control<QTimeEdit>("motion_from"); time->setTime(QTime(22, 15)); w->hide(); settle(); CHECK(sent() == QStringList("22 5.4=22:15:00"));       /* the window was closed */

    /* closed: it is told once elsewhere, and shown at the next opening until that is over */
    QString news = settings_news(&library, s, w); CHECK(news.isEmpty() || !news.contains("22:15")); settings_told(); step(6);
    news = settings_news(&library, s, w); CHECK(news == U("Uyguland\xC4\xB1: Garaj - Hareket alg\xC4\xB1lama ba\xC5\x9Flang\xC4\xB1" "c\xC4\xB1: 22:15:00")); CHECK(settings_news(&library, s, w) == news); settings_told(); CHECK(settings_news(&library, s, w).isEmpty());
    sent(); w->show(); QApplication::setActiveWindow(w); QCoreApplication::processEvents(); CHECK(reads("22") == 1 && cards()->currentRow() == 1 && said("applied").contains("22:15:00")); settle(); w->hide(); w->show(); QApplication::setActiveWindow(w); settle(); look(); CHECK(said("applied").isEmpty());

    /* one that nobody was told of is not lost with the window */
    pick(1); look(); QApplication::setActiveWindow(nullptr); control<QCheckBox>("status_light")->click(); settle(); step(6); CHECK(settings_news(&library, s, w).contains("Durum")); look(); CHECK(said("applied").contains("Durum")); w->hide(); CHECK(settings_news(&library, s, w).contains("Durum")); settings_told(); w->show(); QApplication::setActiveWindow(w); look(); CHECK(said("applied").contains("Durum"));
    /* the last ones first, and not more than there is room for */
    for (const char *x : { "time_stamp", "hdr", "low_light_colour", "tracking", "motion_detection", "status_light" }) control<QCheckBox>(x)->click(); settle(); step(6); step(6); look();
    { const QStringList l = said("applied").split('\n'); CHECK(l.size() == 6 && l.last() == U("ve 2 de\xC4\x9Fi\xC5\x9Fiklik daha") && !said("applied").contains("22:15")); } for (const char *x : { "time_stamp", "hdr", "low_light_colour", "tracking", "motion_detection", "status_light" }) control<QCheckBox>(x)->click(); settle(); step(6); step(6); w->hide(); w->show(); QApplication::setActiveWindow(w); settle(); look(); sent();
    /* another name changes the order of the list, not the choice */
    b->cam.name = "Aydin"; connector.step(now); look(); CHECK(card(0).startsWith("Aydin") && cards()->currentRow() == 0 && said("title").startsWith("Aydin") && row("status_light")); b->cam.name = "Garaj"; connector.step(now); look(); CHECK(cards()->currentRow() == 1);

    /* all cameras: those without the setting or the value are left out and told, those that are offline wait */
    pick(2); c->con.state = 2; look(); settle(); look(); sent(); pick("flip", "270"); settle(); step(6); look(); sent();
    CHECK(menu("flip", true) == U("T\xC3\xBCm kameralara uygula|") && sent().isEmpty() && said("passed") == U("G\xC3\xB6r\xC3\xBCnt\xC3\xBCy\xC3\xBC \xC3\xA7" "evir: 270\xC2\xB0 - bunun uygulanabilece\xC4\x9Fi ba\xC5\x9Fka kamera yok.\nAtlanan kameralar (ayar veya bu de\xC4\x9F" "er yok ya da de\xC4\x9Fi\xC5\x9Ftirilemiyor): Bah\xC3\xA7" "e <b>, Garaj, Yabanci"));
    a->con.state = 11; const bool off = control<QComboBox>("night_vision")->currentData() == "auto"; CHECK(off); menu("night_vision", true); settle();
    CHECK(sent() == QStringList("22 2.3=2") && s->change("11", "night_vision").value == "auto" && s->change("11", "night_vision").state == CameraSettings::Waiting && s->change("33", "night_vision").state == CameraSettings::Settled && said("passed").startsWith(U("Gece g\xC3\xB6r\xC3\xBC\xC5\x9F\xC3\xBC: Otomatik - \xC5\x9Fu kameralara da uygulanacak: Bah\xC3\xA7" "e <b>, Garaj\nAtlanan")) && said("passed").endsWith(": Yabanci"));
    menu("tracking", true); settle(); CHECK(sent() == QStringList("22 2.8=false") && said("passed").endsWith(U(": Bah\xC3\xA7" "e <b>, Yabanci")));        /* there it can only be read */
    step(6); sent(); { QMutexLocker l(&cloud.lock); cloud.code = -9; } control<QCheckBox>("low_light_colour")->click(); settle(); CHECK(said("passed").isEmpty());

    /* the texts have room in each language, also in the narrowest window: something waits, was refused, is offline and is told */
    step(31); step(301); step(1801); { QMutexLocker l(&cloud.lock); cloud.code = 0; cloud.codes["33/2.9"] = -704053100; } control<QCheckBox>("tracking")->click(); settle(); c->con.state = 11; pick("card_recording", "motion"); pick("night_vision", "on"); look();
    CHECK(s->change("33", "low_light_colour").state == CameraSettings::Failed); button("cancel_waiting")->click(); CHECK(s->change("33", "low_light_colour").state == CameraSettings::Failed && s->change("33", "night_vision").state == CameraSettings::Settled); pick("card_recording", "motion"); pick("night_vision", "on"); control<QCheckBox>("tracking")->click(); menu("night_vision", true); look();
    const auto column = [] { return row("power")->findChild<QLabel *>("name")->width(); };      /* the same for every camera */
    const auto languages = [&](const char *name, const QString &title, const QString &none, const QString &light) {
        pick(1); if (*name == 'e') text_set_turkish(false); if (*name == 'z') { texts.chinese = true; QCoreApplication::installTranslator(&texts); }
        QCoreApplication::processEvents(); look(); CHECK(row("status_light")->findChild<QLabel *>("name")->text() == light); if (w->windowTitle() != title) printf("title %s\n", w->windowTitle().toUtf8().constData()); CHECK(w->windowTitle() == title); w->resize(w->minimumWidth(), 700); pick(2); menu("night_vision", true); fits((QString(name) + "-narrow.png").toUtf8()); w->resize(940, 700); fits((QString(name) + ".png").toUtf8()); const int wide = column(); pick(1); CHECK(column() == wide); fits((QString(name) + "-c02.png").toUtf8()); w->resize(w->minimumWidth(), 700); fits((QString(name) + "-c02-narrow.png").toUtf8()); pick(0); fits((QString(name) + "-ipc.png").toUtf8()); CHECK(column() == wide); pick(3); CHECK(said("none") == none); w->resize(940, 700);
    };
    languages("tr", U("Kamera ayarlar\xC4\xB1"), U("Bu model i\xC3\xA7in ayar tan\xC4\xB1m\xC4\xB1 yok."), U("Durum \xC4\xB1\xC5\x9F\xC4\xB1\xC4\x9F\xC4\xB1"));
    languages("en", "Camera settings", "There are no settings for this model.", "Status light");
    languages("zh", U("\xE6\x91\x84\xE5\x83\x8F\xE6\x9C\xBA\xE8\xAE\xBE\xE7\xBD\xAE"), U("\xE6\xAD\xA4\xE5\x9E\x8B\xE5\x8F\xB7\xE6\xB2\xA1\xE6\x9C\x89\xE5\x8F\xAF\xE7\x94\xA8\xE7\x9A\x84\xE8\xAE\xBE\xE7\xBD\xAE\xE3\x80\x82"), U("\xE6\x8C\x87\xE7\xA4\xBA\xE7\x81\xAF"));
    text_set_turkish(true); settle();

    /* nobody is left out; and the app tells the model of a camera a little later */
    delete d; d = new FakeCell("66", "Zil", 11); d->cam.model = ""; connector.step(now); look(); pick(3); CHECK(said("none") == U("Bu model i\xC3\xA7in ayar tan\xC4\xB1m\xC4\xB1 yok.")); d->cam.model = C201; look(); CHECK(row("power") && text_of("none") == nullptr);
    pick(1); menu("low_light_colour", true); CHECK(said("passed").endsWith(U("Bah\xC3\xA7" "e <b>, Salon, Zil")) && !said("passed").contains('\n'));

    /* a camera goes away, all of them do, and another version of the app: nothing can be changed */
    pick(1); b->con.state = 10; look(); settle(); look(); sent();
    { QSpinBox *n = control<QSpinBox>("motion_interval"); QTimeEdit *t = control<QTimeEdit>("motion_to"); CHECK(n->isEnabled() && t->isEnabled()); const int was = n->value(); n->stepUp(); t->setTime(QTime(21, 5)); CHECK(n->value() == was + 1); }      /* two changes that are not passed on yet */
    delete b; look(); pause(1500); settle(); CHECK(sent().isEmpty() && s->change("22", "motion_interval").state == CameraSettings::Settled); CHECK(cards()->count() == 3 && !card(1).startsWith("Garaj")); pick(0); { DWORD old; VirtualProtect(base + F_SEND, 8, PAGE_EXECUTE_READWRITE, &old); base[F_SEND] ^= 1; } look();
    CHECK(said("error").startsWith(U("Ayarlar uygulaman\xC4\xB1n bu s\xC3\xBCr\xC3\xBCm\xC3\xBCnde")) && !control<QCheckBox>("power")->isEnabled() && !button("read")->isEnabled()); { bool on = true; menu("power", false, &on); CHECK(!on); }
    delete a; delete c; delete d; look(); CHECK(cards()->count() == 0 && said("none") == U("Hen\xC3\xBCz kamera yok") && !button("read")->isVisible());
    s->stop(); delete w;
    printf("%d checks, %d failed\n", checks, fails); fflush(stdout);
    return fails != 0;
}
