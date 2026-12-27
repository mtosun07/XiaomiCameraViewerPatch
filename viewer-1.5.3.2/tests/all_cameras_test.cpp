/* The button for all cameras in the title bar, with the module as it is installed and a main window like the
 * app's. Usage: all_cameras_test <empty folder> */
#include <QDialog>
#include <QEventLoop>
#include <QGridLayout>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QToolButton>
#include <QTranslator>
#include "../src/version.h"
#include "fake_cell.h"
#include "fake_cloud.h"
#include "fake_widgets.h"
#include "fake_window.h"
#include <cstdio>

extern "C" int __cdecl x_rpc(int);              /* so that the module is loaded */
static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
template <class F> static bool wait(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(10); } return f(); }
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(20); QCoreApplication::processEvents(); } }

/* The app installs its texts again for every change of the language. */
class AppTexts : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *s, const char *, int) const override { return strcmp(s, "Cancel") ? QString() : chinese ? QString::fromUtf8("\xE5\x8F\x96\xE6\xB6\x88") : QString("Cancel"); }
    bool chinese = false;
};
/* QMessageBox::showEvent needs the Windows platform plugin; these tests run without a screen. */
class NoShow : public QObject { bool eventFilter(QObject *o, QEvent *e) override { return e->type() == QEvent::Show && o->objectName() == "ask_stop"; } };

static QWidget *top(const char *name) { for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == name) return w; return nullptr; }
static QStringList lines(QMenu *m) { QStringList l; for (QAction *a : m->actions()) if (a->isVisible()) l << (a->isSeparator() ? QString("-") : a->text()); return l; }
static QLabel *notice() { return static_cast<QLabel *>(top("all_cameras_notice")); }
static QString said() { return notice() && notice()->isVisible() ? notice()->text() : QString(); }

/* The size and the place of the main window. The screen of this test has 800 x 800 pixels. */
struct Frame {
    QWidget window; QWidget *bar = new QWidget(&window), *corner = new QWidget(&window); QPushButton *max = new QPushButton(bar), *restore = new QPushButton(bar), *close = new QPushButton(bar);
    QRect normal;
    Frame()
    {
        window.setWindowFlags(Qt::FramelessWindowHint); window.setMinimumSize(200, 150); window.setGeometry(100, 100, 400, 300);
        max->setObjectName("max_btn_"); restore->setObjectName("restore_btn_"); close->setObjectName("close_btn_"); restore->hide();
        QLabel *views = new QLabel(bar); views->setObjectName("page_mode_cbx_"); views->setGeometry(100, 10, 20, 20); layout();
        QObject::connect(max, &QPushButton::clicked, [this] { normal = window.geometry(); max->hide(); restore->show(); window.setGeometry(0, 0, 800, 800); });
        QObject::connect(restore, &QPushButton::clicked, [this] { restore->hide(); max->show(); window.setGeometry(normal); });
    }
    void layout() { bar->setGeometry(0, 0, window.width(), 40); max->setGeometry(300, 0, 30, 40); restore->setGeometry(300, 0, 30, 40); close->setGeometry(330, 0, 30, 40); corner->setGeometry(window.width() - 30, window.height() - 30, 30, 30); }
    void open() { window.show(); pause(100); }
    /* From a place in the window, by some pixels. */
    QRect pull(QWidget *on, const QPoint &at, const QPoint &by)
    {
        layout(); const QPoint a = window.mapToGlobal(at), b = a + by;
        const auto send = [&](QEvent::Type t, const QPoint &p) { QMouseEvent e(t, on->mapFromGlobal(p), p, t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier); QCoreApplication::sendEvent(on, &e); };
        send(QEvent::MouseButtonPress, a); send(QEvent::MouseMove, a + by / 2); send(QEvent::MouseMove, b); send(QEvent::MouseButtonRelease, b); const QRect r = window.geometry();
        send(QEvent::MouseMove, b + QPoint(50, 50)); CHECK(window.geometry() == r); window.setGeometry(100, 100, 400, 300); return r;       /* over with the release */
    }
};
static void frame(QSettings &set)
{
    const auto place = [&] { set.sync(); return set.value("window/place").toRect(); }; const auto maximized = [&] { set.sync(); return set.value("window/maximized").toBool(); };
    const auto settle = [] { pause(800); };
    set.remove("window/place"); set.remove("window/maximized"); set.sync();
    {
        Frame f; f.open(); CHECK(f.window.geometry() == QRect(100, 100, 400, 300));      /* nothing is known yet */
        CHECK(f.pull(f.bar, { 200, 2 }, { 30, -40 }) == QRect(100, 60, 400, 340)); CHECK(f.pull(f.bar, { 200, 2 }, { 0, 400 }) == QRect(100, 250, 400, 150));       /* not smaller than the app allows, and the lower edge stays */
        CHECK(f.pull(f.bar, { 2, 2 }, { -20, -30 }) == QRect(80, 70, 420, 330)); CHECK(f.pull(f.bar, { 2, 2 }, { 300, 0 }) == QRect(300, 100, 200, 300)); CHECK(f.pull(f.bar, { 398, 2 }, { 25, -10 }) == QRect(100, 90, 425, 310)); CHECK(f.pull(f.corner, { 398, 298 }, { 40, 20 }) == QRect(100, 100, 440, 320)); CHECK(f.pull(f.corner, { 398, 298 }, { -390, -290 }) == QRect(100, 100, 200, 150));
        const QRect same(100, 100, 400, 300); CHECK(f.pull(f.bar, { 200, 20 }, { 30, 30 }) == same); CHECK(f.pull(&f.window, { 2, 150 }, { -30, 0 }) == same); CHECK(f.pull(&f.window, { 200, 298 }, { 0, 30 }) == same); CHECK(f.pull(f.close, { 340, 2 }, { 0, -30 }) == same);      /* the title, the edges of the app, and a button */
        /* the place is kept, and the one from before while it is maximized */
        f.window.setGeometry(150, 200, 500, 400); settle(); CHECK(place() == QRect(150, 200, 500, 400) && !maximized());
        f.layout(); f.max->click(); settle(); CHECK(place() == QRect(150, 200, 500, 400) && maximized()); { QMouseEvent e(QEvent::MouseButtonPress, QPoint(200, 2), f.window.mapToGlobal(QPoint(200, 2)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier), n(QEvent::MouseMove, QPoint(200, 60), f.window.mapToGlobal(QPoint(200, 60)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier); QCoreApplication::sendEvent(f.corner, &e); QCoreApplication::sendEvent(f.corner, &n); CHECK(f.window.geometry() == QRect(0, 0, 800, 800)); }
        /* full screen, or hidden: nothing new */
        f.bar->hide(); f.window.setGeometry(0, -1, 800, 801); settle(); CHECK(place() == QRect(150, 200, 500, 400) && maximized()); f.bar->show(); f.window.hide(); f.window.setGeometry(1, 1, 300, 300); settle(); CHECK(place() == QRect(150, 200, 500, 400) && maximized());
    }
    { Frame f; f.open(); CHECK(f.restore->isVisible() && f.normal == QRect(150, 200, 500, 400)); f.restore->click(); settle(); CHECK(!maximized()); }
    { Frame f; f.open(); CHECK(f.max->isVisible() && f.window.geometry() == QRect(150, 200, 500, 400)); f.window.move(160, 210); f.window.hide(); f.window.show(); pause(100); CHECK(f.window.pos() == QPoint(160, 210)); }       /* only once for a window */
    for (const QRect &r : { QRect(5000, 100, 400, 300), QRect(100, -200, 400, 300), QRect(-350, 100, 400, 300) }) { set.setValue("window/place", r); set.sync(); Frame f; f.open(); CHECK(f.window.geometry() == QRect(100, 100, 400, 300)); }       /* its monitor is gone */
    set.setValue("window/place", QRect(10, 20, 120, 60)); set.sync(); { Frame f; f.open(); CHECK(f.window.geometry() == QRect(10, 20, 200, 150)); }
    /* moved and maximized right away (before the 500 ms timer): the new normal place is still saved */
    {
        Frame f; f.open();
        f.window.setGeometry(120, 140, 420, 320);
        f.layout(); f.max->click(); settle();
        CHECK(place() == QRect(120, 140, 420, 320) && maximized());
    }
    /* even if the maximize handler resizes the window before hiding max_btn_, the normal place is not overwritten with the full work area */
    {
        Frame f; f.open(); f.restore->click(); settle();
        f.window.setGeometry(130, 150, 430, 330);
        f.window.setGeometry(0, 0, 800, 800); f.max->hide(); f.restore->show(); settle();
        CHECK(place() == QRect(130, 150, 430, 330) && maximized());
    }
    /* moved and closed right away (before the 500 ms timer): flushed on close */
    {
        Frame f; f.open(); f.restore->click(); settle();
        f.window.setGeometry(80, 90, 410, 310);
        f.window.close();
        CHECK(place() == QRect(80, 90, 410, 310) && !maximized());
    }
    /* off-screen stored place is ignored on start and replaced by the active screen's place once maximized */
    {
        set.setValue("window/place", QRect(-1585, 360, 1627, 891)); set.setValue("window/maximized", true); set.sync();
        Frame f; f.open();
        f.max->click(); settle();
        const QRect p = place();
        CHECK(maximized() && QRect(0, 0, 800, 800).contains(p) && p.isValid());
    }
    /* normal window whose top-left corner is off the screen: maximizing moves the stored place onto the active screen */
    {
        Frame f; f.open(); f.restore->click(); settle();
        f.window.setGeometry(-20, 100, 400, 300); QCoreApplication::processEvents();
        f.max->click(); settle();
        const QRect a = QGuiApplication::primaryScreen()->availableGeometry();
        CHECK(maximized() && place() == QRect(a.x() + (a.width() - 400) / 2, a.y() + (a.height() - 300) / 2, 400, 300));
    }
}

struct Seen { QStringList entries; QList<bool> enabled; bool fits = false; int separator = -1; };
/* Opens the menu below the button and chooses an entry; -1: none. */
static Seen choose(QToolButton *button, int entry)
{
    Seen s;
    bool opened = false;
    const auto look = [&] {
        QMenu *m = static_cast<QMenu *>(top("all_cameras_menu"));
        if (!m || opened) return;
        opened = true;
        QList<QAction *> all; for (QAction *a : m->actions()) if (a->isSeparator()) s.separator = all.size(); else { all << a; s.entries << a->text(); s.enabled << a->isEnabled(); }
        s.fits = m->width() >= m->sizeHint().width();
        if (entry < 0) { m->close(); return; }
        m->setActiveAction(all[entry]);
        QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(m, &e);
    };
    QTimer t; QObject::connect(&t, &QTimer::timeout, look); t.start(0);
    button->click(); QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall); t.stop();      /* the menu opens from the event loop */
    return s;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    cover[0] = 1;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QDir().mkpath(dir + "/temp"); qputenv("TMP", QDir::toNativeSeparators(dir + "/temp").toLocal8Bit());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config");
    { QSettings s(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); s.setValue("folder", dir + "/clips"); s.setValue("language/turkish", true); s.setValue("camera/902/wanted/card_recording", "always"); s.setValue("camera/903/wanted/power", "true"); s.setValue("update/check", "off"); }
    CHECK(put_cloud(base(), cover, cover + sizeof cover));
    const std::initializer_list<BYTE> usual = { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC };
    CHECK(put(0x45FF00, usual, a_count) && put(0x460450, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64 }, a_place) && put(0x45C830, usual, a_setMode)
          && put(0x45C770, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF }, a_chosen) && put(0x4900D0, usual, a_box)
          && put(0x45C8C0, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 }, a_turn) && put(0x45FC30, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x60, 0x56 }, a_fill));
    if (fails) return 1;
    QApplication application(argc, argv); application.setFont(QFont("Segoe UI", 9));
    CHECK(x_rpc(1) == 76);
    AppTexts texts; QCoreApplication::installTranslator(&texts);

    /* the main window: three cameras in two rooms, the button at its place */
    QWidget window; window.resize(1300, 800);
    Ui *u = g = new Ui(&window);
    u->bar = new QWidget(&window); u->bar->setObjectName("bar"); u->bar->setStyleSheet("QWidget#bar{background:#1e1e1e}"); u->bar->setGeometry(0, 0, 1300, 40); u->top = 40; u->bottom = 60; u->side = 20;
    u->page = new QWidget(&window); u->page->setGeometry(10, 40, 1280, 700); u->pages = u->page;
    /* the title, then the account and the views, then the buttons of the window */
    QHBoxLayout *whole = new QHBoxLayout(u->bar); whole->setContentsMargins(4, 4, 4, 4); QLabel *caption = new QLabel("Xiaomi Camera Viewer"); QWidget *area = new QWidget; QLabel *buttons = new QLabel; buttons->setFixedSize(90, 22); whole->addWidget(caption); whole->addStretch(0); whole->addWidget(area); whole->addSpacing(30); whole->addWidget(buttons);
    QHBoxLayout *line = new QHBoxLayout(area); line->setContentsMargins(0, 0, 0, 0); line->addStretch(0); QLabel *face = new QLabel, *name = new QLabel("Somebody Else"); face->setFixedSize(26, 26); name->setObjectName("user_name_"); name->setToolTip(name->text()); name->setFixedWidth(100); line->addWidget(face); line->addSpacing(6); line->addWidget(name);
    for (QWidget *w : { caption, name, face }) w->setStyleSheet("color:#aaaaaa"); u->box = new Box("v"); u->box->setObjectName("page_mode_cbx_"); u->box->setFixedSize(32, 32); line->addWidget(u->box);
    FakeCell *c[3]; for (int i = 0; i < 3; i++) { c[i] = new FakeCell(QString("90%1").arg(i), "n", 2); c[i]->setParent(u->page); c[i]->slow = true; u->all << c[i]; } c[2]->cam.model = "chuangmi.camera.026c02";
    /* the app has a frame drawn while the window is resized, and the other choices stay as they are */
    FramelessHelper *helper = new FramelessHelper(&window), *other = new FramelessHelper(&application); for (FramelessHelper *h : { helper, other }) { h->setRubberBandOnMove(true); h->setRubberBandOnResize(true); }
    window.show(); QCoreApplication::processEvents(); window.hide(); window.show();
    CHECK(!helper->on_resize && helper->on_move && other->on_resize);
    /* a setting that was changed before the app was closed is sent and looked at, with the definitions in the module */
    const auto sent = [] { QMutexLocker l(&cloud.lock); return cloud.sent.size(); };
    CHECK(wait([&] { return sent() == 1; }) && cloud.sent[0].path == "/miotspec/prop/set" && cloud.sent[0].params == QJsonArray({ QJsonObject{ { "did", "902" }, { "siid", 2 }, { "piid", 7 }, { "value", 0 } } }) && cloud.sent[0].thread != GetCurrentThreadId());
    { const auto left = [] { QSettings s(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); s.sync(); return s.contains("camera/902/wanted/card_recording"); }; CHECK(left() && wait([&] { return !left(); }, 60000) && sent() == 2 && cloud.sent[1].path == "/miotspec/prop/get"); }
    /* and is told once below the button, because the window for it is closed */
    CHECK(wait([] { return said() == QString::fromUtf8("Uyguland\xC4\xB1: n - SD karta kay\xC4\xB1t: S\xC3\xBCrekli"); }, 30000)); CHECK(wait([] { return said().isEmpty(); }, 30000) && !wait([] { return !said().isEmpty(); }, 2500));
    /* a patch that was put in place before this start is told once, too; not another one */
    { const auto kept = [](const char *patch) { QSettings s(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); if (patch) s.setValue("update/installed", patch); s.sync(); return s.contains("update/installed"); };
      kept("0.0.1"); CHECK(!wait([] { return !said().isEmpty(); }, 2500)); kept(PATCH_VERSION); CHECK(wait([] { return said() == "Yama " PATCH_VERSION " kuruldu"; }, 30000) && !kept(nullptr) && wait([] { return said().isEmpty(); }, 30000)); }
    QToolButton *button = window.findChild<QToolButton *>("all_cameras_button"), *recordings = window.findChild<QToolButton *>("recordings_button");
    CHECK(button && recordings && window.findChildren<QToolButton *>("all_cameras_button").size() == 1 && line->indexOf(button) == line->indexOf(recordings) - 1); if (!button || !recordings) return 1;
    const QString play_tr = QString::fromUtf8("T\xC3\xBCm kameralar\xC4\xB1 a\xC3\xA7"), stop_tr = QString::fromUtf8("T\xC3\xBCm kameralar\xC4\xB1 kapat"), arrow = QString(" ") + QChar(0x25BE);
    CHECK(button->text() == QString::fromUtf8("T\xC3\xBCm kameralar") + arrow);
    /* in a narrow window the name of the account makes room for the buttons, and comes back in a wide one */
    const auto bar = [&](int width) { u->bar->resize(width, 40); pause(150); };
    const auto apart = [&] { QRect before; for (int i = 0; i < line->count(); i++) if (QWidget *w = line->itemAt(i)->widget()) if (w->isVisible() && w->width()) { if (before.isValid() && w->x() <= before.right()) return false; before = w->geometry(); } return true; };
    CHECK(name->width() == 100 && name->text() == "Somebody Else" && apart());
    bar(720); CHECK(apart() && name->width() > 0 && name->width() < 100 && name->text().endsWith(QChar(0x2026)) && button->width() >= button->sizeHint().width() && recordings->width() >= recordings->sizeHint().width()); u->bar->grab().save(dir + "/bar-720.png");
    bar(640); CHECK(apart() && name->width() == 0); u->bar->grab().save(dir + "/bar-640.png");
    bar(1300); CHECK(name->width() == 100 && name->text() == "Somebody Else");
    /* the buttons lose their texts only when there is no room for them, and get them back at the same width */
    { const auto whole = [&] { return button->text().size() > 2 && recordings->text().size() > 2; }; const auto at = [&](int w) { u->bar->resize(w, 40); for (int i = 0; i < 4; i++) QCoreApplication::processEvents(); return whole(); };
      int down = 1300, up; while (down > 400 && at(down)) down--; up = down; while (up < 1300 && !at(up)) up++; printf("  texts from %d, needs %d\n", up, u->bar->layout()->minimumSize().width()); CHECK(down > 400 && up == down + 1 && whole() && name->width() == 0 && u->bar->layout()->minimumSize().width() == up && apart()); bar(1300); CHECK(whole() && name->width() == 100); }
    /* before the app has its main window ready there is nothing to choose, but the settings of all cameras */
    const QString settings_tr = QString::fromUtf8("Kamera ayarlar\xC4\xB1");
    { const Seen s = choose(button, -1); CHECK(s.entries == QStringList({ play_tr, stop_tr, QString::fromUtf8("T\xC3\xBCm\xC3\xBCn\xC3\xBC kaydet"), QString::fromUtf8("Kayd\xC4\xB1 durdur"), settings_tr }) && s.enabled == QList<bool>({ false, false, false, false, true }) && s.fits && s.separator == 4); }
    u->state = 7; u->room = u->all; app<CallInt>(0x45C830)(u, nullptr, 2);
    { const Seen s = choose(button, -1); CHECK(s.enabled == QList<bool>({ true, true, true, true, true }) && c[0]->plays == 0 && said().isEmpty()); }

    u->state = 3; CHECK(choose(button, -1).enabled == QList<bool>({ false, false, false, false, true })); u->state = 7;      /* the app gets its list of cameras again */

    /* the window with the settings, from here and from the user menu, where every entry of the module has a separator */
    CHECK(!top("camera_settings")); choose(button, 4); QWidget *panel = top("camera_settings"); CHECK(panel && panel->isVisible() && panel->windowTitle() == settings_tr && panel->findChild<QListWidget *>("cameras")->count() == 3 && c[0]->plays == 0 && said().isEmpty()); if (!panel) return 1; panel->hide();
    {
        const QString files = "files", devices = QCoreApplication::translate("FaceMenu", "QMenuManageDevices"), recordings_tr = QString::fromUtf8("SD kart kay\xC4\xB1tlar\xC4\xB1"), layouts_tr = QString::fromUtf8("Kamera d\xC3\xBCzenleri"), updates_tr = QString::fromUtf8("Yama hakk\xC4\xB1nda ve g\xC3\xBCncellemeler");
        QMenu m; m.setObjectName("QMenuMain"); m.addAction(files); m.addSeparator(); m.addAction(devices); m.show(); m.hide(); m.show();
        CHECK(lines(&m) == QStringList({ files, "-", recordings_tr, "-", settings_tr, "-", layouts_tr, "-", updates_tr, "-", devices }));
        for (QAction *a : m.actions()) if (a->text() == settings_tr) a->trigger(); CHECK(panel->isVisible() && top("camera_settings") == panel); panel->hide(); m.hide();
        QMenu other; other.setObjectName("QMenuMain"); other.addAction(files); other.show(); CHECK(lines(&other) == QStringList({ files, "-", recordings_tr, "-", settings_tr, "-", layouts_tr, "-", updates_tr })); other.hide();
    }

    /* the page "About" of the app, with its rows as in the EXE: it tells about the patch, and leads to its window */
    {
        struct Settings : QDialog {
            /* As IMIChildWindow2::showDialog: the app goes on after it, and only its close button ends the loop. */
            QEventLoop loop; QPushButton *x = new QPushButton("x", this); bool stuck = false;
            void showDialog() { x->setObjectName("QPushButtonClose"); connect(x, &QPushButton::clicked, this, [this] { loop.exit(0); }); setModal(true); show(); QTimer::singleShot(3000, this, [this] { if (loop.isRunning()) { stuck = true; loop.exit(0); } }); loop.exec(); close(); }
            QStackedWidget *pages = new QStackedWidget; QWidget *first = new QWidget, *page = new QWidget; QGridLayout *rows = new QGridLayout(page); QLabel *version = new QLabel("1.5.3");
            explicit Settings(int links = 3)
            {
                (new QVBoxLayout(this))->addWidget(pages); (new QGridLayout(first))->addWidget(new QLabel("files"), 0, 0); pages->addWidget(first); pages->addWidget(page); resize(600, 420);
                QLabel *logo = new QLabel; QPixmap p(160, 160); p.fill(Qt::red); logo->setPixmap(p); logo->setFixedSize(160, 160); rows->addWidget(logo, 0, 0, 4, 12, Qt::AlignCenter); rows->addWidget(version, 4, 0, 1, 12, Qt::AlignCenter); QPushButton *u = new QPushButton("Update"); u->setFixedSize(160, 40); u->setStyleSheet("QPushButton{border:1px solid #CCCCCC;border-radius:5px;}QPushButton:hover{color:rgb(240,123,32);}"); rows->addWidget(u, 5, 0, 1, 12, Qt::AlignCenter);
                QWidget *w = new QWidget; QHBoxLayout *h = new QHBoxLayout(w); h->setSpacing(160); for (int i = 0; i < links; i++) h->addWidget(new QLabel("<a href='x'>link</a>")); rows->addWidget(w, 6, 0, 1, 12, Qt::AlignCenter); rows->addWidget(new QPushButton("Revoke"), 7, 0, 1, 12, Qt::AlignCenter);
                QWidget *c = new QWidget; (new QHBoxLayout(c))->addWidget(new QLabel("Xiaomi Communications Co., Ltd.")); rows->addWidget(c, 8, 0, 1, 12, Qt::AlignCenter);
            }
        };
        const auto told = [](QWidget *w) { return w->findChildren<QLabel *>("patch_about"); };
        Settings a; a.setModal(true); a.show(); QCoreApplication::processEvents(); CHECK(told(&a).isEmpty()); a.pages->setCurrentIndex(1); a.pages->setCurrentIndex(0); a.pages->setCurrentIndex(1); QCoreApplication::processEvents(); CHECK(told(&a).size() == 1); if (told(&a).isEmpty()) return 1;
        QLabel *l = told(&a)[0]; CHECK(l->isVisible()); CHECK(l->text().startsWith(QString::fromUtf8("Bu uygulama yamal\xC4\xB1" "d\xC4\xB1r (yama " PATCH_VERSION "). <a")) && l->y() > a.version->y() && l->height() >= l->heightForWidth(l->width())); a.grab().save(dir + "/about.png");
        { const auto at = [&](int row) { return a.rows->itemAtPosition(row, 0)->widget(); }; CHECK(at(6)->layout()->spacing() == 36 && at(5)->styleSheet().contains(":hover") && at(5)->styleSheet().contains("font-size:13px") && at(7)->styleSheet().contains("font-size:13px") && a.version->text() == "1.5.3" && at(6)->findChildren<QLabel *>()[0]->text() == "<a href='x'>link</a>"); }
        const auto window_of = [] { return top("update_window"); }; CHECK(!window_of() || !window_of()->isVisible()); a.hide(); QTimer::singleShot(100, [&] { emit l->linkActivated("patch"); }); a.showDialog(); CHECK(!a.stuck && !a.isVisible()); CHECK(wait([&] { return window_of() && window_of()->isVisible(); }, 30000) && !QApplication::activeModalWidget() && window_of()->isEnabled()); if (window_of()) window_of()->close();
        { Settings e; delete e.x; e.x = nullptr; e.show(); e.pages->setCurrentIndex(1); QCoreApplication::processEvents(); CHECK(told(&e).size() == 1); emit told(&e)[0]->linkActivated("patch"); pause(600); CHECK(e.isVisible()); e.close(); if (window_of()) window_of()->close(); }        /* without that button the window is left alone */
        /* another page, or this one in another version of the app: nothing is added */
        Settings b(2); b.show(); b.pages->setCurrentIndex(1); QCoreApplication::processEvents(); CHECK(told(&b).isEmpty() && b.rows->itemAtPosition(6, 0)->widget()->layout()->spacing() == 160 && !b.rows->itemAtPosition(7, 0)->widget()->styleSheet().contains("font-size")); Settings c1; c1.version->setText("Files"); c1.show(); c1.pages->setCurrentIndex(1); QCoreApplication::processEvents(); CHECK(told(&c1).isEmpty()); Settings d; d.rows->addWidget(new QLabel("more"), 9, 0); d.show(); d.pages->setCurrentIndex(1); QCoreApplication::processEvents(); CHECK(told(&d).isEmpty());
    }

    /* only the cameras of the selected room, also when they are on another page or not shown */
    u->room = { c[1], c[2] }; app<CallInt>(0x45C830)(u, nullptr, 1);
    choose(button, 0); CHECK(c[0]->plays == 0 && c[1]->plays == 1 && c[2]->plays == 1 && said() == QString::fromUtf8("Ba\xC4\x9Flan\xC4\xB1yor: 0 / 2"));
    const QRect inside(window.mapToGlobal(QPoint(0, 0)), window.size()); CHECK(inside.contains(notice()->geometry()) && notice()->y() >= button->mapToGlobal(QPoint(0, button->height())).y() && !notice()->isActiveWindow());
    window.grab().save(dir + "/window.png"); notice()->grab().save(dir + "/notice.png");
    c[1]->con.state = 10; CHECK(wait([] { return said() == QString::fromUtf8("Ba\xC4\x9Flan\xC4\xB1yor: 1 / 2"); }));       /* by itself */
    c[2]->con.state = 11; CHECK(wait([] { return said() == QString::fromUtf8("1 ba\xC4\x9Fland\xC4\xB1, 1 \xC3\xA7" "evrimd\xC4\xB1\xC5\x9F\xC4\xB1"); }));
    CHECK(!wait([] { return said().isEmpty(); }, 6000) && wait([] { return said().isEmpty(); }, 30000));         /* and then it goes away */

    /* stopping asks once if something is recorded in the room, whatever happens in another one */
    NoShow no_show; application.installEventFilter(&no_show);
    QString question; int asked = 0;
    const auto stop = [&](const QString &answer) {
        QTimer t; QObject::connect(&t, &QTimer::timeout, [&] {
            QWidget *q = top("ask_stop"); if (!q) return;
            t.stop(); asked++; for (QLabel *l : q->findChildren<QLabel *>("qt_msgbox_label")) question = l->text(); q->grab().save(dir + "/ask.png");
            for (QAbstractButton *b : q->findChildren<QAbstractButton *>()) if (b->text() == answer) { b->click(); return; }
            CHECK(!"no such button"); q->close(); });
        t.start(20); choose(button, 1); QCoreApplication::processEvents();
    };
    /* Before that a camera that was closed and connects all the same is stopped again, twice a second. */
    const auto touch = [](FakeCell *f) { const QPoint p(5, 5); QMouseEvent e(QEvent::MouseButtonPress, p, f->mapToGlobal(p), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier); QCoreApplication::sendEvent(f->play, &e); };
    c[0]->con.state = 10; c[0]->record->click(); stop(""); CHECK(asked == 0 && c[1]->stops >= 1 && c[0]->stops == 0 && c[0]->ends == 0);
    c[1]->con.state = 2; CHECK(wait([] { return said() == QString::fromUtf8("1 kapat\xC4\xB1ld\xC4\xB1"); }));
    u->room = u->all; const int closed = c[1]->stops; touch(c[1]); c[1]->con.state = c[2]->con.state = 10; c[2]->record->click();
    stop(QString::fromUtf8("\xC4\xB0ptal")); CHECK(asked == 1 && question == QString::fromUtf8("Kay\xC4\xB1t yapan kamera: 2. T\xC3\xBCm kameralar kapat\xC4\xB1l\xC4\xB1rsa kay\xC4\xB1tlar\xC4\xB1 da biter.") && c[1]->stops == closed && c[0]->ends + c[2]->ends == 0);
    stop(stop_tr); CHECK(asked == 2 && c[1]->stops > closed && c[0]->ends == 1 && c[2]->ends == 1);
    CHECK(wait([&] { return c[0]->stops >= 1 && c[2]->stops >= 1; })); for (FakeCell *f : c) f->con.state = 2; CHECK(wait([] { return said() == QString::fromUtf8("3 kapat\xC4\xB1ld\xC4\xB1"); }) && c[0]->ends == 1);
    /* one that connects all the same is stopped again, without a word, until the user clicks on it */
    CHECK(wait([] { return said().isEmpty(); }, 30000)); const int before = c[1]->stops; c[1]->con.state = 10; CHECK(wait([&] { return c[1]->stops > before; }) && said().isEmpty()); c[1]->con.state = 2;
    touch(c[1]); const int again = c[1]->stops; c[1]->con.state = 10; CHECK(!wait([&] { return c[1]->stops > again; }, 1500));

    /* recording: the cameras of the room begin, and the number in the title bar is that of all rooms, at once and also for a camera that the user records */
    QLabel *count = window.findChild<QLabel *>("recording_count"); CHECK(count && count->isHidden() && line->indexOf(count) == line->indexOf(button) - 1); if (!count) return 1;
    CHECK(wait([] { return said().isEmpty(); }, 30000)); const auto number = [&] { return count->isHidden() ? QString() : count->text(); }; const QString dot = QString(QChar(0x25CF)) + ' ';
    for (FakeCell *f : c) { touch(f); f->con.state = 10; } c[1]->con.state = 2; const int began = c[0]->begins, played = c[1]->plays; u->room = { c[1], c[2] }; app<CallInt>(0x45C830)(u, nullptr, 1);
    c[0]->record->click(); CHECK(number() == dot + "1" && count->toolTip() == QString::fromUtf8("B\xC3\xBCt\xC3\xBCn odalarda kay\xC4\xB1t yapan kamera: 1"));
    choose(button, 2); CHECK(number() == dot + "2" && c[1]->plays == played + 1 && said() == QString::fromUtf8("Kay\xC4\xB1t ba\xC5\x9Flat\xC4\xB1l\xC4\xB1yor: 1 / 2")); c[1]->con.state = 10; CHECK(wait([&] { return number() == dot + "3"; }) && said() == QString::fromUtf8("2 kay\xC4\xB1tta") && c[0]->begins == began + 1);
    /* in the narrowest window of the app all has room, and with the pages, too, at least the number has */
    const auto narrow = [&](const QString &picture) {
        const auto whole = [](QWidget *w) { return w->width() >= w->sizeHint().width(); };
        bar(660); CHECK(apart() && whole(count)); app<CallInt>(0x45C830)(u, nullptr, 2); CHECK(wait([&] { return window.findChild<QWidget *>("pager")->isHidden(); }, 30000)); CHECK(wait([&] { return u->bar->width() == 660 && apart() && whole(count) && whole(button) && whole(recordings); }, 30000)); u->bar->grab().save(dir + picture); app<CallInt>(0x45C830)(u, nullptr, 1); bar(1300);
    };
    narrow("/bar-recording.png");
    choose(button, 3); CHECK(number() == dot + "1" && said() == QString::fromUtf8("2 kay\xC4\xB1t durduruldu") && c[1]->ends && c[1]->stop->isEnabled() && c[1]->con.state == 10);
    choose(button, 3); CHECK(said() == QString::fromUtf8("Kay\xC4\xB1t yapan kamera yoktu") && number() == dot + "1"); c[0]->end->click(); CHECK(number().isEmpty() && count->isHidden()); u->room = u->all; c[2]->record->click(); CHECK(number() == dot + "1");

    /* the texts have room in each language, the longest result also in a narrow window */
    const auto fits = [&](const QString &name, const QString &play, const QString &result, const char *picture, const QString &record, const QString &end, const QString &tip, const QString &set) {
        window.resize(1300, 800); QCoreApplication::processEvents();
        CHECK(wait([&] { return button->text() == name + arrow && button->width() >= button->sizeHint().width(); }) && button->height() >= button->fontMetrics().height());
        const Seen s = choose(button, -1); CHECK(s.fits && s.entries.value(0) == play && s.entries.value(2) == record && s.entries.value(3) == end && s.entries.value(4) == set && count->toolTip() == tip);
        narrow(QString(picture).replace("notice", "bar"));
        const int states[] = { 11, 14, 5 }; for (int i = 0; i < 3; i++) c[i]->con.state = states[i];
        choose(button, 0); CHECK(said() == result && notice()->width() >= notice()->sizeHint().width()); notice()->grab().save(dir + picture);
        window.resize(320, 800); choose(button, 0); CHECK(said() == result && notice()->width() <= 320 && notice()->height() >= notice()->heightForWidth(notice()->width()) && notice()->x() >= window.mapToGlobal(QPoint(0, 0)).x());
    };
    fits(QString::fromUtf8("T\xC3\xBCm kameralar"), play_tr, QString::fromUtf8("1 \xC3\xA7" "evrimd\xC4\xB1\xC5\x9F\xC4\xB1, 1 PIN kodu bekliyor, 1 uygulamada desteklenmiyor"), "/notice-tr.png", QString::fromUtf8("T\xC3\xBCm\xC3\xBCn\xC3\xBC kaydet"), QString::fromUtf8("Kayd\xC4\xB1 durdur"), QString::fromUtf8("B\xC3\xBCt\xC3\xBCn odalarda kay\xC4\xB1t yapan kamera: 1"), settings_tr);
    QMenu *languages = new QMenu; languages->setObjectName("QMenuLanguage"); QActionGroup group(languages);
    for (const char *s : { "x", "English" }) { QAction *a = languages->addAction(s); a->setCheckable(true); a->setActionGroup(&group); }
    languages->show(); languages->hide(); languages->actions()[1]->setChecked(true); QCoreApplication::installTranslator(&texts);
    fits("All cameras", "Open all cameras", "1 offline, 1 waiting for the PIN code, 1 not supported by the app", "/notice-en.png", "Record all", "Stop recording", "Cameras that are recording, in all rooms: 1", "Camera settings");
    texts.chinese = true; QCoreApplication::installTranslator(&texts);
    fits(QString::fromUtf8("\xE5\x85\xA8\xE9\x83\xA8\xE6\x91\x84\xE5\x83\x8F\xE6\x9C\xBA"), QString::fromUtf8("\xE6\x89\x93\xE5\xBC\x80\xE5\x85\xA8\xE9\x83\xA8\xE6\x91\x84\xE5\x83\x8F\xE6\x9C\xBA"), QString::fromUtf8("1 \xE4\xB8\xAA\xE7\xA6\xBB\xE7\xBA\xBF, 1 \xE4\xB8\xAA\xE9\x9C\x80\xE8\xA6\x81 PIN \xE7\xA0\x81, 1 \xE4\xB8\xAA\xE4\xB8\x8D\xE5\x8F\x97\xE5\xBA\x94\xE7\x94\xA8\xE6\x94\xAF\xE6\x8C\x81"), "/notice-zh.png", QString::fromUtf8("\xE5\x85\xA8\xE9\x83\xA8\xE5\xBD\x95\xE5\x88\xB6"), QString::fromUtf8("\xE5\x81\x9C\xE6\xAD\xA2\xE5\xBD\x95\xE5\x88\xB6"), QString::fromUtf8("\xE6\x89\x80\xE6\x9C\x89\xE6\x88\xBF\xE9\x97\xB4\xE4\xB8\xAD\xE6\xAD\xA3\xE5\x9C\xA8\xE5\xBD\x95\xE5\x88\xB6\xE7\x9A\x84\xE6\x91\x84\xE5\x83\x8F\xE6\x9C\xBA\xEF\xBC\x9A" "1"), QString::fromUtf8("\xE6\x91\x84\xE5\x83\x8F\xE6\x9C\xBA\xE8\xAE\xBE\xE7\xBD\xAE"));

    /* the main window goes away while cameras connect, for example when the user logs out */
    CHECK(!count->isHidden()); c[0]->con.state = c[1]->con.state = 2; choose(button, 0); delete u->page; delete u; g = nullptr; pause(1200);
    { const Seen s = choose(button, -1); CHECK(s.enabled == QList<bool>({ false, false, false, false, true })); }
    CHECK(wait([&] { return count->isHidden(); }, 30000));        /* its cells are gone */
    { QSettings s(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); frame(s); }
    /* the end of the app waits for a request that is on its way */
    { cloud.delay = 1500; const int before = sent(); FakeCell late("903", "n", 2); late.cam.model = "xiaomi.camera.c201"; CHECK(wait([&] { return sent() == before + 1; })); QMetaObject::invokeMethod(&application, "aboutToQuit"); CHECK(cloud.done == before + 1 && cloud.full && cloud.gone == cloud.made && !cloud.nested && !cloud.wrong); }
    printf("%d checks, %d failed\n", checks, fails);
    fflush(stdout);
    return fails != 0;
}
