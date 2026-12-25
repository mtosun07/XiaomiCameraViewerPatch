/* Reads one file from the internet, with the functions of Windows. Nothing else in the module makes connections. */
#ifndef NET_H
#define NET_H
#include <QByteArray>
#include <QObject>
#include <QSharedPointer>
#include <QStringList>
#include <functional>

class QThread;
struct NetCall;

/* Only https on its usual port. The certificate is checked by Windows, and there is no way around that. Nothing about
 * the user, the computer or the version is sent, and neither cookies nor accounts are used. */
class Net : public QObject {
public:
    enum Error { None, Cancelled, BadAddress, NoConnection, NotSecure, TimedOut, BadStatus, Redirected, WrongSize, NoMemory };
    struct Request {
        QString address;
        int limit = 0;                                          /* bytes at most */
        int size = 0;                                           /* exactly as many, if that is known; then the limit does not count */
        int seconds = 0;                                        /* for all of it */
        QStringList redirects;                                  /* the hosts that it may be sent on to; "*.name": all below that name. Empty: to none */
    };
    struct Answer {
        Error error = None;
        int status = 0;                                         /* of HTTP, or 0 */
        unsigned code = 0;                                      /* of Windows, or 0 */
        QByteArray body;                                        /* complete, or empty after an error */
    };
    typedef std::function<void(const Answer &)> Done;
    typedef std::function<void(int)> Progress;                  /* bytes until now */

    explicit Net(QObject *parent) : QObject(parent) {}
    ~Net() override { stop(); }
    bool get(const Request &request, const Done &done, const Progress &progress = Progress());    /* false: it is busy or stopped, or there is no thread for it. Both are called on the thread of this object */
    bool busy() const { return !m_call.isNull(); }
    void cancel();                                              /* done is called with Cancelled, soon but not from here */
    void stop();                                                /* nothing is called or sent afterwards */

    static bool allowed(const QString &host, const QStringList &hosts);
    static bool split(const QString &address, QString *host, QString *path);    /* false: it is not one of those that are used here */

private:
    QThread *m_thread = nullptr;
    QObject *m_worker = nullptr;                                /* lives on that thread */
    QSharedPointer<NetCall> m_call;                             /* the one that is on its way */
    bool m_stopped = false;
};

#ifdef NET_TEST
/* For the tests: every host is this port of this computer, without TLS. */
extern int net_test_port;
extern QStringList net_test_hosts;                              /* those that were asked for */
#endif
#endif
