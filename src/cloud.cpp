#include "cloud.h"
#include <windows.h>
#include <QJsonDocument>
#include <cstring>

static const int STOP_MS = 10000;                               /* the app gives up a request after this time */

/* ---- the functions of the app ---- */

/* Addresses for image base 0x400000. Only whole instructions that do not depend on the place of the EXE are
 * compared; the one after them in the third function holds an address. */
struct Entry { DWORD address; int size; BYTE code[8]; };
static const Entry APP_NEW  = { 0x506370, 8, { 0x55, 0x8B, 0xEC, 0xEB, 0x0D, 0xFF, 0x75, 0x08 } };      /* operator new */
static const Entry APP_API  = { 0x4AAFD0, 7, { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC } };            /* MiotApi::MiotApi(QObject *parent) */
static const Entry APP_SEND = { 0x4ABB30, 5, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF } };                        /* MiotApi::sendV2Request */
static const size_t API_SIZE = 8;

typedef void *(__cdecl *NewFn)(size_t);
typedef void *(__fastcall *ApiFn)(void *self, void *, QObject *parent);
/* Its first argument is not used. The app turns the text into bytes with the code page of Windows and reads those as
 * UTF-8, so the text must be ASCII. Returns 0 if there is an answer. */
typedef int (__fastcall *SendFn)(void *self, void *, void *unused, const QString *path, const QString *json, QJsonObject *answer);

static BYTE *base() { return reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) - 0x400000; }

static bool same(const Entry &e)
{
    const DWORD code = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    MEMORY_BASIC_INFORMATION m;
    const BYTE *p = base() + e.address;
    return VirtualQuery(p, &m, sizeof m) && m.State == MEM_COMMIT && (m.Protect & code) && !(m.Protect & PAGE_GUARD) && !memcmp(p, e.code, size_t(e.size));
}

bool Cloud::there() { return same(APP_NEW) && same(APP_API) && same(APP_SEND); }

/* As the app does it itself at 0x4C85C0. The function waits for the answer in an event loop of its own. */
static Cloud::Answer call(const QString &path, const QString &json)
{
    Cloud::Answer a;
    if (!Cloud::there()) return a;
    void *api = reinterpret_cast<NewFn>(base() + APP_NEW.address)(API_SIZE);
    if (!api) return a;
    reinterpret_cast<ApiFn>(base() + APP_API.address)(api, nullptr, nullptr);
    a.sent = true;
    a.answered = reinterpret_cast<SendFn>(base() + APP_SEND.address)(api, nullptr, nullptr, &path, &json, &a.body) == 0;
    static_cast<QObject *>(api)->deleteLater();                 /* it was made by the app, and its destructor is the app's */
    return a;
}

/* ---- the thread ---- */

/* The app calls this function on the threads of its cameras, never on that of its windows, because of the event loop
 * in it. In that loop a second request would begin inside the first one, so there is only one at a time. */
void Cloud::send(Request request, const QJsonObject &body, const Done &done)
{
    if (m_busy || m_stop.loadAcquire()) return;
    if (!m_thread) {
        m_thread = new QThread;
        m_worker = new QObject;
        m_worker->moveToThread(m_thread);
        m_thread->start();
    }
    m_busy = true;
    const QString path = request == Set ? "/miotspec/prop/set" : "/miotspec/prop/get", json = QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact));
    QMetaObject::invokeMethod(m_worker, [this, path, json, done] {
        if (!m_stop.loadAcquire()) {
            m_calling = true;
            const Answer a = call(path, json);
            m_calling = false;
            QMetaObject::invokeMethod(this, [this, a, done] { m_busy = false; if (!m_stop.loadAcquire()) done(a); }, Qt::QueuedConnection);
        }
        if (m_stop.loadAcquire()) QThread::currentThread()->quit();
    }, Qt::QueuedConnection);
}

/* quit() would also end the event loop in the function of the app, so it waits until that has returned. */
void Cloud::stop()
{
    if (!m_stop.testAndSetOrdered(0, 1) || !m_thread) return;
    QMetaObject::invokeMethod(m_worker, [this] { if (!m_calling) QThread::currentThread()->quit(); }, Qt::QueuedConnection);
    if (!m_thread->wait(STOP_MS)) return;                       /* never ended by force */
    delete m_worker;
    delete m_thread;
}
