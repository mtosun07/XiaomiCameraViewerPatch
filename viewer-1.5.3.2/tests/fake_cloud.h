/* Small functions at the addresses of the app's three for requests, and a cloud behind them. No request leaves the test. */
#ifndef FAKE_CLOUD_H
#define FAKE_CLOUD_H
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMutex>
#include <QTimer>
#include <QVector>
#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>

static const DWORD F_NEW = 0x506370, F_API = 0x4AAFD0, F_SEND = 0x4ABB30;
struct Sent { DWORD thread; QString path; QJsonArray params; };
struct FakeCloud {
    QMutex lock;
    QVector<Sent> sent;
    QMap<QString, QJsonValue> values;                           /* "ID/siid.piid" */
    QMap<QString, int> codes;                                   /* for a property, instead of 0 */
    int code = 0;                                               /* of the whole answer */
    bool silent = false, keeps = false, cuts = false;           /* no answer; accepts a change without making it; leaves the properties out */
    bool both = false, foreign = false, odd = false;            /* a value beside a code; a property of another camera, too; codes that are no numbers */
    int refuses = 0;                                            /* the code for each change */
    bool deaf = false;                                          /* no answer to a change, which is made all the same */
    QString hates;                                              /* "siid.piid": a request with it is refused as a whole, with -704040003 */
    std::function<void(const QJsonArray &)> then;               /* after a change, on the thread of the request */
    int delay = 0;                                              /* ms in an event loop, as in the app */
    int size = 0, made = 0, gone = 0, inside = 0, nested = 0, done = 0, wrong = 0;
    bool full = false;                                          /* the last wait was as long as it should be */
    DWORD thread = 0;                                           /* where the objects are made */
} static cloud;

struct FakeApi : QObject {
    ~FakeApi() override { QMutexLocker l(&cloud.lock); cloud.gone++; if (GetCurrentThreadId() != cloud.thread) cloud.wrong++; }
    static void operator delete(void *p) { free(p); }
};
static_assert(sizeof(FakeApi) == 8, "as large as the app's");
static void *__cdecl f_new(size_t n) { QMutexLocker l(&cloud.lock); cloud.size = int(n); return malloc(n); }
static void *__fastcall f_api(void *self, void *, QObject *parent)
{
    new (self) FakeApi;
    QMutexLocker l(&cloud.lock); cloud.made++; cloud.thread = GetCurrentThreadId(); if (parent) cloud.wrong++;
    return self;
}
static int __fastcall f_send(void *, void *, void *, const QString *path, const QString *json, QJsonObject *answer)
{
    const QJsonArray params = QJsonDocument::fromJson(json->toLocal8Bit()).object().value("params").toArray();
    { QMutexLocker l(&cloud.lock); if (cloud.inside++) cloud.nested++; cloud.sent << Sent{ GetCurrentThreadId(), *path, params }; }
    if (cloud.delay) {
        QEventLoop loop; QElapsedTimer t; t.start(); QTimer::singleShot(cloud.delay, Qt::PreciseTimer, &loop, [&loop] { loop.quit(); }); loop.exec();
        cloud.full = t.elapsed() >= cloud.delay - 20;
    }
    QMutexLocker l(&cloud.lock);
    cloud.inside--; cloud.done++;
    if (cloud.silent) return 1;
    if (cloud.code) { *answer = QJsonObject{ { "code", cloud.code }, { "message", "x" } }; return 0; }
    if (!cloud.hates.isEmpty()) for (const QJsonValue &x : params) if (QString("%1.%2").arg(x.toObject().value("siid").toInt()).arg(x.toObject().value("piid").toInt()) == cloud.hates) { *answer = QJsonObject{ { "code", -704040003 } }; return 0; }
    const bool set = path->endsWith("/set");
    QJsonArray result;
    if (!cloud.cuts) for (const QJsonValue &x : params) {
        QJsonObject o = x.toObject();
        const QString k = QString("%1/%2.%3").arg(o.value("did").toString()).arg(o.value("siid").toInt()).arg(o.value("piid").toInt());
        const int code = set && cloud.refuses ? cloud.refuses : cloud.codes.value(k);
        o.insert("code", code); o.insert("exe_time", 0);
        if (path->endsWith("/set")) { if (!code && !cloud.keeps) cloud.values[k] = o.value("value"); o.remove("value"); }
        else if (!code || cloud.both) o.insert("value", cloud.values.value(k));
        if (cloud.odd) o.insert("code", "-1");
        result << o;
        if (cloud.foreign) { o.insert("did", "99"); o.insert("value", !o.value("value").toBool()); result << o; }
    }
    if (set && cloud.then) cloud.then(params);
    if (set && cloud.deaf) return 1;
    *answer = QJsonObject{ { "code", 0 }, { "message", "ok" }, { "result", result } };
    return 0;
}

/* The beginning of the app's function, then its end, then the one above. In the first one the beginning jumps to the byte 18. */
static bool put_cloud(BYTE *exe, const BYTE *from, const BYTE *to)
{
    const struct { DWORD address; int size, end; BYTE start[8]; const void *fn; } all[] = {
        { F_NEW, 8, 18, { 0x55, 0x8B, 0xEC, 0xEB, 0x0D, 0xFF, 0x75, 0x08 }, reinterpret_cast<const void *>(f_new) },
        { F_API, 7, 7, { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC }, reinterpret_cast<const void *>(f_api) },
        { F_SEND, 5, 5, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF }, reinterpret_cast<const void *>(f_send) } };
    for (const auto &a : all) {
        BYTE *p = exe + a.address; DWORD old;
        if (p < from || p + 32 > to || !VirtualProtect(p, 32, PAGE_EXECUTE_READWRITE, &old)) return false;
        memcpy(p, a.start, size_t(a.size));
        p += a.end; *p++ = 0x8B; *p++ = 0xE5; *p++ = 0x5D; *p++ = 0xE9;       /* mov esp,ebp; pop ebp; jmp */
        const int rel = int(static_cast<const BYTE *>(a.fn) - p - 4); memcpy(p, &rel, 4);
    }
    return true;
}
#endif
