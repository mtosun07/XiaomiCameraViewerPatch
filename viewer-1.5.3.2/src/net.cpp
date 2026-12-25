#include "net.h"
#include <windows.h>
#include <winhttp.h>
#include <QMutex>
#include <QThread>
#include <QVector>
#include <new>

#ifndef NET_STEP_MS
#define NET_STEP_MS 10000                                       /* to find the host, to connect, to send */
#define NET_DATA_MS 15000                                       /* without any data */
#endif
static const int CLOSE_MS = 5000, REDIRECTS = 3;
static const wchar_t AGENT[] = L"XiaomiCameraViewerPatch";

/* Newer than some versions of the Windows SDK. */
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x2000
#endif
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

#ifdef NET_TEST
int net_test_port;
QStringList net_test_hosts;
static HINTERNET openSession() { return WinHttpOpen(AGENT, WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC); }
static HINTERNET openHost(HINTERNET session, const QString &host) { net_test_hosts << host; return WinHttpConnect(session, L"127.0.0.1", INTERNET_PORT(net_test_port), 0); }
static const DWORD REQUEST_FLAGS = 0;
#else
static HINTERNET openSession()
{
    const HINTERNET h = WinHttpOpen(AGENT, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC);
    return h || GetLastError() != ERROR_INVALID_PARAMETER ? h : WinHttpOpen(AGENT, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC);    /* before Windows 8.1 */
}
static HINTERNET openHost(HINTERNET session, const QString &host) { return WinHttpConnect(session, reinterpret_cast<const wchar_t *>(host.utf16()), INTERNET_DEFAULT_HTTPS_PORT, 0); }
static const DWORD REQUEST_FLAGS = WINHTTP_FLAG_SECURE;
#endif

/* ---- addresses ---- */

bool Net::split(const QString &address, QString *host, QString *path)
{
    static const QString scheme = "https://";
    for (const QChar c : address) if (c.unicode() <= ' ' || c.unicode() >= 127 || c == '\\') return false;
    if (!address.startsWith(scheme, Qt::CaseInsensitive)) return false;
    int end = scheme.size();
    while (end < address.size() && !QString("/?#").contains(address[end])) end++;
    QString h = address.mid(scheme.size(), end - scheme.size()).toLower(), p = address.mid(end).section('#', 0, 0);
    if (h.endsWith(":443")) h.chop(4);
    if (h.isEmpty() || h.startsWith('.') || h.endsWith('.') || h.contains("..")) return false;
    for (const QChar c : h) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;     /* no user, no other port */
    *host = h;
    *path = p.startsWith('/') ? p : '/' + p;
    return true;
}

bool Net::allowed(const QString &host, const QStringList &hosts)
{
    for (const QString &h : hosts) if (h.startsWith("*.") ? host.size() > h.size() - 1 && host.endsWith(h.mid(1)) : host == h) return true;
    return false;
}

/* ---- one request, on the thread ---- */

/* What the functions of Windows tell about one handle, on threads of their own. They write into it until they have said
 * that the handle is closed, so it lives until then, even if nobody waits for that any more. */
class Channel {
public:
    static Channel *make()
    {
        Channel *c = new Channel;
        if (c->m_done && c->m_closed) return c;
        delete c;
        throw std::bad_alloc();
    }
    void release() { if (!InterlockedDecrement(&m_users)) delete this; }

    static void CALLBACK told(HINTERNET, DWORD_PTR context, DWORD what, void *with, DWORD size)
    {
        Channel *c = reinterpret_cast<Channel *>(context);
        if (!c) return;
        if (what == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE || what == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE) c->finish(0, 0);
        else if (what == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) c->finish(0, size);
        else if (what == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) c->finish(static_cast<WINHTTP_ASYNC_RESULT *>(with)->dwError, 0);
        else if (what == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) { SetEvent(c->m_closed); c->release(); }
    }
    void watched() { InterlockedIncrement(&m_users); }          /* from now on it is told when the handle is closed */
    void waitClosed() { WaitForSingleObject(m_closed, CLOSE_MS); }

    /* The step that was begun: 0, or an error of Windows. */
    DWORD wait(HANDLE cancel, DWORD ms)
    {
        const HANDLE h[2] = { cancel, m_done };
        const DWORD r = WaitForMultipleObjects(2, h, FALSE, ms);
        return r == WAIT_OBJECT_0 ? ERROR_CANCELLED : r == WAIT_OBJECT_0 + 1 ? m_error : ERROR_WINHTTP_TIMEOUT;
    }
    int bytes() const { return int(m_bytes); }
    char buffer[64 * 1024];

private:
    Channel() : m_done(CreateEventW(nullptr, FALSE, FALSE, nullptr)), m_closed(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~Channel()
    {
        if (m_done) CloseHandle(m_done);
        if (m_closed) CloseHandle(m_closed);
    }
    void finish(DWORD error, DWORD bytes) { m_error = error; m_bytes = bytes; SetEvent(m_done); }      /* there is only one step at a time */

    const HANDLE m_done, m_closed;
    DWORD m_error = 0, m_bytes = 0;
    volatile LONG m_users = 1;
};

class Handle {
public:
    explicit Handle(HINTERNET h) : m_h(h) {}
    ~Handle() { if (m_h) WinHttpCloseHandle(m_h); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    operator HINTERNET() const { return m_h; }

private:
    const HINTERNET m_h;
};

/* The request of one address. Its end waits until Windows has let go of it. */
class Exchange {
public:
    Exchange(HINTERNET connection, const QString &path) : m_channel(Channel::make())
    {
        m_h = WinHttpOpenRequest(connection, L"GET", reinterpret_cast<const wchar_t *>(path.utf16()), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, REQUEST_FLAGS);
        error = m_h ? 0 : GetLastError();
        if (!m_h) return;
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(m_channel);
        DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION, high = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
        const bool ok = WinHttpSetOption(m_h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off) && WinHttpSetOption(m_h, WINHTTP_OPTION_AUTOLOGON_POLICY, &high, sizeof high)
            && WinHttpSetTimeouts(m_h, NET_STEP_MS, NET_STEP_MS, NET_STEP_MS, NET_DATA_MS)
            && WinHttpSetOption(m_h, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context)
            && WinHttpSetStatusCallback(m_h, Channel::told, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        if (ok) { m_watched = true; m_channel->watched(); }
        else error = GetLastError();
    }
    ~Exchange()
    {
        if (m_h) WinHttpCloseHandle(m_h);
        if (m_watched) m_channel->waitClosed();
        m_channel->release();
    }
    Exchange(const Exchange &) = delete;
    Exchange &operator=(const Exchange &) = delete;

    DWORD error;                                                /* it could not be made */
    DWORD send(HANDLE cancel, DWORD ms) { return begun(WinHttpSendRequest(m_h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(m_channel)), cancel, ms); }
    DWORD receive(HANDLE cancel, DWORD ms) { return begun(WinHttpReceiveResponse(m_h, nullptr), cancel, ms); }
    DWORD read(HANDLE cancel, DWORD ms) { return begun(WinHttpReadData(m_h, m_channel->buffer, sizeof m_channel->buffer, nullptr), cancel, ms); }
    const char *data() const { return m_channel->buffer; }
    int bytes() const { return m_channel->bytes(); }
    QString header(DWORD which) const                           /* null: it is not there */
    {
        DWORD size = 0;
        WinHttpQueryHeaders(m_h, which, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return QString();
        QVector<wchar_t> b(int(size / sizeof(wchar_t)) + 1);
        if (!WinHttpQueryHeaders(m_h, which, WINHTTP_HEADER_NAME_BY_INDEX, b.data(), &size, WINHTTP_NO_HEADER_INDEX)) return QString();
        return QString::fromWCharArray(b.data(), int(size / sizeof(wchar_t)));
    }

private:
    DWORD begun(BOOL ok, HANDLE cancel, DWORD ms)
    {
        const DWORD e = ok ? 0 : GetLastError();
        return e && e != ERROR_IO_PENDING ? e : m_channel->wait(cancel, ms);
    }
    HINTERNET m_h;
    Channel *const m_channel;
    bool m_watched = false;
};

static Net::Error meaning(DWORD error)
{
    switch (error) {
    case ERROR_CANCELLED: return Net::Cancelled;
    case ERROR_WINHTTP_TIMEOUT: return Net::TimedOut;
    case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: return Net::NoMemory;
    case ERROR_WINHTTP_SECURE_FAILURE: case ERROR_WINHTTP_SECURE_CHANNEL_ERROR: case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: return Net::NotSecure;
    default: return Net::NoConnection;
    }
}

struct NetCall {
    NetCall(const Net::Request &r, const Net::Done &d, const Net::Progress &p) : request(r), done(d), progress(p), cancel(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~NetCall() { if (cancel) CloseHandle(cancel); }
    NetCall(const NetCall &) = delete;
    NetCall &operator=(const NetCall &) = delete;

    const Net::Request request;
    const Net::Done done;                                       /* only used on the thread of the object, like the next one */
    const Net::Progress progress;
    const HANDLE cancel;

    QMutex lock;
    Net *net = nullptr;                                         /* gone after stop(), under the lock */
    template <class F> void tell(F f) { QMutexLocker l(&lock); if (net) QMetaObject::invokeMethod(net, f, Qt::QueuedConnection); }
};

/* Every step has its own time, and all of them together have that of the request. */
static Net::Answer perform(const QSharedPointer<NetCall> &call)
{
    const Net::Request &r = call->request;
    Net::Answer a;
    const auto failed = [&a](DWORD e) { a.error = meaning(e); a.code = e; a.body = QByteArray(); return a; };
    const auto wrong = [&a](Net::Error e) { a.error = e; a.body = QByteArray(); return a; };
    const ULONGLONG until = GetTickCount64() + ULONGLONG(r.seconds) * 1000;
    const auto left = [until] { const ULONGLONG now = GetTickCount64(); return now < until ? DWORD(until - now) : 0; };
    const int most = r.size ? r.size : r.limit;

    QString host, path;
    if (!call->cancel) return failed(ERROR_NOT_ENOUGH_MEMORY);
    if (!Net::split(r.address, &host, &path)) return wrong(Net::BadAddress);
    const Handle session(openSession());
    if (!session) return failed(GetLastError());
    DWORD both = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3, one = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &both, sizeof both) && !WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &one, sizeof one)) return failed(GetLastError());

    for (int redirects = 0; ; redirects++) {
        if (WaitForSingleObject(call->cancel, 0) == WAIT_OBJECT_0) return failed(ERROR_CANCELLED);     /* before anything is sent */
        const Handle connection(openHost(session, host));
        if (!connection) return failed(GetLastError());
        Exchange x(connection, path);
        DWORD e = x.error;
        if (!e) e = x.send(call->cancel, left());
        if (!e) e = x.receive(call->cancel, left());
        if (e) return failed(e);
        a.status = x.header(WINHTTP_QUERY_STATUS_CODE).toInt();
        if (a.status == 301 || a.status == 302 || a.status == 303 || a.status == 307 || a.status == 308) {
            if (redirects == REDIRECTS || !Net::split(x.header(WINHTTP_QUERY_LOCATION), &host, &path) || !Net::allowed(host, r.redirects)) return wrong(Net::Redirected);
            continue;
        }
        if (a.status != 200) return wrong(Net::BadStatus);

        const QString said = x.header(WINHTTP_QUERY_CONTENT_LENGTH);
        bool number = true;
        const qulonglong length = said.isNull() ? 0 : said.toULongLong(&number);
        if (!number || length > qulonglong(most) || (r.size && !said.isNull() && length != qulonglong(r.size))) return wrong(Net::WrongSize);
        a.body.reserve(r.size ? r.size : int(length));
        for (;;) {
            e = x.read(call->cancel, left());
            if (e) return failed(e);
            if (!x.bytes()) break;
            if (x.bytes() > most - a.body.size()) return wrong(Net::WrongSize);
            a.body.append(x.data(), x.bytes());
            const int bytes = a.body.size();
            if (call->progress) call->tell([call, bytes] { if (WaitForSingleObject(call->cancel, 0) == WAIT_TIMEOUT) call->progress(bytes); });
        }
        if (!said.isNull() && a.body.size() != int(length)) return wrong(Net::NoConnection);    /* cut off */
        if (r.size && a.body.size() != r.size) return wrong(Net::WrongSize);
        return a;
    }
}

/* ---- the thread ---- */

bool Net::get(const Request &request, const Done &done, const Progress &progress)
{
    if (busy() || m_stopped) return false;
    if (!m_thread) {
        m_thread = new QThread;
        m_worker = new QObject;
        m_worker->moveToThread(m_thread);
        m_thread->start();
        if (!m_thread->isRunning()) {                           /* there was no memory for it */
            delete m_worker;
            delete m_thread;
            m_thread = nullptr;
            m_worker = nullptr;
            return false;
        }
    }
    const QSharedPointer<NetCall> call(new NetCall(request, done, progress));
    call->net = this;
    m_call = call;
    QMetaObject::invokeMethod(m_worker, [this, call] {
        Answer a;
        try { a = perform(call); }
        catch (const std::bad_alloc &) { a = Answer(); a.error = NoMemory; }       /* what is not caught here would end the whole app */
        call->tell([this, call, a] {
            Answer now = a;
            if (WaitForSingleObject(call->cancel, 0) == WAIT_OBJECT_0) { now = Answer(); now.error = Cancelled; }     /* it may have been complete already */
            m_call.reset();
            call->done(now);
        });
    }, Qt::QueuedConnection);
    return true;
}

void Net::cancel() { if (m_call) SetEvent(m_call->cancel); }

/* The thread is never ended by force. If Windows does not let go of the request, both are left as they are. */
void Net::stop()
{
    m_stopped = true;
    if (m_call) {
        { QMutexLocker l(&m_call->lock); m_call->net = nullptr; }
        cancel();
        m_call.reset();
    }
    if (!m_thread) return;
    QThread *const t = m_thread;
    QObject *const w = m_worker;
    m_thread = nullptr;
    m_worker = nullptr;
    t->quit();
    if (!t->wait(CLOSE_MS)) return;
    delete w;
    delete t;
}
