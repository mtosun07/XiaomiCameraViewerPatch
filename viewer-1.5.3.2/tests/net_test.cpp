/* Checks src/net.cpp against a server on this computer. Usage: net_test <empty folder>
 * Built with NET_TEST: every host is that server, without TLS. The hosts that were asked for are noted. */
#include <winsock2.h>
#include "../src/net.h"
#include "low_memory.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QThread>
#include <QVector>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <random>
#include <thread>

static int fails, checks;
#define CHECK(...) do { checks++; if (!(__VA_ARGS__)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

/* ---- the server ---- */

struct Reply {
    QByteArray data;                                            /* all of it, with the head */
    int endless = 0;                                            /* then this many bytes again and again, */
    int pause = 0;                                              /* with this time between them */
    bool silent = false;                                        /* it stays open and says nothing more */
};
static QMutex lock;
static QHash<QString, Reply> replies;                           /* by path */
static QStringList requests;                                    /* the heads, as they came */
static std::atomic<int> open_now{ 0 };
static std::atomic<qint64> sent{ 0 };

static void serve(SOCKET s)
{
    QByteArray head; char b[4096]; int n;
    while (!head.contains("\r\n\r\n") && (n = recv(s, b, sizeof b, 0)) > 0) head.append(b, n);
    Reply r;
    { QMutexLocker l(&lock); requests << QString::fromLatin1(head); r = replies.value(QString::fromLatin1(head).section(' ', 1, 1)); }
    const auto put = [&](const QByteArray &d) { for (int at = 0; at < d.size(); ) { const int k = send(s, d.constData() + at, d.size() - at, 0); if (k <= 0) return false; at += k; sent += k; } return true; };
    bool there = put(r.data);
    while (there && r.endless) { if (r.pause) Sleep(DWORD(r.pause)); there = put(QByteArray(r.endless, 'e')); }
    if (there && r.silent) while (recv(s, b, sizeof b, 0) > 0) {}
    shutdown(s, SD_SEND); DWORD ms = 200; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char *>(&ms), sizeof ms); while (recv(s, b, sizeof b, 0) > 0) {}
    closesocket(s); open_now--;
}
static SOCKET listener;
static bool start()
{
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); int n = sizeof a;
    if (bind(listener, reinterpret_cast<sockaddr *>(&a), n) || listen(listener, 50) || getsockname(listener, reinterpret_cast<sockaddr *>(&a), &n)) return false;
    net_test_port = ntohs(a.sin_port);
    std::thread([] { for (;;) { const SOCKET s = accept(listener, nullptr, nullptr); if (s == INVALID_SOCKET) return; open_now++; std::thread(serve, s).detach(); } }).detach();
    return true;
}
static void on(const char *path, const QByteArray &data, int endless = 0, int pause = 0, bool silent = false) { QMutexLocker l(&lock); replies[path] = Reply{ data, endless, pause, silent }; }
static QByteArray head(const char *status, const QByteArray &more = QByteArray()) { return "HTTP/1.1 " + QByteArray(status) + "\r\n" + more + "Connection: close\r\n\r\n"; }
static QByteArray length(int n) { return "Content-Length: " + QByteArray::number(n) + "\r\n"; }
static QByteArray ok(const QByteArray &body) { return head("200 OK", length(body.size())) + body; }
static int asked() { QMutexLocker l(&lock); return requests.size(); }

/* ---- the client ---- */

template <class F> static bool wait(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(2); } return f(); }
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(5); QCoreApplication::processEvents(); } }
static const QStringList GITHUB = { "github.com", "*.githubusercontent.com" };
static Net::Request request(const QString &path, int limit = 1000, int size = 0, const QStringList &hosts = QStringList(), int seconds = 6)
{
    Net::Request r; r.address = path.startsWith('/') ? "https://github.com" + path : path; r.limit = limit; r.size = size; r.seconds = seconds; r.redirects = hosts; return r;
}
static Net::Answer get(Net &net, const Net::Request &r, QVector<int> *progress = nullptr)
{
    Net::Answer a; bool done = false; { QMutexLocker l(&lock); requests.clear(); } net_test_hosts.clear();
    CHECK(net.get(r, [&](const Net::Answer &x) { a = x; done = true; CHECK(QThread::currentThread() == qApp->thread() && !net.busy()); }, progress ? Net::Progress([&](int n) { *progress << n; }) : Net::Progress()));
    CHECK(net.busy() && !done && wait([&] { return done; }, 60000)); if (!done) a.error = Net::Error(99);
    return a;
}
static Net::Answer get(const Net::Request &r) { Net net(nullptr); return get(net, r); }
static bool failed(const Net::Answer &a, Net::Error e, int status = 0) { const bool right = a.error == e && a.status == status && a.body.isEmpty(); if (!right) printf("  error %d, status %d, code %u, %d bytes\n", a.error, a.status, a.code, a.body.size()); return right; }

/* ---- 1. what is asked, and the answer ---- */

static void simple()
{
    Net net(nullptr);
    const QByteArray body("line\r\n\0\xFF line", 13);
    on("/a?b=c", ok(body));
    Net::Answer a = get(net, request("/a?b=c#part"));
    CHECK(a.error == Net::None && a.status == 200 && a.body == body && net_test_hosts == QStringList("github.com") && asked() == 1);
    const QString sent_head = requests.value(0);
    CHECK(sent_head.startsWith("GET /a?b=c HTTP/1.1\r\n") && sent_head.contains("\r\nUser-Agent: XiaomiCameraViewerPatch\r\n"));
    /* nothing about the user, the computer or the version */
    { QStringList names; for (const QString &l : sent_head.trimmed().split("\r\n").mid(1)) names << l.section(':', 0, 0).toLower(); names.sort(); names.removeAll("connection"); CHECK(names == QStringList({ "host", "user-agent" })); }

    /* a cookie is not kept, and an account of Windows is not offered */
    on("/keep", head("200 OK", length(1) + "Set-Cookie: id=1; Path=/\r\n") + "x");
    CHECK(get(net, request("/keep")).error == Net::None && get(net, request("/keep")).error == Net::None && !requests.value(0).contains("Cookie", Qt::CaseInsensitive));
    for (const char *how : { "NTLM", "Negotiate", "Basic realm=\"x\"" }) {
        on("/login", head("401 Unauthorized", length(0) + "WWW-Authenticate: " + how + "\r\n"));
        CHECK(failed(get(net, request("/login")), Net::BadStatus, 401) && asked() == 1 && !requests.value(0).contains("Authorization", Qt::CaseInsensitive));
    }
    for (const char *s : { "204 No Content", "206 Partial Content", "304 Not Modified", "404 Not Found", "407 Proxy Authentication Required", "429 Too Many Requests", "500 Error", "503 Busy" }) {
        on("/status", head(s, strncmp(s, "204", 3) && strncmp(s, "304", 3) ? length(4) + "\r\nbody" : QByteArray()).replace("\r\n\r\nbodyConnection: close\r\n\r\n", "\r\nConnection: close\r\n\r\nbody"));
        CHECK(failed(get(net, request("/status")), Net::BadStatus, QByteArray(s).left(3).toInt()));
    }
    /* in pieces, without a length */
    on("/chunks", head("200 OK", "Transfer-Encoding: chunked\r\n") + "3\r\nabc\r\n2\r\nde\r\n0\r\n\r\n"); CHECK(get(net, request("/chunks")).body == "abcde");
    on("/open", head("200 OK") + "to the end"); CHECK(get(net, request("/open")).body == "to the end");
    on("/empty", ok("")); a = get(net, request("/empty")); CHECK(a.error == Net::None && a.body.isEmpty());

    { QVector<int> p; const QByteArray big(300000, 'b'); on("/big", ok(big)); a = get(net, request("/big", 0, 300000), &p); CHECK(a.body == big && p.size() > 1 && p.last() == 300000 && std::is_sorted(p.begin(), p.end()) && p.first() > 0); }
}

/* ---- 2. addresses ---- */

static void addresses()
{
    on("/", ok("x"));
    for (const char *bad : { "", "https://", "https:///a", "http://github.com/a", "ftp://github.com/a", "//github.com/a", "/a", "github.com/a", "https:/github.com/a", "https://github.com:80/a", "https://github.com:4430/a", "https://github.com:/a", "https://github.com:443:443/a",
             "https://user@github.com/a", "https://user:word@github.com/a", "https://github.com:443@other.org/a", "https://github.com\\@other.org/a", "https://github.com/a b", "https://github.com/a\r\nX: y", "https://github.com/a\\b", "https://github.com/\xC3\xBC", "https://g\xC3\xBCthub.com/", " https://github.com/",
             "https://.github.com/", "https://github.com./", "https://github..com/", "https://[::1]/", "https://github.com%2f/", "file:///C:/a" }) {
        const Net::Answer a = get(request(QString::fromUtf8(bad).startsWith('/') ? ' ' + QString::fromUtf8(bad) : QString::fromUtf8(bad)));
        if (!(failed(a, Net::BadAddress) && asked() == 0 && net_test_hosts.isEmpty())) { CHECK(!"a bad address was used"); printf("  %s\n", bad); }
        checks++;
    }
    for (const char *good : { "https://github.com", "HTTPS://GitHub.com/", "https://github.com:443/", "https://github.com#x" }) CHECK(get(request(good)).body == "x" && net_test_hosts == QStringList("github.com"));
    on("/?q", ok("q")); CHECK(get(request("https://github.com?q")).body == "q");
    CHECK(Net::allowed("github.com", GITHUB) && Net::allowed("a.githubusercontent.com", GITHUB) && Net::allowed("a.b.githubusercontent.com", GITHUB));
    for (const char *h : { "githubusercontent.com", ".githubusercontent.com", "xgithubusercontent.com", "another-githubusercontent.com", "api.github.com", "xgithub.com", "github.com.org", "a.githubusercontent.com.org", "" }) CHECK(!Net::allowed(h, GITHUB));
}

/* ---- 3. sent on to another address ---- */

static void redirects()
{
    const auto to = [](const char *path, const QByteArray &where, const char *status = "302 Found") { on(path, head(status, length(0) + "Location: " + where + "\r\n" + "Set-Cookie: id=1\r\n")); };
    on("/file", ok("file")); on("/1", ok("not this"));
    for (const char *s : { "301 Moved", "302 Found", "303 See Other", "307 Temporary", "308 Permanent" }) {
        to("/r", "https://release-assets.githubusercontent.com/file", s);
        CHECK(get(request("/r", 1000, 4, GITHUB)).body == "file" && asked() == 2 && net_test_hosts == QStringList({ "github.com", "release-assets.githubusercontent.com" }) && !requests.value(1).contains("Cookie:") && !requests.value(1).contains("Referer", Qt::CaseInsensitive));
        CHECK(failed(get(request("/r")), Net::Redirected, atoi(s)) && asked() == 1);        /* where none is allowed, not to the same host either */
    }
    to("/same", "https://github.com/file"); CHECK(failed(get(request("/same")), Net::Redirected, 302) && asked() == 1);
    for (const char *where : { "http://github.com/file", "https://github.com:8443/file", "https://user@github.com/file", "https://other.org/file", "https://github.com.other.org/file", "https://xgithubusercontent.com/file", "https://another-githubusercontent.com/file", "https://githubusercontent.com/file", "https://api.github.com/file", "//github.com/file", "/file", "file", "", "https://github.com/a b", "file:///C:/file" }) {
        to("/r", where);
        if (!(failed(get(request("/r", 1000, 0, GITHUB)), Net::Redirected, 302) && asked() == 1 && net_test_hosts.size() == 1)) { CHECK(!"it was sent on"); printf("  %s\n", where); }
        checks++;
    }
    on("/r", head("302 Found", length(0))); CHECK(failed(get(request("/r", 1000, 0, GITHUB)), Net::Redirected, 302));
    /* three times at most */
    to("/r1", "https://github.com/file"); to("/r2", "https://github.com/r1"); to("/r3", "https://github.com/r2"); to("/r4", "https://github.com/r3"); to("/loop", "https://github.com/loop");
    CHECK(get(request("/r3", 1000, 0, GITHUB)).body == "file" && asked() == 4);
    CHECK(failed(get(request("/r4", 1000, 0, GITHUB)), Net::Redirected, 302) && asked() == 4 && failed(get(request("/loop", 1000, 0, GITHUB)), Net::Redirected, 302) && asked() == 4);
    /* the time is that of all of them together */
    on("/slow", head("200 OK"), 1, 100); to("/r", "https://github.com/slow"); { QElapsedTimer t; t.start(); CHECK(failed(get(request("/r", 1000, 0, GITHUB, 1)), Net::TimedOut, 200) && t.elapsed() < 3000); }
}

/* ---- 4. sizes ---- */

static void sizes()
{
    const auto body = [](int n) { return QByteArray(n, 'b'); };
    on("/1000", ok(body(1000))); on("/1001", ok(body(1001))); on("/open1000", head("200 OK") + body(1000)); on("/open1001", head("200 OK") + body(1001));
    CHECK(get(request("/1000")).body == body(1000) && get(request("/open1000")).body == body(1000));
    CHECK(failed(get(request("/1001")), Net::WrongSize, 200) && failed(get(request("/open1001")), Net::WrongSize, 200));
    /* exactly this many; the limit does not count then */
    CHECK(get(request("/1000", 1, 1000)).body == body(1000) && get(request("/open1000", 1, 1000)).body == body(1000));
    for (const char *p : { "/1000", "/open1000" }) CHECK(failed(get(request(p, 5000, 1001)), Net::WrongSize, 200) && failed(get(request(p, 5000, 999)), Net::WrongSize, 200));
    /* a length that is not right is enough, before any of it has come */
    on("/said", head("200 OK", length(1001)), 0, 0, true);
    CHECK(failed(get(request("/said")), Net::WrongSize, 200) && failed(get(request("/said", 1, 1002)), Net::WrongSize, 200) && failed(get(request("/said", 1, 1000)), Net::WrongSize, 200));
    /* the length is not right: cut off, a lie, no number */
    on("/cut", head("200 OK", length(900)) + body(500)); CHECK(failed(get(request("/cut")), Net::NoConnection, 200));
    on("/cut", head("200 OK", "Transfer-Encoding: chunked\r\n") + "1f4\r\n" + body(100)); CHECK(failed(get(request("/cut")), Net::NoConnection, 200));
    for (const char *n : { "99999999999999999999999", "2147483649", "4294967296" }) { on("/lie", head("200 OK", "Content-Length: " + QByteArray(n) + "\r\n") + "x"); const Net::Answer a = get(request("/lie")); CHECK(a.error != Net::None && a.body.isEmpty()); }
    /* one without an end is ended here, and at once */
    on("/endless", head("200 OK"), 50000); sent = 0; { QElapsedTimer t; t.start(); CHECK(failed(get(request("/endless", 65536)), Net::WrongSize, 200) && t.elapsed() < 3000); }
    CHECK(wait([] { return open_now == 0; }) && sent < 8 << 20);
    /* no memory for it: an error, and the next one works */
    on("/large", head("200 OK", length(16 << 20)), 1 << 20);
    { Net net(nullptr); CHECK(get(net, request("/1000")).error == Net::None); { LowMemory low(8 << 20); CHECK(failed(get(net, request("/large", 0, 16 << 20)), Net::NoMemory)); } CHECK(get(net, request("/large", 0, 16 << 20)).body.size() == 16 << 20); }
}

/* ---- 5. times, and the end ---- */

static void times()
{
    QElapsedTimer t; const auto took = [&](int from, int to) { const qint64 e = t.elapsed(); if (e < from || e > to) printf("  %d ms\n", int(e)); return e >= from && e <= to; };
    on("/silent", QByteArray(), 0, 0, true); on("/half", head("200 OK", length(100)) + "half", 0, 0, true); on("/drip", head("200 OK"), 1, 50); on("/a", ok("a"));
    /* no data for a while, although there is time left */
    t.start(); CHECK(failed(get(request("/silent", 1000, 0, {}, 30)), Net::TimedOut) && took(300, 6000));
    t.start(); CHECK(failed(get(request("/half", 1000, 0, {}, 30)), Net::TimedOut, 200) && took(300, 6000));
    /* always a bit, but not in time, also when it is a head without an end */
    on("/head", "HTTP/1.1 200 OK\r\nX: ", 1, 50); t.start(); CHECK(failed(get(request("/head", 1000, 0, {}, 1)), Net::TimedOut) && took(900, 3000));
    t.start(); CHECK(failed(get(request("/drip", 100000, 0, {}, 2)), Net::TimedOut, 200) && took(1900, 4000));
    /* nobody there */
    { const int port = net_test_port; const SOCKET s = socket(AF_INET, SOCK_STREAM, 0); sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); int n = sizeof a; CHECK(!bind(s, reinterpret_cast<sockaddr *>(&a), n) && !getsockname(s, reinterpret_cast<sockaddr *>(&a), &n));
      net_test_port = ntohs(a.sin_port); const Net::Answer x = get(request("/a")); CHECK((x.error == Net::NoConnection || x.error == Net::TimedOut) && x.body.isEmpty()); closesocket(s); net_test_port = port; }

    /* cancelled while it waits: told soon, not from within cancel(), and the next one works */
    for (const char *p : { "/silent", "/half", "/drip" }) {
        Net net(nullptr); Net::Answer a; int done = 0; const int before = asked();
        CHECK(net.get(request(p, 100000, 0, {}, 30), [&](const Net::Answer &x) { a = x; done++; }) && !net.get(request("/a"), [&](const Net::Answer &) { done += 100; }));
        CHECK(wait([&] { return asked() > before; })); pause(100); t.start(); net.cancel(); CHECK(!done && net.busy()); CHECK(wait([&] { return done; }) && failed(a, Net::Cancelled) && t.elapsed() < 1000);
        CHECK(get(net, request("/a")).body == "a" && done == 1 && wait([] { return open_now == 0; }));
    }
    /* also when the answer is complete already, but was not told yet */
    { Net net(nullptr); Net::Answer a; int done = 0, seen = 0; const int before = asked(); CHECK(net.get(request("/a"), [&](const Net::Answer &x) { a = x; done++; }, [&](int) { seen++; })); while (asked() == before) Sleep(2); Sleep(300); net.cancel(); CHECK(wait([&] { return done; }) && failed(a, Net::Cancelled) && !seen); net.cancel(); CHECK(get(net, request("/a")).body == "a"); }

    /* the app ends: nothing is told or sent afterwards, and it does not wait for the time of the request */
    for (int how = 0; how < 3; how++) {
        Net *net = new Net(nullptr); int done = 0; const int before = asked();
        CHECK(net->get(request("/silent", 1000, 0, {}, 30), [&](const Net::Answer &) { done++; }, [&](int) { done++; }));
        if (how) { CHECK(wait([&] { return asked() > before; })); }
        t.start(); if (how == 2) delete net; else { net->stop(); CHECK(!net->busy() && !net->get(request("/a"), [&](const Net::Answer &) { done++; })); net->stop(); }
        CHECK(t.elapsed() < 1000); pause(700); CHECK(!done && wait([] { return open_now == 0; }) && asked() <= before + 1); if (how != 2) delete net;
    }
    { Net net(nullptr); net.stop(); CHECK(!net.get(request("/a"), [](const Net::Answer &) {})); }
    /* the object goes from within its own answer */
    { Net *net = new Net(nullptr); bool done = false; CHECK(net->get(request("/a"), [&](const Net::Answer &) { delete net; done = true; })); CHECK(wait([&] { return done; })); pause(50); }
}

/* ---- 6. anything can come ---- */

static void random()
{
    std::mt19937 r(7); Net net(nullptr); int wrong = 0, good = 0;
    static const char *const pieces[] = { "HTTP/1.1 200 OK\r\n", "HTTP/1.1 302 Found\r\n", "HTTP/1.1 ", "Content-Length: 5\r\n", "Content-Length: -1\r\n", "Content-Length: 99999999999\r\n", "Transfer-Encoding: chunked\r\n", "\r\n", "\r\n\r\n", "ffffffff\r\n", "5\r\nabcde\r\n", "Location: https://github.com/r\r\n",
                                          "Location: https://other.org/\r\n", "Location: http://github.com/\r\n", "\0\0\0", "\xFF\xFE", ": \r\n", "Content-Encoding: gzip\r\n", "HTTP/0.9", "0\r\n\r\n", "100 Continue\r\n" };
    for (int n = 0; n < 400; n++) {
        QByteArray d = r() % 4 ? QByteArray(pieces[r() % 2]) : QByteArray();
        for (int k = int(r() % 8); k; k--) { d += pieces[r() % (sizeof pieces / sizeof *pieces)]; if (!(r() % 5)) d += QByteArray(int(r() % 3000), char(r())); }
        on("/r", d);
        const Net::Answer a = get(net, request("/r", 1000, 0, GITHUB, 3));
        if (a.error == Net::None ? a.status != 200 || a.body.size() > 1000 : !a.body.isEmpty()) wrong++;
        if (a.error == Net::None) good++;
        for (const QString &h : net_test_hosts) if (h != "github.com") wrong++;
        if (asked() > 4) wrong++;
    }
    CHECK(wrong == 0 && good > 0 && good < 400);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication app(argc, argv);
    CHECK(start());
    simple();
    addresses();
    redirects();
    sizes();
    times();
    random();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
