/* Checks src/settings_window.cpp with the real settings, cells like the app's and a cloud of its own.
 * With UNTESTED it checks the models that nobody has compared, else the tested ones.
 * Usage: settings_window_test <empty folder>, with models.json and untested.json in the current one */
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
#include <QMessageBox>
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
template <class F> static bool wait(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(5); } return f(); }
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(10); QCoreApplication::processEvents(); } }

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
static void settle() { QCoreApplication::processEvents(); CHECK(wait([] { return !s->busy(); }, 60000)); }
static void step(int seconds = 0) { now = now.addSecs(seconds); s->step(); settle(); }
static void look() { pause(250); }                             /* the window looks every 100 ms here */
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

/* ---- models that nobody has compared ---- */

static const char C302N[] = "xiaomi.camera.c302n", MOD11[] = "mxiang.camera.mod11";
static QString trial(const char *name) { QLabel *l = row(name)->findChild<QLabel *>("trial"); return l->isVisible() ? l->text() : QString(); }
static QString trialKind(const char *name) { return row(name)->findChild<QLabel *>("trial")->property("kind").toString(); }
static bool shown(const char *name, const char *which) { QPushButton *b = in(name, which); return b && b->isVisible(); }
/* QMessageBox::showEvent needs the Windows platform plugin; these tests run without a screen. */
class NoShow : public QObject { bool eventFilter(QObject *o, QEvent *e) override { return e->type() == QEvent::Show && o->objectName() == "ask"; } };
/* Answers the question that comes up; its text. Nothing if there is none. */
static QString answer(bool yes, std::function<void()> f)
{
    QString text;
    QTimer look; QObject::connect(&look, &QTimer::timeout, [&] { for (QWidget *x : QApplication::topLevelWidgets()) if (QMessageBox *m = qobject_cast<QMessageBox *>(x)) { text = m->text(); CHECK(m->defaultButton() && m->buttonRole(m->defaultButton()) == QMessageBox::RejectRole); for (QAbstractButton *b : m->buttons()) if ((m->buttonRole(b) == QMessageBox::AcceptRole) == yes) { look.stop(); b->click(); return; } } }); look.start(20);
    f(); QCoreApplication::processEvents(); QApplication::setActiveWindow(w); return text;
}
static void looks() { settle(); step(2); step(3); step(5); look(); }
static Correction by(Correction::Kind k, const char *name = "", QVector<QPair<QString, qint64>> choices = {}, bool compared = false) { Correction c; c.kind = k; c.name = name; c.choices = choices; c.compared = compared; return c; }

#ifdef UNTESTED
static void untestedModels(Library &library, Connector &connector, AppTexts &texts, const QJsonObject &models)
{
    NoShow filter; qApp->installEventFilter(&filter);
    QFile f("untested.json"); CHECK(f.open(QIODevice::ReadOnly)); const QJsonObject untested = QJsonDocument::fromJson(f.readAll()).object();
    { QMutexLocker l(&cloud.lock); cloud.sent.clear(); cloud.values.clear(); cloud.codes.clear(); cloud.code = 0; }
    const auto fill = [](const char *did) { fill_cloud(did, C201); const QString p = QString(did) + '/'; value((p + "2.4").toUtf8(), 0); value((p + "2.9").toUtf8(), false); value((p + "2.11").toUtf8(), 2); value((p + "3.1").toUtf8(), 0); value((p + "2.3").toUtf8(), 0); value((p + "4.1").toUtf8(), true); value((p + "5.1").toUtf8(), true); };
    settings().remove("camera"); settings().setValue("camera/74/before/2.5", "sent true false");
    a = new FakeCell("71", "Ahir", 2); a->cam.model = C302N; b = new FakeCell("72", "Balkon", 2); b->cam.model = C201; c = new FakeCell("73", "Cati", 2); c->cam.model = MOD11; d = new FakeCell("74", "Depo", 11); d->cam.model = C302N; for (const char *did : { "71", "72", "73", "74" }) fill(did);
    s = new CameraSettings(models, nullptr, untested); w = settings_window(&library, s); connector.step(now);

    /* a trial of an earlier start is told once, before the window is opened; the camera says so until the user has decided */
    step(); { const QString news = settings_news(&library, s, w); CHECK(news == U("Depo: deneme yar\xC4\xB1m kald\xC4\xB1, eski de\xC4\x9F" "ere d\xC3\xB6n\xC3\xBClmedi.") && settings_news(&library, s, w) == news); settings_told(); CHECK(settings_news(&library, s, w).isEmpty()); }
    w->show(); QApplication::setActiveWindow(w); look(); settle(); look();
    CHECK(cards()->count() == 4 && card(3) == U("Depo\n\xC3\x87" "evrimd\xC4\xB1\xC5\x9F\xC4\xB1\nDeneme s\xC3\xBCr\xC3\xBCyor") && !card(0).contains("Deneme") && said("notes").startsWith("Depo:"));

    /* what the user has to know first: until then it is only read */
    CHECK(said("notice").startsWith(U("Bu modelin ayarlar\xC4\xB1 herkese a\xC3\xA7\xC4\xB1k")) && button("understand")->isVisible() && !button("undo_all")->isVisible() && said("corrections").isEmpty() && reads("71") == 1);
    for (QWidget *x : w->findChild<QScrollArea *>()->findChildren<QWidget *>("control")) CHECK(!x->isEnabled());
    CHECK(control<QCheckBox>("time_stamp")->isChecked() && control<QComboBox>("night_vision")->currentText() == U("Kapal\xC4\xB1") && note("time_stamp") == U("Denenmemi\xC5\x9F") && kind("time_stamp") == "quiet" && trial("time_stamp").isEmpty() && !shown("time_stamp", "back") && !shown("time_stamp", "keep") && !shown("time_stamp", "original"));
    /* recording to the card, and what the catalogue is not sure of, by its number only; no size in a unit that nobody knows */
    CHECK(fixed("card_recording") == U("De\xC4\x9F" "er 2, anlam\xC4\xB1 bilinmiyor") && !control<QComboBox>("card_recording") && note("card_recording").startsWith(U("Denenmemi\xC5\x9F. Katalog burada kendisiyle")) && fixed("card_total") == "Birimi bilinmiyor" && fixed("card_status") == "Sorunsuz" && menu("card_recording", false).isEmpty());
    fits("tr-notice.png"); pick(1); CHECK(said("notice").isEmpty() && !button("understand")->isVisible() && note("time_stamp").isEmpty() && control<QCheckBox>("time_stamp")->isEnabled() && control<QComboBox>("card_recording"));       /* not for the tested ones */
    pick(0); button("understand")->click(); CHECK(said("notice").isEmpty() && control<QCheckBox>("time_stamp")->isEnabled() && CameraSettings::understood(C302N)); pick(2); CHECK(!said("notice").isEmpty() && fixed("night_vision") == U("De\xC4\x9F" "er 0, anlam\xC4\xB1 bilinmiyor")); CHECK(note("card_recording") == U("Denenmemi\xC5\x9F. Yanl\xC4\xB1\xC5\x9F bir de\xC4\x9F" "er kayd\xC4\xB1 sessizce durdurur. \xC3\x96nce bu ayar\xC4\xB1 Mi Home ile kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1r\xC4\xB1n")); pick(0); sent();

    /* a trial: nothing else can be changed meanwhile, the result does not claim to know the meaning, and there is a way back */
    control<QCheckBox>("time_stamp")->click(); CHECK(note("time_stamp").startsWith(U("Uygulan\xC4\xB1yor...")) && !control<QCheckBox>("low_light_colour")->isEnabled() && !control<QComboBox>("night_vision")->isEnabled() && !control<QCheckBox>("time_stamp")->isEnabled() && !shown("time_stamp", "back")); looks();
    CHECK(sent() == QStringList("71 2.5=false") && trial("time_stamp") == U("Kamera de\xC4\x9F" "eri ald\xC4\xB1. Bu, anlam\xC4\xB1n\xC4\xB1n do\xC4\x9Fru oldu\xC4\x9Funu g\xC3\xB6stermez: g\xC3\xB6r\xC3\xBCnt\xC3\xBCye veya Mi Home uygulamas\xC4\xB1na bak\xC4\xB1n.") && trialKind("time_stamp") != "bad" && !said("applied").contains("Ahir"));
    CHECK(shown("time_stamp", "back") && shown("time_stamp", "keep") && in("time_stamp", "back")->isEnabled() && !in("time_stamp", "cancel")->isVisible() && card(0).endsWith(U("Deneme s\xC3\xBCr\xC3\xBCyor")) && control<QCheckBox>("low_light_colour")->isEnabled() && !control<QCheckBox>("time_stamp")->isChecked());
    value("71/2.5", true); now = now.addSecs(1); s->read("71"); settle(); look(); CHECK(trial("time_stamp") == U("Kameradaki de\xC4\x9F" "er bu arada de\xC4\x9Fi\xC5\x9Fti. Denenen: Kapal\xC4\xB1. Denemeden \xC3\xB6nce: A\xC3\xA7\xC4\xB1k.") && shown("time_stamp", "back"));        /* with the Mi Home app */
    a->con.state = 11; look(); CHECK(!in("time_stamp", "back")->isEnabled() && !control<QCheckBox>("low_light_colour")->isEnabled()); a->con.state = 2; look(); settle(); look();
    in("time_stamp", "back")->click(); settle(); CHECK(sent() == QStringList("71 2.5=true")); step(2); look(); CHECK(trial("time_stamp").isEmpty() && !shown("time_stamp", "back") && !card(0).contains("Deneme") && control<QCheckBox>("time_stamp")->isChecked());
    /* what else has changed, and that the camera has turned itself off; the time runs */
    { QMutexLocker l(&cloud.lock); cloud.then = [](const QJsonArray &) { cloud.values["71/2.1"] = false; cloud.values["71/2.11"] = 0; cloud.values["71/2.7"] = false; }; } pick("night_vision", "auto"); looks(); { QMutexLocker l(&cloud.lock); cloud.then = nullptr; }
    CHECK(trialKind("night_vision") == "bad" && trial("night_vision").contains(U("Kamera g\xC3\xB6r\xC3\xBCnt\xC3\xBC almay\xC4\xB1 b\xC4\xB1rakt\xC4\xB1.")) && trial("night_vision").contains(U("SD karta kay\xC4\xB1t ayar\xC4\xB1 de\xC4\x9Fi\xC5\x9Fti.")) && trial("night_vision").contains(U("Bununla birlikte de\xC4\x9Fi\xC5\x9Fti: ")) && trial("night_vision").contains(U("Az \xC4\xB1\xC5\x9F\xC4\xB1kta renk")) == trial("night_vision").contains(row("low_light_colour")->findChild<QLabel *>("name")->text()));
    CHECK(trial("night_vision").contains(U("saniye sonra eski de\xC4\x9F" "ere d\xC3\xB6n\xC3\xBCl\xC3\xBCr.")) && !control<QCheckBox>("low_light_colour")->isEnabled()); { const QString was = trial("night_vision"); now = now.addSecs(7); pause(400); CHECK(trial("night_vision") != was); } fits("tr-trial.png");
    in("night_vision", "keep")->click(); CHECK(trial("night_vision").isEmpty() && control<QCheckBox>("low_light_colour")->isEnabled()); step(100); CHECK(sent() == QStringList("71 2.3=2")); value("71/2.1", true); value("71/2.11", 2); now = now.addSecs(1); s->read("71"); settle(); look();
    /* a refusal, and a way back that fails: the old value is told for the Mi Home app */
    { QMutexLocker l(&cloud.lock); cloud.refuses = -704030023; } pick("night_vision", "on"); looks(); CHECK(trialKind("night_vision") == "bad" && trial("night_vision") == U("Uygulanmad\xC4\xB1: kamera bu de\xC4\x9Fi\xC5\x9Fikli\xC4\x9F" "e izin vermiyor (-704030023). Denemeden \xC3\xB6nce: Otomatik (2).") && control<QComboBox>("night_vision")->currentText() == "Otomatik");
    in("night_vision", "back")->click(); looks(); CHECK(trial("night_vision").isEmpty()); { QMutexLocker l(&cloud.lock); cloud.refuses = 0; } pick("night_vision", "on"); looks(); { QMutexLocker l(&cloud.lock); cloud.refuses = -12; } in("night_vision", "back")->click(); looks(); { QMutexLocker l(&cloud.lock); cloud.refuses = 0; }
    CHECK(trial("night_vision") == U("Eski de\xC4\x9F" "ere d\xC3\xB6n\xC3\xBClemedi: kamera kabul etmedi (-12). Mi Home'da ayar\xC4\xB1 eski h\xC3\xA2line getirin. Ba\xC5\x9Ftaki de\xC4\x9F" "er: Otomatik (2).") && shown("night_vision", "back")); in("night_vision", "keep")->click(); sent();

    /* the user is asked before the camera may stop filming; without a yes nothing happens */
    const QString question = U("Kamera g\xC3\xB6r\xC3\xBCnt\xC3\xBC almay\xC4\xB1 veya kaydetmeyi b\xC4\xB1rakabilir. Yine de de\xC4\x9Fi\xC5\x9Ftirilsin mi?");
    CHECK(answer(false, [] { control<QCheckBox>("power")->click(); }) == question); looks(); CHECK(sent().isEmpty() && control<QCheckBox>("power")->isChecked() && control<QCheckBox>("power")->isEnabled());
    CHECK(answer(true, [] { control<QCheckBox>("power")->click(); }) == question); looks(); CHECK(sent() == QStringList("71 2.1=false") && trial("power").contains(U("50 saniye sonra"))); in("power", "back")->click(); settle(); step(2); look(); CHECK(sent() == QStringList("71 2.1=true"));
    CHECK(answer(true, [] { control<QCheckBox>("low_light_colour")->click(); }).isEmpty()); looks(); CHECK(sent().size() == 1); in("low_light_colour", "keep")->click();
    { QTimeEdit *x = control<QTimeEdit>("motion_from"); CHECK(answer(false, [&] { x->setTime(QTime(7, 0)); pause(1400); }) == question); settle(); look(); CHECK(sent().isEmpty() && control<QTimeEdit>("motion_from")->text() == "08:30:15"); }
    /* a number is tried after the pause, but not because the window is closed */
    control<QSpinBox>("motion_interval")->stepUp(); w->hide(); settle(); step(5); CHECK(sent().isEmpty()); w->show(); QApplication::setActiveWindow(w); look(); settle(); look(); CHECK(control<QSpinBox>("motion_interval")->value() == 5); control<QSpinBox>("motion_interval")->stepUp(); pause(1400); looks(); CHECK(sent() == QStringList("71 5.2=6")); in("motion_interval", "keep")->click();

    /* all cameras: neither from a setting that nobody has compared, nor to one */
    { bool on = true; CHECK(menu("low_light_colour", false, &on) == U("T\xC3\xBCm kameralara uygula|Mi Home ile kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1r...|") && !on); } value("71/4.1", false); now = now.addSecs(1); s->read("71"); settle(); look(); CHECK(!control<QCheckBox>("status_light")->isChecked()); pick(1); s->cancel("74"); menu("status_light", true); settle(); step(6); CHECK(sent().isEmpty() && said("passed").contains("Ahir, Cati, Depo")); look();

    /* values that the definition does not have, and settings that the camera does not give */
    { QMutexLocker l(&cloud.lock); cloud.values["71/2.3"] = 7; cloud.codes["71/2.9"] = -704040003; cloud.values["71/3.1"] = "x"; } pick(0); button("read")->click(); settle(); look();
    CHECK(note("night_vision") == U("Denenmemi\xC5\x9F. Beklenmeyen de\xC4\x9F" "er") && !control<QComboBox>("night_vision")->isEnabled() && control<QComboBox>("night_vision")->currentIndex() == -1 && note("tracking").contains(U("Kamera bu ayar\xC4\xB1 vermedi (-704040003)")) && !control<QCheckBox>("tracking")->isEnabled() && fixed("card_status") == U("Beklenmeyen de\xC4\x9F" "er")); { QMutexLocker l(&cloud.lock); cloud.values["71/2.3"] = 0; cloud.values["71/2.7"] = false; cloud.codes.clear(); cloud.values["71/3.1"] = 0; } button("read")->click(); settle(); look(); CHECK(control<QCheckBox>("tracking")->isEnabled() && !control<QCheckBox>("low_light_colour")->isChecked());

    /* corrections: marked, counted, and taken back one by one or all together */
    CHECK(s->correct(C302N, "2.7", by(Correction::Useless)) && s->correct(C302N, "2.3", by(Correction::Meaning, "night_vision", { { "off", 1 }, { "on", 0 }, { "auto", 2 } })) && s->correct(C302N, "2.11", by(Correction::Meaning, "card_recording", { { "never", 0 }, { "motion", 1 }, { "always", 2 } }, true))); settle(); look();
    CHECK(said("corrections") == U("D\xC3\xBCzeltme: 3") && button("undo_all")->isVisible() && !row("low_light_colour") && fixed("2.7") == U("Kapal\xC4\xB1") && note("2.7").startsWith(U("Denenmemi\xC5\x9F. \xC3\x87" "al\xC4\xB1\xC5\x9Fmad\xC4\xB1\xC4\x9F\xC4\xB1n\xC4\xB1 belirttiniz")) && shown("2.7", "original") && !shown("2.7", "mine"));
    { QStringList groups; for (QLabel *l : w->findChild<QScrollArea *>()->widget()->findChildren<QLabel *>("group")) groups << l->text(); CHECK(groups.size() == 4 && groups.last() == U("\xC3\x87" "al\xC4\xB1\xC5\x9Fmayanlar") && row("2.7")->findChild<QLabel *>("name")->text() != "2.7" && row("2.7")->y() > row("card_total")->y()); }
    CHECK(note("night_vision") == U("Denenmemi\xC5\x9F. Kendi d\xC3\xBCzeltmeniz") && control<QComboBox>("night_vision")->currentText() == U("A\xC3\xA7\xC4\xB1k") && note("card_recording") == U("Kendi d\xC3\xBCzeltmeniz. Mi Home ile kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1rd\xC4\xB1n\xC4\xB1z") && control<QComboBox>("card_recording")->currentText() == U("S\xC3\xBCrekli") && control<QComboBox>("card_recording")->isEnabled()); fits("tr-corrected.png");
    /* what the user has compared is changed as usual, and can go to all cameras, with a note */
    sent(); CHECK(answer(true, [] { pick("card_recording", "motion"); }).isEmpty()); settle(); CHECK(sent() == QStringList("71 2.11=1")); step(6); look(); CHECK(said("applied").startsWith(U("Uyguland\xC4\xB1: Ahir - SD karta kay\xC4\xB1t: Yaln\xC4\xB1zca hareket olunca (kendi d\xC3\xBCzeltmenizle)")) && trial("card_recording").isEmpty());
    CHECK(menu("card_recording", true).endsWith(U("\xC3\x96zg\xC3\xBCn tan\xC4\xB1ma d\xC3\xB6n|"))); settle(); { QStringList l = sent(); CHECK(l == QStringList("72 2.11=1") && said("passed").contains(U("(kendi d\xC3\xBCzeltmenizle)")) && said("passed").contains("Balkon") && said("passed").contains(U("Depo (kendi")) && said("passed").endsWith(": Cati")); } pick(3); CHECK(note("card_recording").startsWith(U("\xE2\x97\x8F Kamera \xC3\xA7" "evrimi\xC3\xA7i olunca uygulan\xC4\xB1r; yaln\xC4\xB1zca uygulama a\xC3\xA7\xC4\xB1k kald\xC4\xB1k\xC3\xA7" "a"))); s->cancel("74"); pick(0); step(6);
    in("2.7", "original")->click(); settle(); look(); CHECK(row("low_light_colour") && !row("2.7") && said("corrections") == U("D\xC3\xBCzeltme: 2") && w->findChild<QScrollArea *>()->widget()->findChildren<QLabel *>("group").size() == 3);
    CHECK(answer(false, [] { button("undo_all")->click(); }).startsWith(U("Bu model i\xC3\xA7in yapt\xC4\xB1\xC4\x9F\xC4\xB1n\xC4\xB1z b\xC3\xBCt\xC3\xBCn")) && s->corrections().count(C302N) == 2); answer(true, [] { button("undo_all")->click(); }); settle(); look(); CHECK(s->corrections().count(C302N) == 0 && said("corrections").isEmpty() && !button("undo_all")->isVisible() && !control<QComboBox>("card_recording") && sent().isEmpty());
    /* a tested model: no warning, only the mark */
    pick(1); CHECK(s->correct(C201, "2.5", by(Correction::Meaning, "hdr"))); settle(); look(); CHECK(said("notice").isEmpty() && note("hdr") == U("Kendi d\xC3\xBCzeltmeniz") && control<QCheckBox>("hdr")->isEnabled() && !row("time_stamp") && note("tracking").isEmpty()); sent(); control<QCheckBox>("hdr")->click(); looks(); CHECK(sent() == QStringList("72 2.5=false") && !trial("hdr").isEmpty());
    /* the correction goes, the trial stays, and a waiting change of another meaning is told as cancelled */
    { QTimer::singleShot(0, [] { for (QWidget *x : QApplication::topLevelWidgets()) if (x->objectName() == "setting_menu") { QMenu *m = static_cast<QMenu *>(x); CHECK(m->actions().size() == 3); m->setActiveAction(m->actions()[2]); QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier); QCoreApplication::sendEvent(m, &e); } }); QContextMenuEvent e(QContextMenuEvent::Mouse, QPoint(5, 5), row("hdr")->mapToGlobal(QPoint(5, 5))); QCoreApplication::sendEvent(row("hdr"), &e); } QApplication::setActiveWindow(w); settle(); look(); CHECK(row("time_stamp") && !row("hdr") && shown("time_stamp", "back") && trial("time_stamp").startsWith("Kamera de")); in("time_stamp", "back")->click(); settle(); step(2); look(); CHECK(trial("time_stamp").isEmpty());
    b->con.state = 11; look(); control<QCheckBox>("status_light")->click(); CHECK(s->correct(C201, "4.1", by(Correction::Unlisted))); look(); CHECK(said("notes").contains(U("Balkon - Durum \xC4\xB1\xC5\x9F\xC4\xB1\xC4\x9F\xC4\xB1: ayar\xC4\xB1n anlam\xC4\xB1 de\xC4\x9Fi\xC5\x9Fti\xC4\x9Fi i\xC3\xA7in")) && !card(1).contains("bekliyor") && note("4.1").contains("Burada bulunmayan")); s->uncorrect(C201); b->con.state = 2; look(); settle();
    w->hide(); w->show(); QApplication::setActiveWindow(w); settle(); look(); CHECK(said("notes").isEmpty());

    /* a question or a menu can be open when the window goes away */
    sent();
    for (int i = 0; i < 2; i++) { pick(0); QTimer::singleShot(0, [] { delete w; w = nullptr; }); if (i) { QContextMenuEvent e(QContextMenuEvent::Mouse, QPoint(5, 5), row("tracking")->mapToGlobal(QPoint(5, 5))); QCoreApplication::sendEvent(row("tracking"), &e); } else control<QCheckBox>("power")->click(); CHECK(!w); settle(); CHECK(sent().isEmpty()); w = settings_window(&library, s); w->show(); QApplication::setActiveWindow(w); look(); settle(); look(); }

    /* corrections that cannot be used, in the file at the start */
    s->stop(); delete w; const auto line = [](const char *id, const char *text) { settings().setValue(QString("correction/%1/%2").arg(C302N, id), text); };
    line("2.3", "night_vision off=1 on=1 / untested night_vision off=0 on=1 auto=2 / by_hand"); line("2.9", "none / untested hdr / by_hand"); line("5.3", "motion_sensitivity low=5 high=6 / untested motion_sensitivity low=6 high=5 / by_hand"); line("2.5", "low_light_colour / untested time_stamp / by_hand"); line("4.1", "status_light / untested status_light inverted / compared");
    s = new CameraSettings(models, nullptr, untested); w = settings_window(&library, s); { const QString news = settings_news(&library, s, w); CHECK(news.contains(U("(xiaomi.camera.c302n): D\xC3\xBCzeltmeniz art\xC4\xB1k tan\xC4\xB1m\xC4\xB1n par\xC3\xA7" "as\xC4\xB1."))); } w->show(); QApplication::setActiveWindow(w); look(); settle(); look();
    CHECK(note("night_vision").contains(U("d\xC3\xBCzeltme kullan\xC4\xB1lam\xC4\xB1yor")) && shown("night_vision", "original") && !shown("night_vision", "mine") && fixed("night_vision") == U("De\xC4\x9F" "er 0, anlam\xC4\xB1 bilinmiyor") && note("tracking").contains(U("Bu s\xC3\xBCr\xC3\xBCmde ayar\xC4\xB1n tan\xC4\xB1m\xC4\xB1 de\xC4\x9Fi\xC5\x9Fti")) && shown("tracking", "original") && shown("tracking", "mine") && note("time_stamp").contains(U("iki ayar ayn\xC4\xB1 ad\xC4\xB1")) && note("low_light_colour").contains(U("iki ayar ayn\xC4\xB1 ad\xC4\xB1")) && shown("low_light_colour", "original") && note("status_light").contains(U("Mi Home ile kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1rd\xC4\xB1n\xC4\xB1z")));
    const auto languages = [&](const char *picture, std::function<void()> f = {}) {
        for (const char *l : { "tr", "en", "zh" }) {
            text_set_turkish(*l == 't'); texts.chinese = *l == 'z'; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents(); look(); if (f) f();
            for (int width : { w->minimumWidth(), 940 }) { w->resize(width, 700); fits((QString("%1-%2-%3.png").arg(l, picture).arg(width)).toUtf8()); }
        }
        text_set_turkish(true); texts.chinese = false; look();
    };
    text_set_turkish(false); look(); CHECK(said("notes").contains("Your correction is part of the definition now.")); text_set_turkish(true); look(); languages("locked"); in("motion_sensitivity", "mine")->click(); CHECK(said("passed") == U("D\xC3\xBCzeltmeniz yeni tan\xC4\xB1ma uymuyor.")); in("tracking", "mine")->click(); settle(); look(); CHECK(!row("tracking") && row("2.9") && note("2.9").contains(U("belirttiniz"))); in("time_stamp", "original")->click(); settle(); look(); CHECK(control<QCheckBox>("time_stamp") && control<QCheckBox>("low_light_colour")); in("night_vision", "original")->click(); settle(); look(); CHECK(control<QComboBox>("night_vision")->currentText() == U("Kapal\xC4\xB1"));
    s->uncorrect(C302N); settle(); look();
    /* the longest texts of a trial, and one that was not finished */
    { QMutexLocker l(&cloud.lock); cloud.then = [](const QJsonArray &) { for (const char *id : { "2.1", "2.7", "2.9", "4.1", "5.1" }) cloud.values[QString("71/") + id] = !cloud.values[QString("71/") + id].toBool(); cloud.values["71/2.11"] = 0; }; } pick("night_vision", "auto"); looks(); { QMutexLocker l(&cloud.lock); cloud.then = nullptr; cloud.refuses = -704083036; } languages("trial"); in("night_vision", "back")->click(); looks(); languages("back"); { QMutexLocker l(&cloud.lock); cloud.refuses = 0; } in("night_vision", "keep")->click();
    pick(3); CHECK(trial("time_stamp") == U("Saat damgas\xC4\xB1: deneme yar\xC4\xB1m kald\xC4\xB1, eski de\xC4\x9F" "ere d\xC3\xB6n\xC3\xBClmedi. Denenen: Kapal\xC4\xB1. Denemeden \xC3\xB6nce: A\xC3\xA7\xC4\xB1k.") && trialKind("time_stamp") == "bad" && shown("time_stamp", "back") && !in("time_stamp", "back")->isEnabled()); languages("unfinished"); CHECK(sent().size() == 2);

    /* every setting of every model has a name and words of its own in each language, and there is room for them */
    pick(2); languages("mod11"); const QStringList together = { "card_free", "card_used" }; QSet<QString> internal; { QString all = "auto on off auto_colour on_colour smart_colour black_white full_colour always motion never low medium high normal missing full broken formatting ejected repairing ejecting uninitialized too_small file_error incompatible"; for (const QString &x : all.split(' ')) internal << x; }
    for (const char *l : { "tr", "en", "zh" }) {
        text_set_turkish(*l == 't'); texts.chinese = *l == 'z'; QCoreApplication::installTranslator(&texts); QCoreApplication::processEvents();
        for (const QString &model : untested.keys()) {
            c->cam.model = model; w->hide(); w->show(); QApplication::setActiveWindow(w); QCoreApplication::processEvents(); const QJsonObject m = untested.value(model).toObject(); QSet<QString> names;
            for (const QString &k : m.keys()) if (!together.contains(k)) {
                QWidget *r = row(k.toUtf8()); CHECK(r); if (!r) { printf("%s %s\n", qPrintable(model), qPrintable(k)); continue; } const QString n = r->findChild<QLabel *>("name")->text(); CHECK(n != k && !names.contains(n) && (*l == 'e' || n != "Night vision")); names << n;
                if (QComboBox *x = r->findChild<QComboBox *>("control")) { QSet<QString> words; for (int i = 0; i < x->count(); i++) { CHECK(!internal.contains(x->itemText(i))); words << x->itemText(i); } CHECK(words.size() == x->count() && x->count() == m.value(k).toObject().value("values").toObject().size()); }
            }
            settle();
        }
    }
    CHECK(sent().isEmpty());
    s->stop(); delete w; delete a; delete b; delete c; delete d;
}
#endif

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
    QDir().mkpath(dir);
#ifdef UNTESTED
    untestedModels(library, connector, texts, models);
#else
    s = new CameraSettings(models, nullptr);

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
    CHECK(menu("flip", true) == U("T\xC3\xBCm kameralara uygula|Mi Home ile kar\xC5\x9F\xC4\xB1la\xC5\x9Ft\xC4\xB1r...|") && sent().isEmpty() && said("passed") == U("G\xC3\xB6r\xC3\xBCnt\xC3\xBCy\xC3\xBC \xC3\xA7" "evir: 270\xC2\xB0 - bunun uygulanabilece\xC4\x9Fi ba\xC5\x9Fka kamera yok.\nAtlanan kameralar (ayar veya bu de\xC4\x9F" "er yok ya da de\xC4\x9Fi\xC5\x9Ftirilemiyor): Bah\xC3\xA7" "e <b>, Garaj, Yabanci"));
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
#endif
    printf("%d checks, %d failed\n", checks, fails); fflush(stdout);
    return fails != 0;
}
