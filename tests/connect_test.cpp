/* Checks src/connect.cpp with cells like the app's. Usage: connect_test <empty folder> */
#include "../src/connect.h"
#include "fake_cell.h"
#include <QApplication>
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
void dl_move(unsigned, const WCHAR *) {}
unsigned dl_add(const char *, dl_clip, const WCHAR *, int) { return 0; }
static void connected(const char *did, bool on)
{
    for (dl_camera &c : cams) if (!strcmp(c.did, did)) { c.connected = on; return; }
    dl_camera c = {}; strcpy(c.did, did); c.connected = on; cams << c;
}
static void job(const char *did, dl_state s) { dl_job j = {}; j.id = 1; strcpy(j.did, did); j.state = s; queue = { j }; }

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
    c.step(t.addSecs(60)); CHECK(a.stops == 0);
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
    c.step(n.addSecs(1799)); CHECK(b.plays == 3); c.step(n.addSecs(1800)); CHECK(b.plays == 4);
    /* one that the user played and stopped again is left alone until the next turn */
    FakeCell g("6", "Gamma", 2); connected("6", true); c.step(n.addSecs(1900)); c.touched(&g, n.addSecs(1901)); connected("6", false);
    c.step(n.addSecs(1902)); c.step(n.addSecs(3701)); CHECK(g.plays == 0); c.step(n.addSecs(3702)); CHECK(g.plays == 1);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
