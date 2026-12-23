/* The button "All cameras" in the title bar: connects or stops the cameras of the selected room. */
#ifndef ALL_CAMERAS_H
#define ALL_CAMERAS_H
#include "connect.h"
#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QToolButton>

class AllCameras : public QObject {
public:
    AllCameras(Connector *connector, QObject *parent);
    void addButton(QWidget *views);                             /* before that button of the app */

    void connectAll(const QStringList &ids, const QDateTime &now);
    void stopAll(const QStringList &ids, const QDateTime &now);         /* ends what they record, too */
    void touched(QWidget *w);                                   /* the user clicked there: a camera in it is theirs again */
    static int recording(const QStringList &ids);               /* how many of them do */
    void step(const QDateTime &now);                            /* twice a second until all is done, and a while longer after a stop */
    bool busy() const;
    QString text() const;                                       /* how far it is, or what came of it */

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    enum Outcome { Pending, Connected, Stopped, Offline, Asleep, NeedsPin, Paused, Unsupported, NoAnswer, NotStopped, Nothing };
    struct Item {
        QByteArray did;
        bool play;
        Outcome outcome;
        bool pressed;                                           /* the button of the app: Play, or the end of a recording */
        QDateTime since;                                        /* of the wait for the app */
        QDateTime watch;                                        /* until then it is stopped again if the app goes on connecting */
        int again;                                              /* how often that was done */
    };
    void begin(const QStringList &ids, bool play, const QDateTime &now);
    void stepStop(Item &i, const QDateTime &now);
    void stepWatch(Item &i, const QDateTime &now);
    void stepPlay(const QDateTime &now);
    void menu();
    void askStop(const QStringList &ids);
    void tell();

    Connector *m_connector;
    QVector<Item> m_items;                                      /* in the order of the room */
    QTimer m_timer, m_hide;
    QPointer<QToolButton> m_button;
    QPointer<QLabel> m_notice;
};
#endif
