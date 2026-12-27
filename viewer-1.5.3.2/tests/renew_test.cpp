/* A camera that does not answer a request, from the file channel to the window: the real queue, connections and window, with
 * short times, a cell like the app's and a camera behind it. Usage: renew_test <empty folder> */
#include "../src/connect.h"
#include "../src/downloads.h"
#include "../src/text.h"
#include "fake_cell.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QListWidget>
#include <QMutex>
#include <QPushButton>
#include <QTreeView>
#include <QTranslator>
#include <cstdio>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define U(s) QString::fromUtf8(s)

class AppTexts : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *s, const char *, int) const override { return strcmp(s, "Cancel") ? QString() : chinese ? U("\xE5\x8F\x96\xE6\xB6\x88") : QString("Cancel"); }
    bool chinese = false;
};

static const DWORD H = 1790000000;
static int clip_count = 6;
struct Request { quintptr session; DWORD command, start; };
static QMutex lock;
static QVector<Request> requests;                               /* what the camera has not answered yet */
static QVector<Request> asked;                                  /* all requests for files */
static int list_requests;                                       /* all list requests (command 6) */
static quintptr session, last_session = 0x1000;                 /* of the camera; 0: not connected */
static DWORD silent;                                            /* start of the recording that it does not answer */
static QVector<QByteArray> app;                                 /* what the app got */

static int __cdecl send(void *s, const void *d, unsigned n)     /* also on the thread of the queue */
{
    DWORD v[3] = {}; memcpy(v, d, qMin(n, unsigned(sizeof v))); QMutexLocker l(&lock);
    requests << Request{ quintptr(s), v[0], v[2] }; if (v[0] == 1) asked << requests.last(); else if (v[0] == 6) list_requests++;
    return 0;
}
static void push(quintptr s, const QByteArray &d) { for (int i = 0; i < d.size(); i += 2048) if (!dl_received(reinterpret_cast<void *>(s), d.constData() + i, unsigned(qMin(2048, d.size() - i)))) app << d.mid(i, 2048); }
static QByteArray words(std::initializer_list<DWORD> v) { QByteArray b; for (DWORD x : v) b.append(reinterpret_cast<const char *>(&x), 4); return b; }
static QByteArray video(DWORD start)                            /* its start is in it */
{
    QByteArray b("\0\0\0\x18" "ftypisom\0\0\0\0isomiso2" "\0\0\x20\x08mdat", 32); b.append(words({ start })); b.append(QByteArray(0x2000 - 4, 'v'));
    return b;
}
static QByteArray reply(DWORD start) { const QByteArray v = video(start); return words({ 1, DWORD(v.size()), 0 }) + v; }
static QByteArray list() { QByteArray b = words({ 6, DWORD(clip_count) * 8, 0 }); for (int i = 0; i < clip_count; i++) b += words({ H + DWORD(i) * 60, 60 }); return b; }
static void answer()
{
    QVector<Request> now; { QMutexLocker l(&lock); now = requests; requests.clear(); }
    for (const Request &r : now) if (r.session == session) { if (r.command == 6) push(session, list()); else if (r.start != silent) push(session, reply(r.start)); }
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config"); settings().setValue("language/turkish", true);
    QApplication application(argc, argv); application.setFont(QFont("Tahoma", 8));      /* as in the app */
    AppTexts texts; QCoreApplication::installTranslator(&texts); text_init(GetModuleHandleW(nullptr)); text_app_language_changed();
    CHECK(dl_start(send)); Library l; l.setFolder(dir + "/clips"); Connector c(&l, nullptr);

    /* the app: Stop Play ends the session a while later, Play begins another one and asks for the list */
    FakeCell cell("321", U("K\xC3\xB6pr\xC3\xBC"), 2); cell.show(); cell.slow = true; QElapsedTimer since; since.start(); int seen = 2;
    const DWORD six = 6;
    const auto life = [&] {
        if (cell.con.state != seen) { seen = cell.con.state; since.restart(); }
        if (since.elapsed() < 60) return;
        if (seen == 8) { dl_closing(reinterpret_cast<void *>(session)); session = 0; cell.con.state = 2; }
        else if (seen == 6) { session = last_session += 0x10; dl_opened(reinterpret_cast<void *>(session), "321", "some.model", L"Gate"); cell.con.state = 7; }
        else if (seen == 7) { cell.con.state = 10; dl_app_send(reinterpret_cast<void *>(session), &six, 4); }
    };
    QDateTime now(QDate(2026, 12, 9), QTime(12, 0));
    const auto run = [&](std::function<bool()> until, int ms = 60000) { QElapsedTimer t; t.start(); while (!until() && t.elapsed() < ms) { life(); answer(); c.step(now); l.refreshJobs(); QCoreApplication::processEvents(); Sleep(5); } return until(); };
    const auto pause = [&](int ms) { run([] { return false; }, ms); for (int i = 0; i < 5; i++) run([] { return false; }, 10); };       /* also what is late because the computer was busy has happened then */
    const auto cam = [&] { return l.cameras().value(0); };
    const auto clip = [](int i) { return dl_clip{ H + DWORD(i) * 60, 60 }; };
    const auto state = [&](int i) { return l.jobs().value(ClipKey("321", clip(i).start), dl_job()); };
    const auto right = [&](int i) { QFile f(l.path(cam(), clip(i))); return f.open(QIODevice::ReadOnly) && f.readAll() == video(clip(i).start); };       /* the recording that its name says */

    c.step(now); cell.play->click(); CHECK(run([&] { return cam().connected && cell.con.state == 10; }));      /* by the user, in the main window */
    QWidget *w = downloads_window(&l, &c); w->show(); const quintptr first = session; now = now.addSecs(60);
    silent = clip(0).start; for (int i = 0; i < 3; i++) l.add(cam(), clip(i));
    /* no answer: a new connection, and the others come first on it, each under its own name */
    CHECK(run([&] { return cell.stops == 1; }) && cell.plays == 1 && asked.size() == 1); CHECK(run([&] { return cam().connected && session != first; }) && cell.plays == 2);
    push(first, reply(clip(0).start)); CHECK(!app.isEmpty()); app.clear();                 /* what comes on the old one now is no business of the queue */
    CHECK(run([&] { return state(1).state == DL_DONE && state(2).state == DL_DONE; }) && right(1) && right(2));
    /* the same recording again without an answer: the camera waits for its next new connection, and the window says so */
    CHECK(run([&] { return cam().stuck; }) && asked.size() == 4 && asked[3].start == clip(0).start); l.add(cam(), clip(3)); pause(500); CHECK(cell.stops == 1 && asked.size() == 4 && state(3).state == DL_QUEUED && cell.con.state == 10);
    QLabel *said = w->findChild<QLabel *>("now"); CHECK(said); if (!said) return 1;
    const char *const lines[] = { "Kamera yan\xC4\xB1t vermedi. Ba\xC4\x9Flant\xC4\xB1s\xC4\xB1 yenilenir, ancak en \xC3\xA7ok 30 dakikada bir: Gate", "The camera did not answer. It is connected again, but at most every 30 minutes: Gate",
                                  "\xE6\x91\x84\xE5\x83\x8F\xE6\x9C\xBA\xE6\xB2\xA1\xE6\x9C\x89\xE5\x93\x8D\xE5\xBA\x94\xEF\xBC\x8C\xE5\xB0\x86\xE9\x87\x8D\xE6\x96\xB0\xE8\xBF\x9E\xE6\x8E\xA5\xEF\xBC\x8C\xE4\xBD\x86\xE6\xAF\x8F 30 \xE5\x88\x86\xE9\x92\x9F\xE6\x9C\x80\xE5\xA4\x9A\xE4\xB8\x80\xE6\xAC\xA1\xEF\xBC\x9AGate" };
    for (int i = 0; i < 3; i++) {
        if (i == 1) text_set_turkish(false); if (i == 2) { texts.chinese = true; QCoreApplication::installTranslator(&texts); }
        w->resize(w->minimumSizeHint().width(), 700); pause(700); CHECK(said->isVisible() && said->text().split('\n').contains(U(lines[i])) && said->height() >= said->heightForWidth(said->width()));
        /* the same for a preview, which waits too */
        QTreeView *table = w->findChild<QTreeView *>(); QLabel *picture = w->findChild<QLabel *>("picture"); QPushButton *play = w->findChild<QPushButton *>("play"); CHECK(table && picture && play && table->model()->rowCount() == clip_count); if (fails) return 1;
        table->setCurrentIndex(table->model()->index(0, 0)); play->click(); pause(700); CHECK(picture->text() == U(lines[i]) && l.previewJob().state == DL_QUEUED && picture->fontMetrics().boundingRect(QRect(0, 0, picture->width(), 10000), Qt::TextWordWrap, picture->text()).height() <= picture->height());
        w->grab().save(dir + QString("/stuck-%1.png").arg(i)); play->click(); pause(50); CHECK(!l.previewJob().id && picture->text() != U(lines[i]));
    }
    /* the answer comes after all, very late: it is not taken for another recording, and the queue goes on without a new connection */
    push(session, reply(clip(0).start)); silent = 0; CHECK(app.isEmpty()); CHECK(run([&] { return state(0).state == DL_DONE && state(3).state == DL_DONE; }) && right(0) && right(3) && cell.stops == 1 && asked.size() == 6 && asked[4].start == clip(3).start);
    pause(600); CHECK(!said->isVisible());
    /* no answer again, half an hour later */
    now = now.addSecs(1700); silent = clip(4).start; l.add(cam(), clip(4)); l.add(cam(), clip(5)); CHECK(run([&] { return cam().stuck; }) && run([&] { return said->isVisible(); }));
    /* not if nothing waits any more; nothing is said about it then either */
    l.cancelAll(); now = now.addSecs(100); pause(700); CHECK(cell.stops == 1 && cam().stuck && !said->isVisible());
    l.add(cam(), clip(4)); l.add(cam(), clip(5)); CHECK(run([&] { return cell.stops == 2; })); silent = 0;
    CHECK(run([&] { return state(4).state == DL_DONE && state(5).state == DL_DONE; }) && right(4) && right(5) && cell.plays == 3);
    /* it was the user who opened the camera: it stays open */
    for (int i = 0; i < 20; i++) { now = now.addSecs(300); pause(20); } CHECK(cell.stops == 2 && cell.con.state == 10 && cam().connected);
    /* hidden cell and minimized window: the app stops asking for lists, the module refreshes the list and downloads a new recording on its own */
    {
        l.setAuto(AutoAlways, QTime(3, 0), true); CHECK(l.autoStep(now) == 0);
        cell.hide(); w->showMinimized(); app.clear();
        int before_lists; { QMutexLocker g(&lock); before_lists = list_requests; for (const Request &r : requests) if (r.command == 6) before_lists--; }     /* one that is not answered yet gets the new list */
        clip_count = 7;
        CHECK(run([&] { l.autoStep(now); return state(6).state == DL_DONE; }));
        int after_lists; { QMutexLocker g(&lock); after_lists = list_requests; }
        CHECK(after_lists > before_lists && app.isEmpty() && right(6));
        w->showNormal();
        QListWidget *cams = w->findChild<QListWidget *>("cameras"), *views = w->findChild<QListWidget *>("views");
        CHECK(cams && views && run([&] { return cams->item(0)->text().contains("7") && views->item(1)->text().contains("7 / 7"); }));
    }
    w->hide(); printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
