/* Checks src/connect.cpp and src/all_cameras.cpp with cells like the app's. Usage: connect_test <empty folder> */
#include "../src/all_cameras.h"
#include "../src/connect.h"
#include "../src/text.h"
#include "../src/view.h"
#include "fake_cell.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QTimer>
#include <cstddef>
#include <cstdio>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

/* ---- stands in for download.c ---- */
static QVector<dl_camera> cams;
static QVector<dl_job> queue;
unsigned dl_cameras(dl_camera *o, unsigned n) { for (unsigned i = 0; i < n && i < unsigned(cams.size()); i++) o[i] = cams[i]; return unsigned(cams.size()); }
unsigned dl_clips(const char *, dl_clip *, unsigned) { return 0; }
unsigned dl_jobs(dl_job *o, unsigned n) { for (unsigned i = 0; i < n && i < unsigned(queue.size()); i++) o[i] = queue[i]; return unsigned(queue.size()); }
static int full;
int dl_paused() { return full; }
void dl_cancel(unsigned) {}
void dl_forget(const char *, DWORD, unsigned) {}
int dl_move(unsigned, const WCHAR *) { return 1; }
unsigned dl_add(const char *, dl_clip, const WCHAR *, int, int) { return 0; }
static void connected(const char *did, bool on, bool stuck = false)
{
    for (dl_camera &c : cams) if (!strcmp(c.did, did)) { c.connected = on; c.stuck = stuck; return; }
    dl_camera c = {}; strcpy(c.did, did); c.connected = on; c.stuck = stuck; cams << c;
}
static void job(const char *did, dl_state s) { dl_job j = {}; j.id = 1; strcpy(j.did, did); j.state = s; queue = { j }; }

/* ---- for all_cameras.cpp ---- */
QString T(const char *s) { return QString::fromUtf8(s); }
static QStringList in_room;
QStringList view_room() { return in_room; }
const char MENU_STYLE[] = "";

/* QMessageBox::showEvent needs the Windows platform plugin; these tests run without a screen. */
class NoShow : public QObject { bool eventFilter(QObject *o, QEvent *e) override { return e->type() == QEvent::Show && o->objectName() == "ask_stop"; } };
static QWidget *top(const char *name) { for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == name) return w; return nullptr; }

/* The app deletes its main window while the menu or the question is open, for example when the user is logged out. */
static void windowGoes()
{
    cams.clear(); queue.clear(); full = 0; NoShow no_show; qApp->installEventFilter(&no_show);
    Library l; Connector c(&l, nullptr); AllCameras all(&c, nullptr); FakeCell v("p0", "n", 10), w("p1", "n", 2); for (FakeCell *f : { &v, &w }) { f->show(); f->hide(); } v.record->click(); in_room = QStringList({ "p0", "p1" });
    int menus = 0, asked = 0;
    /* entry: chosen in the menu; -1: the window goes away before that; -2: closed without a choice. answer: to the question, if there is still a window */
    const auto click = [&](int entry, const char *answer) {
        QWidget *window = new QWidget, *views = new QWidget; QHBoxLayout *line = new QHBoxLayout(window); line->addWidget(views); window->show(); all.addButton(views);
        QToolButton *b = window->findChild<QToolButton *>("all_cameras_button"); CHECK(b); if (!b) return; QPointer<QWidget> there(window);
        QTimer ask; QObject::connect(&ask, &QTimer::timeout, [&] { QWidget *q = top("ask_stop"); if (!q) return; ask.stop(); asked++; if (!answer) { delete window; return; } for (QPushButton *x : q->findChildren<QPushButton *>()) if (x->text() == answer) { x->click(); return; } CHECK(!"no such button"); q->close(); }); ask.start(10);
        bool opened = false; QTimer look; QObject::connect(&look, &QTimer::timeout, [&] { QMenu *m = static_cast<QMenu *>(top("all_cameras_menu")); if (!m) return; look.stop(); opened = true; menus++; if (entry == -2) { m->close(); return; } if (entry < 0) { delete window; return; } m->setActiveAction(m->actions()[entry]); QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier); QCoreApplication::sendEvent(m, &e); }); look.start(5);
        /* as with the mouse: when the menu opens, the button is done with it, because the window can take the button with it */
        for (QEvent::Type t : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) { QMouseEvent e(t, QPoint(5, 5), b->mapToGlobal(QPoint(5, 5)), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier); QCoreApplication::sendEvent(b, &e); }
        CHECK(!opened && there); QElapsedTimer t; t.start(); while (!opened && t.elapsed() < 60000) QCoreApplication::processEvents(); ask.stop(); CHECK(bool(there) == (entry == -2 || (entry >= 0 && answer))); CHECK(!top("all_cameras_menu") && !top("ask_stop")); if (there) delete window;
    };
    /* it goes between the click and the menu */
    { QWidget *window = new QWidget, *views = new QWidget; (new QHBoxLayout(window))->addWidget(views); window->show(); all.addButton(views); window->findChild<QToolButton *>("all_cameras_button")->click(); delete window; QCoreApplication::processEvents(); CHECK(!top("all_cameras_menu")); }
    /* two clicks before the menu could open make one menu */
    { QWidget *window = new QWidget, *views = new QWidget; (new QHBoxLayout(window))->addWidget(views); window->show(); all.addButton(views); QToolButton *b = window->findChild<QToolButton *>("all_cameras_button"); b->click(); b->click(); int most = 0, looks = 0;
      QTimer look; QObject::connect(&look, &QTimer::timeout, [&] { int n = 0; for (QWidget *x : QApplication::topLevelWidgets()) n += x->objectName() == "all_cameras_menu"; most = qMax(most, n); if (n && ++looks > 5) if (QWidget *p = QApplication::activePopupWidget()) p->close(); }); look.start(5);
      for (int i = 0; i < 40; i++) { QCoreApplication::processEvents(); Sleep(5); } CHECK(most == 1); delete window; }
    click(-2, nullptr); CHECK(menus == 1 && !asked && !all.busy() && w.plays == 0 && v.stops + v.ends == 0); menus = 0;
    click(-1, nullptr); CHECK(menus == 1 && !asked && !all.busy() && w.plays == 0 && v.stops + v.ends == 0);
    click(1, nullptr); CHECK(menus == 2 && asked == 1 && !all.busy() && v.stops + v.ends == 0);        /* no answer is not a yes */
    click(1, "Cancel"); CHECK(menus == 3 && asked == 2 && !all.busy() && v.ends == 0); click(1, "Close all cameras"); CHECK(menus == 4 && asked == 3 && v.ends == 1);
    in_room.clear(); qApp->removeEventFilter(&no_show);
}

static void allCameras()
{
    const QDateTime t(QDate(2026, 12, 7), QTime(12, 0));
    cams.clear(); queue.clear(); full = 0;
    Library l; l.setAuto(AutoOff, QTime(3, 0), false); l.setAutoOpen(false);
    Connector c(&l, nullptr);

    /* two at a time; the next one begins when one of them is there or has failed for good */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 2), w("p1", "n", 4), x("p2", "n", 2), y("p3", "n", 2), z("p4", "n", 2);
        const auto plays = [&] { return QList<int>{ v.plays, w.plays, x.plays, y.plays, z.plays }; }; typedef QList<int> P;
        all.connectAll({ "p0", "p1", "p2", "p3", "p4" }, t); CHECK(plays() == P({ 1, 1, 0, 0, 0 }) && all.busy() && all.text() == "Connecting: 0 of 5");
        CHECK(v.shows == 1 && v.hides == 1);                    /* never shown before: filled, and hidden again */
        v.con.state = 7; w.con.state = 9; all.step(t.addSecs(1)); CHECK(plays() == P({ 1, 1, 0, 0, 0 }));
        v.con.state = 10; all.step(t.addSecs(2)); CHECK(plays() == P({ 1, 1, 1, 0, 0 }) && all.text() == "Connecting: 1 of 5");
        w.con.state = 4; all.step(t.addSecs(3)); CHECK(plays() == P({ 1, 1, 1, 1, 0 }));     /* the app has given up: not tried over and over */
        x.con.state = 5; y.con.state = 10; all.step(t.addSecs(4)); CHECK(plays() == P({ 1, 1, 1, 1, 1 }) && all.busy());
        all.step(t.addSecs(93)); CHECK(all.busy()); all.step(t.addSecs(94)); CHECK(!all.busy() && plays() == P({ 1, 1, 1, 1, 1 }) && z.stops == 0);    /* 90 s for each, from its own beginning */
        CHECK(all.text() == "2 connected, 1 waiting for the PIN code, 2 did not connect");
    }
    /* what cannot be connected, or is already, is left alone and counted */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 10), w("p1", "n", 11), x("p2", "n", 3), y("p3", "n", 5), u("p5", "n", 14);
        all.connectAll({ "p0", "p1", "p2", "p3", "p5", "gone" }, t); CHECK(!all.busy() && v.plays + w.plays + x.plays + y.plays + u.plays == 0);
        QCoreApplication::sendPostedEvents(&all); CHECK(v.resumes + w.resumes + x.resumes + y.resumes + u.resumes == 0);     /* one that is asleep is never woken up */
        CHECK(all.text() == "1 connected, 1 offline, 1 asleep, 1 waiting for the PIN code, 1 not supported by the app, 1 did not connect");
    }
    /* those that connect already count for the two; one that is being disconnected is waited for */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 7), w("p1", "n", 1), x("p2", "n", 2), y("p3", "n", 8);
        all.connectAll({ "p2", "p0", "p1", "p3" }, t); CHECK(v.plays + w.plays + x.plays + y.plays == 0);
        v.con.state = 10; all.step(t.addSecs(1)); CHECK(x.plays == 1 && y.plays == 0);
        w.con.state = 2; all.step(t.addSecs(2)); CHECK(w.plays == 1);        /* its properties were read, nobody had played it */
        w.con.state = x.con.state = 10; all.step(t.addSecs(3)); CHECK(all.busy() && y.plays == 0 && all.text() == "Connecting: 3 of 4");
        y.con.state = 2; all.step(t.addSecs(4)); CHECK(y.plays == 1); y.con.state = 10; all.step(t.addSecs(5)); CHECK(all.text() == "4 connected");
    }
    /* stopping: what plays, connects or records */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 10), w("p1", "n", 7), x("p2", "n", 1), y("p3", "n", 10), z("p4", "n", 4), u("p5", "n", 11);
        const QStringList ids = { "p0", "p1", "p2", "p3", "p4", "p5", "gone" };
        for (FakeCell *f : { &v, &w, &x, &y, &z, &u }) { f->show(); f->hide(); f->slow = true; }
        CHECK(AllCameras::recording(ids) == 0); y.record->click(); CHECK(AllCameras::recording(ids) == 1 && AllCameras::recording({ "p0" }) == 0);
        all.stopAll(ids, t); CHECK(v.stops == 1 && w.stops == 1 && x.stops == 0 && z.stops == 0 && u.stops == 0 && y.stops == 0 && y.ends == 1 && all.text() == "Closing: 0 of 4");
        all.step(t.addSecs(1)); CHECK(y.stops == 1 && y.ends == 1 && v.stops == 1);         /* its file is closed first */
        v.con.state = w.con.state = y.con.state = 2; x.con.state = 6; all.step(t.addSecs(2)); CHECK(x.stops == 0); x.con.state = 7; all.step(t.addSecs(2)); CHECK(x.stops == 1 && all.text() == "Closing: 3 of 4");
        x.con.state = 4; all.step(t.addSecs(3)); CHECK(!all.busy() && all.text() == "4 closed" && !AllCameras::recording(ids));
        all.stopAll(ids, t.addSecs(4)); CHECK(!all.busy() && all.text() == "No camera was connected" && v.stops == 1);
        /* one that does not stop */
        v.con.state = 10; all.stopAll({ "p0" }, t); all.step(t.addSecs(74)); CHECK(all.busy() && v.stops == 2); all.step(t.addSecs(75)); CHECK(!all.busy() && all.text() == "1 could not be stopped");
        /* a recording whose camera has failed meanwhile is ended too */
        z.setRecording(true); all.stopAll({ "p4" }, t); CHECK(z.ends == 1); all.step(t.addSecs(1)); CHECK(!all.busy() && z.stops == 0 && all.text() == "1 closed");
    }
    /* the app forgets a stop while it waits for the cloud: the cell says stopped, and the camera connects all the same */
    {
        AllCameras all(&c, nullptr); FakeCell v("w0", "n", 2), w("w1", "n", 2); const auto lost = [&](FakeCell &f, const QDateTime &n) { all.connectAll({ f.cam.did }, n); f.con.state = 7; f.asking = true; const int before = f.stops; all.stopAll({ f.cam.did }, n.addSecs(1)); all.step(n.addSecs(2)); f.asking = false; CHECK(f.stops == before + 1 && !all.busy() && all.text() == "1 closed"); };
        cams.clear(); connected("w0", false); QDateTime n = t.addSecs(200000); c.step(n); lost(v, n);
        v.con.state = 9; all.step(n.addSecs(9)); CHECK(v.stops == 2 && !all.busy() && all.text() == "1 closed"); all.step(n.addSecs(10)); CHECK(v.stops == 2);
        /* it was connected for a moment, and its downloads wait: it stays stopped */
        v.con.state = 10; connected("w0", true); job("w0", DL_QUEUED); c.step(n.addSecs(41)); all.step(n.addSecs(41)); CHECK(v.stops == 3); connected("w0", false); const int plays = v.plays; for (int s = 42; s < 4000; s += 60) { c.step(n.addSecs(s)); all.step(n.addSecs(s)); } CHECK(v.plays == plays); queue.clear();
        /* nothing is pressed while it is lost anyway, nor when it disconnects */
        n = n.addSecs(10000); lost(v, n); const int stops = v.stops; for (int state : { 1, 6, 8 }) { v.con.state = state; all.step(n.addSecs(3)); } CHECK(v.stops == stops); v.con.state = 7; all.step(n.addSecs(4)); CHECK(v.stops == stops + 1);
        /* until the user plays it, here or in the window with the recordings */
        n = n.addSecs(10000); lost(v, n); lost(w, n); all.touched(v.play); v.con.state = 10; all.step(n.addSecs(5)); CHECK(v.stops == stops + 2); { const int other = w.stops; w.con.state = 9; all.step(n.addSecs(5)); CHECK(w.stops == other + 1); }
        CHECK(c.open("w1", n.addSecs(6))); w.con.state = 10; const int stops_w = w.stops; all.step(n.addSecs(6)); CHECK(w.stops == stops_w && c.state("w1") == Connector::Opening); connected("w1", true); c.step(n.addSecs(7)); all.step(n.addSecs(8)); CHECK(w.stops == stops_w); connected("w1", false); c.step(n.addSecs(9));
        n = n.addSecs(10000); v.con.state = 2; lost(v, n); all.connectAll({ "w0" }, n.addSecs(3)); v.con.state = 10; all.step(n.addSecs(4)); all.step(n.addSecs(5)); CHECK(v.stops == stops + 3 && all.text() == "1 connected");
        /* a second stop, or one for others, does not end that; it is not counted with them */
        n = n.addSecs(10000); v.con.state = w.con.state = 2; lost(v, n); all.stopAll({ "w0" }, n.addSecs(3)); CHECK(all.text() == "No camera was connected"); all.stopAll({ "w1" }, n.addSecs(4)); v.con.state = 9; all.step(n.addSecs(5)); CHECK(v.stops == stops + 5 && all.text() == "No camera was connected");
        /* not for ever */
        n = n.addSecs(10000); lost(v, n); v.con.state = 10; all.step(n.addSecs(92)); CHECK(v.stops == stops + 6);
        n = n.addSecs(10000); v.con.state = 2; lost(v, n); for (int k = 0; k < 20; k++) { v.con.state = 10; all.step(n.addSecs(3 + k)); } CHECK(v.stops == stops + 7 + 6 && all.text() == "1 could not be stopped");
        /* the same for a camera that was opened for a download and given up: it does not stay open */
        FakeCell x("w2", "n", 2); cams.clear(); n = n.addSecs(10000); connected("w2", false); c.step(n); CHECK(c.open("w2", n)); x.con.state = 6; x.asking = true; c.step(n.addSecs(90)); CHECK(x.stops == 1 && c.state("w2") == Connector::Failed);
        x.asking = false; x.con.state = 6; c.step(n.addSecs(92)); CHECK(x.stops == 1); x.con.state = 9; c.step(n.addSecs(94)); CHECK(x.stops == 2); x.con.state = 10; connected("w2", true); c.step(n.addSecs(96)); c.step(n.addSecs(200)); CHECK(x.stops == 3); connected("w2", false); c.step(n.addSecs(202));
        n = n.addSecs(10000); CHECK(c.open("w2", n)); x.con.state = 6; x.asking = true; c.step(n.addSecs(90)); x.con.state = 9; c.touched(x.play, n.addSecs(91)); c.step(n.addSecs(92)); CHECK(x.stops == 4);       /* the user plays it */
        x.con.state = 2; n = n.addSecs(10000); c.step(n); CHECK(c.open("w2", n)); c.step(n.addSecs(90)); c.step(n.addSecs(180)); x.con.state = 9; c.step(n.addSecs(182)); CHECK(x.stops == 5);        /* not for ever either */
    }
    /* recording: a camera is connected first, and begins once as soon as its pictures come */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 10), w("p1", "n", 10), x("p2", "n", 2), y("p3", "n", 11), z("p4", "n", 10), u("p5", "n", 14);
        const QStringList ids = { "p0", "p1", "p2", "p3", "p4", "p5" }; const auto begins = [&] { return QList<int>{ v.begins, w.begins, x.begins, y.begins, z.begins, u.begins }; }; typedef QList<int> P;
        for (FakeCell *f : { &v, &w, &z }) f->show(); w.hide(); v.buffering->show(); w.buffering->show(); z.record->click();        /* the app never hides the frame in a cell that is not on the page */
        all.recordAll(ids, t); CHECK(begins() == P({ 0, 1, 0, 0, 1, 0 }) && v.refused == 0 && x.plays == 1 && all.busy() && all.text() == "Starting to record: 4 of 6");
        for (int state : { 1, 6, 7, 9 }) { x.con.state = state; all.step(t.addSecs(1)); } CHECK(x.begins == 0 && v.begins == 0 && v.refused == 0);
        v.buffering->hide(); all.step(t.addSecs(2)); CHECK(v.begins == 1 && all.text() == "Starting to record: 5 of 6");
        x.con.state = 10; all.step(t.addSecs(3)); CHECK(!all.busy() && begins() == P({ 1, 1, 1, 0, 1, 0 }) && all.text() == "4 recording, 1 offline, 1 not supported by the app" && AllCameras::recording(ids) == 4);
        all.step(t.addSecs(4)); all.recordAll(ids, t.addSecs(5)); CHECK(begins() == P({ 1, 1, 1, 0, 1, 0 }) && all.text() == "4 recording, 1 offline, 1 not supported by the app");      /* the app would count them twice */
        /* the end: only of the recordings, and only of these cameras */
        all.endAll({ "p0", "p2", "p3", "gone" }, t.addSecs(6)); CHECK(!all.busy() && v.ends == 1 && x.ends == 1 && y.ends == 0 && w.ends + z.ends == 0 && v.stops + x.stops == 0 && all.text() == "2 no longer recording" && AllCameras::recording(ids) == 2);
        all.endAll({ "p0", "p2", "gone" }, t.addSecs(7)); CHECK(v.ends == 1 && all.text() == "No camera was recording"); all.stopAll({ "p3" }, t.addSecs(8)); CHECK(all.text() == "No camera was connected");
        z.end->setEnabled(false); all.endAll({ "p4" }, t.addSecs(9)); CHECK(!all.busy() && z.ends == 0 && all.text() == "1 could not be stopped");
    }
    /* one that does not begin is given up after a minute, one that does not connect as before; those that play already leave the two places to others */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 10), w("p1", "n", 10), x("p2", "n", 2), y("p3", "n", 4), z("p4", "n", 2); for (FakeCell *f : { &v, &w }) f->show(); v.buffering->show(); w.record->setEnabled(false);
        all.recordAll({ "p0", "p1", "p2", "p3", "p4" }, t); CHECK(x.plays == 1 && y.plays == 1 && z.plays == 0 && all.text() == "Starting to record: 0 of 5");
        x.con.state = 4; y.con.state = 7; all.step(t.addSecs(1)); CHECK(z.plays == 1); y.con.state = z.con.state = 5; all.step(t.addSecs(2));
        all.step(t.addSecs(40)); w.record->setEnabled(true); all.step(t.addSecs(59)); CHECK(w.begins == 1 && all.busy()); all.step(t.addSecs(60)); CHECK(!all.busy() && v.begins + v.refused == 0 && x.begins + y.begins + z.begins == 0 && all.text() == "1 recording, 2 waiting for the PIN code, 1 did not connect, 1 did not start to record");
        /* the minute begins with the video, however long the connection took */
        FakeCell u("p6", "n", 2); u.show(); all.recordAll({ "p6" }, t); u.con.state = 7; all.step(t.addSecs(80)); u.con.state = 10; u.buffering->show(); all.step(t.addSecs(85)); all.step(t.addSecs(144)); CHECK(all.busy()); u.buffering->hide(); all.step(t.addSecs(145)); CHECK(u.begins == 1 && all.text() == "1 recording");
    }
    /* a wish before that includes the new one goes on; any other ends */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 2), w("p1", "n", 2), x("p2", "n", 7), y("p3", "n", 2);
        all.recordAll({ "p0", "p1" }, t); all.connectAll({ "p0" }, t.addSecs(1)); all.endAll({ "p1" }, t.addSecs(1)); v.con.state = w.con.state = 10; all.step(t.addSecs(2)); CHECK(v.begins == 1 && v.plays == 1 && w.begins == 0 && w.stops == 0 && all.text() == "1 recording");
        all.connectAll({ "p3" }, t.addSecs(3)); all.recordAll({ "p3" }, t.addSecs(4)); y.con.state = 10; all.step(t.addSecs(5)); CHECK(y.begins == 1 && y.plays == 1);
        x.show(); x.hide(); x.con.state = 6; all.stopAll({ "p2" }, t.addSecs(6)); all.endAll({ "p2" }, t.addSecs(7)); x.con.state = 7; all.step(t.addSecs(8)); CHECK(x.stops == 1); x.con.state = 2; all.step(t.addSecs(9)); CHECK(!all.busy() && all.text() == "1 closed");
        y.setRecording(false); all.recordAll({ "p2" }, t.addSecs(10)); all.stopAll({ "p2" }, t.addSecs(11)); x.con.state = 7; all.step(t.addSecs(12)); x.con.state = 10; all.step(t.addSecs(13)); CHECK(x.begins == 0 && x.stops >= 2);
        /* what was stopped stays stopped when recordings are ended, but not when it shall record */
        x.con.state = 2; all.step(t.addSecs(14)); all.endAll({ "p2" }, t.addSecs(15)); int stops = x.stops; x.con.state = 9; all.step(t.addSecs(16)); CHECK(x.stops == stops + 1); x.con.state = 2; all.recordAll({ "p2" }, t.addSecs(17)); x.con.state = 10; all.step(t.addSecs(18)); all.step(t.addSecs(19)); CHECK(x.begins == 1 && x.stops == stops + 1);
        /* a recording that is stopped with everything ends first */
        all.stopAll({ "p2" }, t.addSecs(20)); CHECK(x.ends == 1 && x.stops == stops + 1); all.step(t.addSecs(21)); CHECK(x.stops == stops + 2);
    }
    /* one that the app has paused: "Continue", for one camera after the other, then Play if the app does not play it by itself */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 13), w("p1", "n", 13), x("p2", "n", 13), y("p3", "n", 2); const auto events = [&] { QCoreApplication::sendPostedEvents(&all); };
        all.recordAll({ "p0", "p1", "p2", "p3" }, t); CHECK(v.resumes == 0 && y.plays == 1 && w.plays + x.plays == 0); w.after = 6;
        v.waits = [&] { all.step(t.addSecs(1)); all.step(t.addSecs(2)); events(); CHECK(w.resumes == 0 && v.resumes == 1 && all.busy()); y.con.state = 10; all.step(t.addSecs(3)); };       /* the timer goes on while the app waits */
        events(); CHECK(v.resumes == 1 && w.resumes == 0 && v.plays == 0 && y.begins == 1); all.step(t.addSecs(4)); CHECK(v.plays == 1 && w.resumes + x.resumes == 0); events(); all.step(t.addSecs(5)); events(); CHECK(w.resumes == 1 && x.resumes == 0);        /* two at a time here, too */
        v.con.state = 10; x.after = 13;
        for (int s = 7; s < 12; s++) { all.step(t.addSecs(s)); events(); } CHECK(v.begins == 1 && w.resumes == 1 && x.resumes == 1 && w.plays == 0); w.con.state = 10; all.step(t.addSecs(13)); CHECK(w.begins == 1 && all.busy());
        all.step(t.addSecs(40)); events(); CHECK(!all.busy() && x.resumes == 1 && x.plays == 0 && all.text() == "3 recording, 1 paused by the app");
        /* paused again later, also during a recording: only a new command goes on */
        v.con.state = 13; w.con.state = 13; w.setRecording(true); for (int s = 41; s < 60; s++) { all.step(t.addSecs(s)); events(); } CHECK(v.resumes == 1 && w.resumes == 1); w.setRecording(false);
    }
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 13), w("p1", "n", 13); const auto events = [&] { QCoreApplication::sendPostedEvents(&all); };
        /* the time for it: 20 s, with one of the two places */
        v.after = 13; all.connectAll({ "p0" }, t); events(); all.step(t.addSecs(19)); CHECK(all.busy()); all.step(t.addSecs(20)); CHECK(!all.busy() && v.resumes == 1 && all.text() == "1 paused by the app");
        /* the command for recordings, given meanwhile, does not send it a second time */
        v.after = 13; all.connectAll({ "p0" }, t.addSecs(30)); events(); all.recordAll({ "p0" }, t.addSecs(31)); events(); CHECK(v.resumes == 2); v.con.state = 10; all.step(t.addSecs(32)); CHECK(v.begins == 1); v.setRecording(false);
        { FakeCell x("p2", "n", 13), y("p3", "n", 2), z("p4", "n", 2); x.after = 13; all.connectAll({ "p2", "p3", "p4" }, t.addSecs(33)); events(); all.step(t.addSecs(34)); CHECK(x.resumes == 1 && y.plays == 1 && z.plays == 0); all.step(t.addSecs(53)); CHECK(z.plays == 1); y.con.state = z.con.state = 10; all.step(t.addSecs(54)); CHECK(!all.busy()); }
        /* but one after it does, although another camera still connects */
        { FakeCell x("p2", "n", 13), y("p3", "n", 7); all.connectAll({ "p2", "p3" }, t.addSecs(33)); events(); x.con.state = 10; all.step(t.addSecs(34)); CHECK(all.busy()); x.con.state = 13; all.connectAll({ "p2" }, t.addSecs(35)); events(); CHECK(x.resumes == 2); x.con.state = y.con.state = 10; all.step(t.addSecs(36)); CHECK(all.text() == "2 connected"); }
        /* closed while the app waits: the camera does not stay on, whatever is gone from the list meanwhile */
        w.after = 6; w.waits = [&] { all.stopAll({ "p0", "p1" }, t.addSecs(41)); }; w.con.state = 13; v.con.state = 2; all.connectAll({ "p1" }, t.addSecs(40)); events(); CHECK(w.resumes == 1 && !all.busy()); w.con.state = 7; all.step(t.addSecs(42)); CHECK(w.stops == 1);
        /* the camera goes away before it is pressed */
        FakeCell *gone = new FakeCell("p9", "n", 13); all.connectAll({ "p9" }, t.addSecs(200)); delete gone; events(); all.step(t.addSecs(201)); CHECK(!all.busy() && all.text() == "1 did not connect");
        v.con.state = 13; all.connectAll({ "p0" }, t.addSecs(300)); events(); CHECK(v.resumes == 3);
    }
    /* a wish that is done already does not go on: what it brought can be over */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 10), w("p1", "n", 2);
        all.recordAll({ "p0", "p1" }, t); CHECK(v.begins == 1 && all.busy()); v.end->click(); all.connectAll({ "p0" }, t.addSecs(1)); w.con.state = 10; all.step(t.addSecs(2)); CHECK(v.begins == 1 && w.begins == 1 && all.text() == "1 connected, 1 recording");
    }
    /* a camera that was opened for a download and then records is not closed after it, neither during the recording nor later, whoever began it */
    {
        AllCameras all(&c, nullptr); FakeCell v("q0", "n", 2), w("q1", "n", 2); const QDateTime n = t.addSecs(60000);
        cams.clear(); connected("q0", false); connected("q1", false); c.step(n); CHECK(c.open("q0", n) && c.open("q1", n)); v.con.state = w.con.state = 10; connected("q0", true); connected("q1", true); c.step(n.addSecs(1));
        all.recordAll({ "q0" }, n.addSecs(2)); c.touched(w.record, n.addSecs(2)); w.record->click(); CHECK(v.begins == 1 && w.begins == 1); c.step(n.addSecs(200)); CHECK(v.ends + w.ends + v.stops + w.stops == 0);
        all.endAll({ "q0", "q1" }, n.addSecs(201)); CHECK(v.ends == 1 && w.ends == 1); c.step(n.addSecs(400)); c.step(n.addSecs(900)); CHECK(v.stops + w.stops == 0);
        /* nor after a recording that was shorter than the time a camera stays open after a download */
        FakeCell x("q2", "n", 2); const QDateTime m = n.addSecs(20000); connected("q2", false); c.step(m); CHECK(c.open("q2", m)); x.con.state = 10; connected("q2", true); c.step(m.addSecs(1));
        all.recordAll({ "q2" }, m.addSecs(2)); all.endAll({ "q2" }, m.addSecs(20)); CHECK(x.begins == 1 && x.ends == 1); c.step(m.addSecs(400)); CHECK(x.stops == 0);
    }
    /* the last wish counts, and what runs for other cameras goes on */
    {
        AllCameras all(&c, nullptr); FakeCell v("p0", "n", 2), w("p1", "n", 2), x("p2", "n", 2), y("p3", "n", 2);
        all.connectAll({ "p0", "p1", "p2", "p3" }, t); v.con.state = 7; all.stopAll({ "p0", "p2" }, t.addSecs(1)); CHECK(v.stops == 1 && x.stops == 0 && w.stops == 0 && y.plays == 1);
        w.con.state = y.con.state = 10; all.step(t.addSecs(2)); CHECK(!all.busy() && x.plays == 0 && all.text() == "2 connected, 1 closed");
        all.connectAll({ "p1" }, t.addSecs(3)); CHECK(all.text() == "1 connected");           /* a new count */
    }
    /* a camera that is opened for a download belongs to the user from then on, also if it is not its turn yet */
    {
        AllCameras all(&c, nullptr); FakeCell v("r0", "n", 2), w("r1", "n", 2), x("r2", "n", 2);
        cams.clear(); connected("r2", false); job("r2", DL_QUEUED); c.step(t); CHECK(x.plays == 1);
        all.connectAll({ "r0", "r1", "r2" }, t.addSecs(1)); CHECK(x.plays == 1); x.con.state = 10; connected("r2", true); c.step(t.addSecs(2)); all.step(t.addSecs(2));
        queue.clear(); c.step(t.addSecs(100)); c.step(t.addSecs(900)); CHECK(x.stops == 0);
        /* the queue does not open it a second time meanwhile */
        connected("r2", false); x.con.state = 2; const QDateTime n = t.addSecs(9000); c.step(n); job("r2", DL_QUEUED); all.connectAll({ "r2" }, n); x.con.state = 2; const int plays = x.plays; c.step(n.addSecs(1)); CHECK(x.plays == plays); queue.clear();
    }
    /* the same for one that plays already, and for one that takes too long for the download: the app goes on trying */
    {
        AllCameras all(&c, nullptr); FakeCell v("r5", "n", 2), w("r6", "n", 2); const QDateTime n = t.addSecs(40000);
        cams.clear(); c.step(n); CHECK(c.open("r5", n) && c.open("r6", n)); v.con.state = 10; connected("r5", true); c.step(n.addSecs(1));
        all.connectAll({ "r5", "r6" }, n.addSecs(2)); CHECK(all.text() == "Connecting: 1 of 2"); connected("r6", false); c.step(n.addSecs(91)); CHECK(v.stops == 0 && w.stops == 0);
    }
    /* what was stopped is not opened again for the queue, but it is when the user wants something from it */
    {
        AllCameras all(&c, nullptr); FakeCell v("s0", "n", 10), w("s1", "n", 11); v.slow = true; v.show(); v.hide(); const QDateTime n = t.addDays(1);
        cams.clear(); connected("s0", true); connected("s1", false);
        const auto jobs = [&] { dl_job a = {}, b = {}; a.id = 1; b.id = 2; strcpy(a.did, "s0"); strcpy(b.did, "s1"); queue = { a, b }; }; jobs(); c.step(n);
        all.stopAll({ "s0", "s1" }, n.addSecs(1)); CHECK(v.stops == 1);
        for (int s = 2; s < 16; s++) { all.step(n.addSecs(s)); c.step(n.addSecs(s)); } CHECK(all.busy());       /* that took long */
        v.con.state = 2; all.step(n.addSecs(16)); CHECK(!all.busy()); c.step(n.addSecs(17)); connected("s0", false); c.step(n.addSecs(19));       /* the cell knows of the end first */
        for (int s = 20; s < 20000; s += 60) c.step(n.addSecs(s)); CHECK(v.plays == 0);
        w.con.state = 2; c.step(n.addSecs(20100)); CHECK(w.plays == 1);          /* it was offline, not stopped: its downloads go on */
        CHECK(c.open("s0", n.addSecs(20101)) && v.plays == 1);
        /* stopped while it connects for the queue: given up without a complaint */
        v.con.state = 7; all.stopAll({ "s0" }, n.addSecs(20102)); v.con.state = 2; all.step(n.addSecs(20103)); CHECK(c.state("s0") == Connector::Idle && v.stops == 2);
        for (int s = 20110; s < 30000; s += 60) c.step(n.addSecs(s)); CHECK(v.plays == 1 && !c.blocked().contains("s0"));
        /* connected again by the user: lost connections are taken up again as before */
        all.connectAll({ "s0" }, n.addSecs(30000)); v.con.state = 10; connected("s0", true); all.step(n.addSecs(30002)); c.step(n.addSecs(30002));
        connected("s0", false); v.con.state = 2; const int plays = v.plays; c.step(n.addSecs(30400)); CHECK(v.plays == plays + 1); queue.clear();
        /* the connection can also end before the cell knows of it */
        { FakeCell y("s3", "n", 10); y.slow = true; y.show(); y.hide(); const QDateTime m = n.addSecs(50000); cams.clear(); connected("s3", true); job("s3", DL_QUEUED); c.step(m); all.stopAll({ "s3" }, m); connected("s3", false); c.step(m.addSecs(1)); CHECK(y.con.state == 8 && c.state("s3") == Connector::Idle); queue.clear(); }
        /* a former failure is not shown any longer once the user has it connected again */
        FakeCell x("s2", "n", 11); CHECK(!c.open("s2", n) && c.reason("s2") == Connector::Offline); x.con.state = 2; all.connectAll({ "s2" }, n); CHECK(c.state("s2") == Connector::Idle && c.reason("s2") == Connector::NoReason);
    }
}

/* Which cameras are closed again, and when Play is pressed. */
static void opening()
{
    typedef Connector C; const QDateTime t(QDate(2026, 12, 6), QTime(12, 0)); cams.clear(); queue.clear(); full = 0;
    Library l; l.setAuto(AutoOff, QTime(3, 0), false); l.setAutoOpen(false); C c(&l, nullptr);
    /* the user has it opened: it stays, also after downloads */
    { FakeCell v("o1", "n", 2); connected("o1", false); c.step(t); CHECK(c.open("o1", t, true) && v.plays == 1); v.con.state = 10; connected("o1", true); c.step(t.addSecs(5)); job("o1", DL_ACTIVE); c.step(t.addSecs(100)); queue.clear(); c.step(t.addSecs(200)); c.step(t.addSecs(2000)); CHECK(v.stops == 0);
      /* stopped, and opened for a download later: closed again */
      connected("o1", false); v.con.state = 2; c.step(t.addSecs(2100)); CHECK(c.open("o1", t.addSecs(3000)) && v.plays == 2); connected("o1", true); v.con.state = 10; c.step(t.addSecs(3005)); c.step(t.addSecs(3065)); CHECK(v.stops == 1); connected("o1", false); }
    /* the same when it is on its way for a download already, and the other way round */
    { FakeCell v("o2", "n", 2), w("o3", "n", 2); connected("o2", false); connected("o3", false); CHECK(c.open("o2", t) && c.open("o2", t.addSecs(1), true) && c.open("o3", t, true) && c.open("o3", t.addSecs(1)) && v.plays == 1 && w.plays == 1);
      v.con.state = w.con.state = 10; connected("o2", true); connected("o3", true); c.step(t.addSecs(5)); c.step(t.addSecs(900)); CHECK(v.stops + w.stops == 0); connected("o2", false); connected("o3", false);
      /* it does not connect in time: the app goes on trying */
      v.con.state = 2; c.step(t.addSecs(1000)); CHECK(c.open("o2", t.addSecs(1000), true)); v.con.state = 7; c.step(t.addSecs(1090)); c.step(t.addSecs(1092)); CHECK(c.state("o2") == C::Failed && v.stops == 0); }
    /* the app does not take a Play while it reads the properties or disconnects: pressed as soon as it does, once */
    for (int early : { 1, 8 }) for (bool stay : { false, true }) { const QByteArray id = "o4" + QByteArray::number(early * 2 + stay); FakeCell v(id, "n", early); connected(id, false); CHECK(c.open(id, t, stay) && v.plays == 0 && c.state(id) == C::Opening); c.step(t.addSecs(2)); CHECK(v.plays == 0);
      v.con.state = 2; c.step(t.addSecs(80)); CHECK(v.plays == 1); v.con.state = 2; c.step(t.addSecs(82)); CHECK(v.plays == 1); c.step(t.addSecs(169)); CHECK(c.state(id) == C::Opening);        /* the time for it begins then */
      v.con.state = 10; connected(id, true); c.step(t.addSecs(169)); c.step(t.addSecs(400)); CHECK(v.stops == !stay); connected(id, false); }
    /* what comes of that is another thing: asleep, played by the user meanwhile, or nothing at all */
    { FakeCell v("o5", "n", 1), w("o6", "n", 1), x("o7", "n", 1); for (const char *id : { "o5", "o6", "o7" }) { connected(id, false); CHECK(c.open(id, t)); } v.con.state = 3; w.con.state = 7; c.step(t.addSecs(2)); CHECK(c.state("o5") == C::Failed && c.reason("o5") == C::Asleep && c.state("o6") == C::Opening && w.plays == 0);
      w.con.state = 10; connected("o6", true); c.step(t.addSecs(4)); c.step(t.addSecs(300)); CHECK(w.stops == 0 && c.state("o7") == C::Failed && x.plays == 0 && x.stops == 0); connected("o6", false); }
    /* its video is there, but not the list: more time */
    { FakeCell v("o8", "n", 2); connected("o8", false); CHECK(c.open("o8", t)); v.con.state = 10; c.step(t.addSecs(90)); c.step(t.addSecs(179)); CHECK(c.state("o8") == C::Opening && v.stops == 0); c.step(t.addSecs(180)); CHECK(c.state("o8") == C::Failed && v.stops == 1); }
    /* the window is told when a cell changes, and only then */
    { FakeCell v("o9", "n", 2); v.show(); connected("o9", true); c.step(t.addSecs(9000)); int was = c.version(); c.step(t.addSecs(9002)); CHECK(c.version() == was); v.con.state = 10; c.step(t.addSecs(9004)); CHECK(c.version() != was); was = c.version(); c.step(t.addSecs(9006)); CHECK(c.version() == was); }
    cams.clear();
}

/* A request was not answered: the camera gets a new connection, if something waits for it. */
static void renewing()
{
    typedef Connector C; const QDateTime t(QDate(2026, 12, 8), QTime(12, 0)); cams.clear(); queue.clear(); full = 0;
    Library l; l.setAuto(AutoOff, QTime(3, 0), false); l.setAutoOpen(false); C c(&l, nullptr);
    /* the whole way: Stop Play once, then Play once, as soon as the app takes it */
    const auto through = [&](FakeCell &f, const char *id, const QDateTime &n) {
        const int stops = f.stops, plays = f.plays; f.slow = true; connected(id, true, true); job(id, DL_QUEUED); c.step(n); CHECK(f.stops == stops + 1 && f.plays == plays && c.state(id) == C::Opening && f.con.state == 8);
        c.step(n.addSecs(2)); CHECK(f.stops == stops + 1 && f.plays == plays && c.state(id) == C::Opening); connected(id, false); c.step(n.addSecs(4)); CHECK(f.plays == plays);
        f.con.state = 2; c.step(n.addSecs(6)); CHECK(f.plays == plays + 1); f.con.state = 7; c.step(n.addSecs(8)); f.con.state = 10; c.step(n.addSecs(10)); CHECK(c.state(id) == C::Opening);
        connected(id, true); c.step(n.addSecs(12)); CHECK(f.stops == stops + 1 && f.plays == plays + 1 && c.state(id) == C::Idle && c.blocked().isEmpty());
    };
    /* played in the main window, or with "Connect": it stays open afterwards, whatever is downloaded */
    { FakeCell v("n1", "n", 10), w("n2", "n", 2); v.show(); connected("n1", true); c.step(t); through(v, "n1", t.addSecs(100)); queue.clear(); for (int s = 120; s < 2000; s += 60) c.step(t.addSecs(s)); CHECK(v.stops == 1);
      connected("n1", false); connected("n2", false); CHECK(c.open("n2", t, true)); w.con.state = 10; connected("n2", true); c.step(t.addSecs(2)); through(w, "n2", t.addSecs(100)); queue.clear(); for (int s = 120; s < 2000; s += 60) c.step(t.addSecs(s)); CHECK(w.stops == 1); cams.clear(); }
    /* opened for a download: closed a minute after the last one, as before */
    { FakeCell v("n3", "n", 2); connected("n3", false); job("n3", DL_QUEUED); c.step(t); CHECK(v.plays == 1); v.con.state = 10; connected("n3", true); c.step(t.addSecs(5)); through(v, "n3", t.addSecs(100)); c.step(t.addSecs(300)); CHECK(v.stops == 1);
      queue.clear(); c.step(t.addSecs(359)); CHECK(v.stops == 1); c.step(t.addSecs(360)); CHECK(v.stops == 2); cams.clear(); }
    /* once in half an hour for each camera; the wait does not close it */
    { FakeCell v("n4", "n", 10), w("n5", "n", 10); v.show(); w.show(); connected("n4", true); connected("n5", true); c.step(t); through(v, "n4", t.addSecs(100)); connected("n4", true, true); bool idle = true; for (int s = 114; s < 1900; s += 2) { c.step(t.addSecs(s)); idle = idle && c.state("n4") == C::Idle; } CHECK(v.stops == 1 && idle);
      through(w, "n5", t.addSecs(1000)); job("n4", DL_QUEUED); v.con.state = 10; c.step(t.addSecs(1900)); CHECK(v.stops == 2); cams.clear(); queue.clear(); }
    /* the app does not stop it: given up for now, and the camera is as connected as before */
    { FakeCell v("nc", "n", 10); v.show(); connected("nc", true); c.step(t); connected("nc", true, true); job("nc", DL_QUEUED); c.step(t.addSecs(20)); CHECK(v.stops == 1); v.con.state = 10; for (int s = 22; s < 230; s += 2) c.step(t.addSecs(s)); CHECK(c.state("nc") == C::Idle && v.stops == 1 && v.plays == 0); c.step(t.addSecs(1820)); CHECK(v.stops == 2); cams.clear(); queue.clear(); }
    /* not while nothing waits for it, or nothing can be saved */
    { FakeCell v("n6", "n", 10); v.show(); connected("n6", true, true); c.step(t); job("n6", DL_DONE); c.step(t.addSecs(2)); job("n6", DL_QUEUED); full = 1; c.step(t.addSecs(4)); CHECK(v.stops == 0); full = 0; c.step(t.addSecs(6)); CHECK(v.stops == 1); cams.clear(); queue.clear(); }
    /* nor during a recording, right after a click of the user, or in another state */
    { FakeCell v("n7", "n", 10); v.show(); connected("n7", true, true); job("n7", DL_QUEUED); v.setRecording(true); c.step(t); v.stop->setEnabled(true); c.step(t.addSecs(600)); CHECK(v.stops + v.ends == 0); v.setRecording(false); c.touched(v.end, t.addSecs(601)); c.step(t.addSecs(602)); c.step(t.addSecs(611)); CHECK(v.stops == 0);
      v.con.state = 13; c.step(t.addSecs(620)); CHECK(v.stops == 0); v.con.state = 10; c.step(t.addSecs(622)); CHECK(v.stops == 1); cams.clear(); queue.clear(); }
    /* it does not come back at once: the camera of the user is opened again later, also if nothing waits any more */
    { FakeCell v("n8", "n", 10); v.show(); connected("n8", true); c.step(t); connected("n8", true, true); job("n8", DL_QUEUED); c.step(t.addSecs(20)); connected("n8", false); v.con.state = 2; c.step(t.addSecs(22)); CHECK(v.plays == 1); queue.clear();
      v.con.state = 4; c.step(t.addSecs(112)); CHECK(c.state("n8") == C::Failed && v.plays == 1 && v.stops == 1); c.step(t.addSecs(319)); CHECK(v.plays == 1); c.step(t.addSecs(320)); CHECK(v.plays == 2);
      v.con.state = 11; c.step(t.addSecs(410)); c.step(t.addSecs(620)); CHECK(c.reason("n8") == C::Offline); v.con.state = 2; c.step(t.addSecs(739)); CHECK(v.plays == 2); c.step(t.addSecs(740)); CHECK(v.plays == 3);
      v.con.state = 10; connected("n8", true); c.step(t.addSecs(750)); c.step(t.addSecs(5000)); CHECK(v.stops == 1); connected("n8", false); v.con.state = 2; c.step(t.addSecs(5002)); c.step(t.addSecs(9000)); CHECK(v.plays == 3); cams.clear(); }
    /* but not if the user does something else with it, or if it was only opened for a download */
    for (int how = 0; how < 3; how++) { const QByteArray id = "n9" + QByteArray::number(how); FakeCell v(id, "n", how == 2 ? 2 : 10); v.show(); connected(id, how != 2); c.step(t); if (how == 2) { CHECK(c.open(id, t)); v.con.state = 10; connected(id, true); c.step(t.addSecs(2)); }
      v.plays = 0; connected(id, true, true); job(id, DL_QUEUED); c.step(t.addSecs(20)); CHECK(v.stops == 1); connected(id, false); v.con.state = 2; if (how == 0) c.stopped(id, t.addSecs(21)); c.step(t.addSecs(22)); CHECK(v.plays == (how ? 1 : 0)); queue.clear();
      v.con.state = 4; if (how == 1) c.touched(v.play, t.addSecs(30)); c.step(t.addSecs(130)); for (int s = 140; s < 9000; s += 60) c.step(t.addSecs(s)); CHECK(v.plays == (how ? 1 : 0)); cams.clear(); }
    /* "Close all cameras" meanwhile: it stays closed, although downloads wait */
    { AllCameras all(&c, nullptr); FakeCell v("na", "n", 10); v.show(); v.slow = true; connected("na", true); c.step(t); connected("na", true, true); job("na", DL_QUEUED); c.step(t.addSecs(20)); CHECK(v.con.state == 8); all.stopAll({ "na" }, t.addSecs(21)); v.con.state = 2; connected("na", false); c.step(t.addSecs(22)); all.step(t.addSecs(22));
      for (int s = 24; s < 9000; s += 60) { c.step(t.addSecs(s)); all.step(t.addSecs(s)); } CHECK(v.plays == 0 && !all.busy()); }
    /* "Open all cameras" meanwhile: played once, by whoever comes first */
    { AllCameras all(&c, nullptr); FakeCell v("nb", "n", 10); v.show(); v.slow = true; cams.clear(); connected("nb", true); c.step(t); connected("nb", true, true); job("nb", DL_QUEUED); c.step(t.addSecs(20)); all.connectAll({ "nb" }, t.addSecs(21)); v.con.state = 2; connected("nb", false); all.step(t.addSecs(22)); c.step(t.addSecs(22)); CHECK(v.plays == 1); v.con.state = 10; connected("nb", true); all.step(t.addSecs(24)); c.step(t.addSecs(24)); CHECK(!all.busy() && all.text() == "1 connected" && v.plays == 1 && v.stops == 1); }
    cams.clear(); queue.clear();
}

/* 10-minute interval, 25-second empty check, nextCheck() and checkNow(). */
static void checking()
{
    typedef Connector C; const QDateTime t(QDate(2026, 12, 10), QTime(12, 0)); cams.clear(); queue.clear(); full = 0;
    Library l; l.setAuto(AutoAlways, QTime(3, 0), false); l.setAutoOpen(false); C c(&l, nullptr);
    FakeCell v("c1", "CheckOne", 2), w("c2", "CheckTwo", 11); v.show(); v.hide(); w.show(); w.hide();
    connected("c1", false); connected("c2", false); c.step(t);
    /* nothing scheduled while autoOpen is off */
    CHECK(!c.nextCheck("c1", t).isValid() && !c.nextCheck("gone", t).isValid());

    /* empty check: closes at 25 s (not 24 s), and next check is 10 min after closing */
    CHECK(c.open("c1", t) && v.plays == 1 && !c.nextCheck("c1", t).isValid());
    v.con.state = 10; connected("c1", true); c.step(t.addSecs(2));
    CHECK(!c.nextCheck("c1", t.addSecs(3)).isValid());
    c.step(t.addSecs(26)); CHECK(v.stops == 0);
    c.step(t.addSecs(27)); CHECK(v.stops == 1);
    connected("c1", false); v.con.state = 2; c.step(t.addSecs(29));
    l.setAutoOpen(true);
    CHECK(c.nextCheck("c1", t.addSecs(30)) == t.addSecs(27 + 600));
    /* does not open before 10 min, opens right at 10 min */
    c.step(t.addSecs(27 + 599)); CHECK(v.plays == 1);
    c.step(t.addSecs(27 + 600)); CHECK(v.plays == 2 && c.state("c1") == C::Opening && !c.nextCheck("c1", t.addSecs(27 + 600)).isValid());

    /* a download that is already queued at the moment the camera connects keeps it open 60 s even if it ends before the next step */
    job("c1", DL_ACTIVE); v.con.state = 10; connected("c1", true);
    const QDateTime t2 = t.addSecs(27 + 602);
    c.step(t2); queue.clear();
    c.step(t2.addSecs(25)); CHECK(v.stops == 1);
    c.step(t2.addSecs(59)); CHECK(v.stops == 1);
    c.step(t2.addSecs(60)); CHECK(v.stops == 2);
    connected("c1", false); v.con.state = 2; c.step(t2.addSecs(62));

    /* a long download (> 10 min) does not immediately re-open after closing; and a later empty check resets worked -> 25 s again */
    const QDateTime t3 = t2.addSecs(700);
    c.step(t3); CHECK(v.plays == 3);
    v.con.state = 10; connected("c1", true); job("c1", DL_ACTIVE); c.step(t3.addSecs(2));
    c.step(t3.addSecs(900)); CHECK(v.stops == 2);               /* 15 min download */
    queue.clear(); c.step(t3.addSecs(959)); CHECK(v.stops == 2);
    c.step(t3.addSecs(960)); CHECK(v.stops == 3);               /* tried updated to t3+960 */
    connected("c1", false); v.con.state = 2; c.step(t3.addSecs(962)); CHECK(v.plays == 3 && c.nextCheck("c1", t3.addSecs(962)) == t3.addSecs(960 + 600));
    /* checkNow() opens immediately without waiting 10 min, and because nothing downloads this time, closes at 25 s (worked was reset) */
    CHECK(c.checkNow("c1", t3.addSecs(970)) && v.plays == 4);
    v.con.state = 10; connected("c1", true); c.step(t3.addSecs(972));
    c.step(t3.addSecs(972 + 24)); CHECK(v.stops == 3);
    c.step(t3.addSecs(972 + 25)); CHECK(v.stops == 4);
    connected("c1", false); v.con.state = 2; c.step(t3.addSecs(972 + 27));

    /* nextCheck() states: playing/connecting/connected/waiting-to-press -> invalid; offline -> 2 min; stopped -> 10 min; excluded -> invalid */
    v.con.state = 10; CHECK(!c.nextCheck("c1", t3.addSecs(1000)).isValid());
    for (int st : { 6, 7, 9 }) { v.con.state = st; CHECK(!c.nextCheck("c1", t3.addSecs(1000)).isValid()); }
    v.con.state = 2; connected("c1", true); CHECK(!c.nextCheck("c1", t3.addSecs(1000)).isValid()); connected("c1", false);
    CHECK(c.nextCheck("c1", t3.addSecs(1000)) == t3.addSecs(972 + 25 + 600));
    l.setAutoCamera("c1", false); CHECK(!c.nextCheck("c1", t3.addSecs(1000)).isValid());
    l.setAutoCamera("c1", true);
    /* opening while cell is reading properties (state 1, not yet pressed): nextCheck is invalid */
    { FakeCell r("c4", "ReadCam", 1); r.show(); r.hide(); connected("c4", false); CHECK(c.open("c4", t3.addSecs(1000)) && c.state("c4") == C::Opening && !c.nextCheck("c4", t3.addSecs(1001)).isValid()); }
    /* offline camera: 2-minute pause */
    const QDateTime t4 = t3.addSecs(2000);
    c.step(t4); CHECK(c.reason("c2") == C::Offline && c.nextCheck("c2", t4.addSecs(1)) == t4.addSecs(120));
    w.con.state = 2; CHECK(c.checkNow("c2", t4.addSecs(10)) && w.plays == 1);
    /* stopped by user: 10 min pause, checkNow clears left */
    w.con.state = 10; connected("c2", true); c.step(t4.addSecs(12));
    c.stopped("c2", t4.addSecs(20)); connected("c2", false); w.con.state = 2; c.step(t4.addSecs(22));
    CHECK(c.nextCheck("c2", t4.addSecs(25)) == t4.addSecs(22 + 600));
    CHECK(c.checkNow("c2", t4.addSecs(30)) && w.plays == 2);
    w.con.state = 10; connected("c2", true); c.step(t4.addSecs(32));
    c.step(t4.addSecs(32 + 25)); CHECK(w.stops == 1);
    connected("c2", false); w.con.state = 2; c.step(t4.addSecs(60));

    /* checkNow() on an owed user camera keeps stay = true (does not close after 25 s) */
    l.setAuto(AutoOff, QTime(3, 0), false); l.setAutoOpen(false);
    FakeCell u("c3", "OwedCam", 10); u.show(); u.hide(); connected("c3", true); c.step(t4.addSecs(100));
    connected("c3", true, true); job("c3", DL_QUEUED); c.step(t4.addSecs(120));          /* renew: owed = true */
    connected("c3", false); u.con.state = 2; c.step(t4.addSecs(122)); CHECK(u.plays == 1); queue.clear();
    u.con.state = 4; c.step(t4.addSecs(212)); CHECK(c.state("c3") == C::Failed);
    CHECK(c.nextCheck("c3", t4.addSecs(220)) == t4.addSecs(120 + 300));                 /* QUEUE_SECONDS = 5 min for owed */
    CHECK(c.checkNow("c3", t4.addSecs(230)) && u.plays == 2);
    u.con.state = 10; connected("c3", true); c.step(t4.addSecs(232));
    c.step(t4.addSecs(232 + 120)); CHECK(u.stops == 1);                                 /* stayed open, only the initial renew stop */

    /* AutoDaily: nextCheck() only once the set time has passed and until today's check has run */
    const QDateTime day(QDate(2026, 12, 11), QTime(2, 50));
    l.setAuto(AutoDaily, QTime(3, 0), false); l.setAutoOpen(true);
    CHECK(!c.nextCheck("c1", day).isValid());
    CHECK(c.nextCheck("c1", day.addSecs(600)).isValid());                               /* 03:00: due */
    v.con.state = 10; connected("c1", true); cams[0].listed = 1; l.autoStep(day.addSecs(605));
    connected("c1", false); v.con.state = 2; c.step(day.addSecs(610));
    CHECK(!c.nextCheck("c1", day.addSecs(615)).isValid());                              /* already done today */
    CHECK(c.nextCheck("c1", day.addDays(1).addSecs(600)).isValid());                    /* due again tomorrow */

    /* full disk: queued downloads do not schedule a check while paused, matching step() */
    l.setAuto(AutoOff, QTime(3, 0), false); l.setAutoOpen(false);
    const int plays = v.plays;
    job("c1", DL_QUEUED); l.refreshJobs();
    CHECK(c.nextCheck("c1", day.addSecs(700)).isValid());
    full = 1; c.step(day.addSecs(702));
    CHECK(!c.nextCheck("c1", day.addSecs(705)).isValid() && v.plays == plays);
    full = 0; c.step(day.addSecs(706));
    CHECK(c.state("c1") == C::Opening && v.plays == plays + 1);
    cams.clear(); queue.clear();
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QString::fromLocal8Bit(argv[1]) + "/config");
    QApplication app(argc, argv);
    const QDateTime t(QDate(2026, 12, 5), QTime(12, 0));
    typedef Connector C;
    Library l; C c(&l, nullptr);
    CHECK(offsetof(FakeCell, content) == 0x24 && offsetof(FakeCell, camera) == 0x28 && offsetof(FakeCamera, name) == 0x38 && offsetof(FakeContent, state) == 0x2C);

    /* cameras that never played are known, by name; a hidden cell is filled for the opening and hidden again */
    FakeCell b("2", "Beta", 2), a("1", "Alpha", 2);
    c.step(t);
    CHECK(l.cameras().size() == 2 && !strcmp(l.cameras()[0].did, "1") && !wcscmp(l.cameras()[0].name, L"Alpha") && !strcmp(l.cameras()[1].model, "some.model"));
    CHECK(a.shows == 0 && a.plays == 0);
    CHECK(c.open("1", t) && a.plays == 1 && b.plays == 0 && a.shows == 1 && a.hides == 1 && c.state("1") == C::Opening);
    CHECK(c.open("1", t.addSecs(5)) && a.plays == 1);           /* a second click changes nothing */

    /* connected: closed a minute after the last download, not before */
    connected("1", true); c.step(t.addSecs(6)); CHECK(c.state("1") == C::Idle);
    c.step(t.addSecs(30)); CHECK(a.stops == 0);
    job("1", DL_ACTIVE); c.step(t.addSecs(300)); CHECK(a.stops == 0);
    job("1", DL_DONE); c.step(t.addSecs(359)); CHECK(a.stops == 0);
    c.step(t.addSecs(360)); CHECK(a.stops == 1);
    c.step(t.addSecs(500)); CHECK(a.stops == 1);
    connected("1", false);

    /* a camera that the user touched, or started, stays open */
    CHECK(c.open("1", t.addSecs(600)) && a.plays == 2);
    connected("1", true); c.step(t.addSecs(602)); c.touched(a.play, t.addSecs(603)); c.step(t.addSecs(900)); CHECK(a.stops == 1);
    connected("1", false); c.step(t.addSecs(902));
    a.con.state = 7; CHECK(c.open("1", t.addSecs(910)) && a.plays == 2 && c.state("1") == C::Opening);
    connected("1", true); c.step(t.addSecs(912)); c.step(t.addSecs(1200)); CHECK(a.stops == 1);
    /* the user stops it and plays it again later: no longer ours */
    connected("1", false); a.con.state = 2; CHECK(c.open("1", t.addSecs(1300)) && a.plays == 3);
    connected("1", true); c.step(t.addSecs(1302)); connected("1", false); c.step(t.addSecs(1304));
    connected("1", true); c.step(t.addSecs(1306)); c.step(t.addSecs(1500)); CHECK(a.stops == 1);
    connected("1", false);

    /* no connection: given up after 90 s, and the attempts of the app end too */
    CHECK(c.open("2", t) && b.plays == 1); c.step(t.addSecs(89)); CHECK(c.state("2") == C::Opening && b.stops == 0 && c.blocked().isEmpty());
    c.step(t.addSecs(90)); CHECK(c.state("2") == C::Failed && c.reason("2") == C::NoAnswer && b.stops == 1 && c.blocked() == (QHash<QByteArray, C::Reason>{ { "2", C::NoAnswer } }));
    /* the app finds out later that it is only offline, or asleep */
    b.con.state = 11; CHECK(c.blocked().isEmpty()); b.con.state = 3; CHECK(c.blocked().isEmpty()); b.con.state = 4; CHECK(c.blocked().size() == 1);
    b.con.state = 4; CHECK(c.open("2", t.addSecs(100)) && b.plays == 2 && c.reason("2") == C::NoReason && c.blocked().value("2") == C::NoAnswer);     /* still, while it is tried again */
    c.touched(b.play, t.addSecs(110)); c.step(t.addSecs(200)); CHECK(c.state("2") == C::Failed && b.stops == 1);
    b.con.state = 11; CHECK(!c.open("2", t.addSecs(210)) && c.reason("2") == C::Offline);
    b.con.state = 3;  CHECK(!c.open("2", t.addSecs(210)) && c.reason("2") == C::Asleep);
    b.con.state = 2;  CHECK(c.blocked().isEmpty());              /* the last try found it asleep */
    b.con.state = 5;  CHECK(!c.open("2", t.addSecs(210)) && c.reason("2") == C::NeedsPin && b.plays == 2 && c.blocked().value("2") == C::NeedsPin);
    CHECK(!c.open("3", t) && c.reason("3") == C::NoAnswer && !c.blocked().contains("3"));     /* not in the app */

    connected("2", true); c.step(t.addSecs(220)); CHECK(c.blocked().isEmpty()); connected("2", false); b.con.state = 2; c.step(t.addSecs(230)); CHECK(c.blocked().isEmpty());     /* over once it was connected */

    /* clips that wait: opened again after a lost connection, but not if the user stopped the camera */
    FakeCell e("5", "Epsilon", 2); QDateTime q = t.addSecs(5000);
    connected("5", false); job("5", DL_QUEUED); c.step(q); CHECK(e.plays == 1);
    connected("5", true); c.step(q.addSecs(10)); connected("5", false); e.con.state = 2;
    c.step(q.addSecs(299)); CHECK(e.plays == 1); c.step(q.addSecs(300)); CHECK(e.plays == 2);
    connected("5", true); c.step(q.addSecs(310)); c.touched(e.stop, q.addSecs(311)); connected("5", false); e.con.state = 2;
    c.step(q.addSecs(312)); c.step(q.addSecs(4000)); CHECK(e.plays == 2);
    c.needed("5"); full = 1; c.step(q.addSecs(4000)); CHECK(e.plays == 2);
    full = 0; c.step(q.addSecs(4000)); CHECK(e.plays == 3);
    /* a full disk: closed until there is space */
    connected("5", true); c.step(q.addSecs(4010)); c.step(q.addSecs(4200)); CHECK(e.stops == 0);
    full = 1; c.step(q.addSecs(4259)); CHECK(e.stops == 0); c.step(q.addSecs(4260)); CHECK(e.stops == 1);
    full = 0; queue.clear(); connected("5", false); c.step(q.addSecs(4270)); l.setAutoCamera("5", false);
    /* just looked at, and the connection is lost later: that was not the user */
    connected("1", true); c.step(q.addSecs(8000)); c.touched(a.play, q.addSecs(8001)); c.step(q.addSecs(8100));
    connected("1", false); a.con.state = 2; job("1", DL_QUEUED); const int plays = a.plays; c.step(q.addSecs(8102)); CHECK(a.plays == plays + 1);
    c.touched(a.stop, q.addSecs(8104)); c.step(q.addSecs(8200)); a.con.state = 2; c.step(q.addSecs(12000)); CHECK(a.plays == plays + 1); queue.clear();   /* stopped while it connects */
    const int before = a.plays;

    /* automatic downloads: only with the setting on, and not over and over */
    FakeCell d("4", "Delta", 11);
    b.con.state = a.con.state = 2;
    l.setAuto(AutoAlways, QTime(3, 0), false); l.setAutoCamera("1", false);
    QDateTime n = t.addDays(1);
    c.step(n); CHECK(b.plays == 2 && d.shows == 0);
    l.setAutoOpen(true); c.step(n); CHECK(b.plays == 3 && a.plays == before && c.reason("4") == C::Offline);
    c.step(n.addSecs(90)); CHECK(b.stops == 2);
    d.con.state = 2; c.step(n.addSecs(119)); CHECK(d.plays == 0);
    c.step(n.addSecs(120)); CHECK(d.plays == 1);                /* back online: soon */
    c.step(n.addSecs(599)); CHECK(b.plays == 3); c.step(n.addSecs(600)); CHECK(b.plays == 4);
    /* one that the user played and stopped again is left alone until the next turn */
    FakeCell g("6", "Gamma", 2); connected("6", true); c.step(n.addSecs(1900)); c.touched(&g, n.addSecs(1901)); connected("6", false);
    c.step(n.addSecs(1902)); c.step(n.addSecs(2501)); CHECK(g.plays == 0); c.step(n.addSecs(2502)); CHECK(g.plays == 1);
    opening();
    renewing();
    checking();
    allCameras();
    windowGoes();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
