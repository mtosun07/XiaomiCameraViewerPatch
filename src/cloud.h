/* Requests for the settings of a camera, sent by the app's own function. */
#ifndef CLOUD_H
#define CLOUD_H
#include <QAtomicInt>
#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QThread>
#include <functional>

/* The app signs, encrypts and sends. This class only gives it one of two paths and a JSON text, and gets a JSON
 * object back. It knows nothing of the account, and there is no path for actions, such as formatting the card. */
class Cloud : public QObject {
public:
    enum Request { Get, Set };
    struct Answer {
        bool sent = false;                                      /* false: the functions of the app are not the expected ones */
        bool answered = false;
        QJsonObject body;                                       /* all of it, with "code" and "result" */
    };
    typedef std::function<void(const Answer &)> Done;

    explicit Cloud(QObject *parent) : QObject(parent) {}
    ~Cloud() override { stop(); }
    static bool there();                                        /* the functions of the app are the expected ones */
    bool busy() const { return m_busy; }
    void send(Request request, const QJsonObject &body, const Done &done);     /* only while it is not busy; done is called on the thread of this object */
    void stop();                                                /* waits for the request that is on its way; nothing is sent afterwards */

private:
    QThread *m_thread = nullptr;
    QObject *m_worker = nullptr;                                /* lives on that thread */
    QAtomicInt m_stop;
    bool m_busy = false;
    bool m_calling = false;                                     /* only used on that thread */
};
#endif
