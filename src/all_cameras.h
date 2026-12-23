/* The button "All cameras" in the title bar: connects, stops or records the cameras of the selected room. */
#ifndef ALL_CAMERAS_H
#define ALL_CAMERAS_H
#include "connect.h"
#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <functional>

class AllCameras : public QObject {
public:
    AllCameras(Connector *connector, QObject *parent);
    void addButton(QWidget *views);                             /* before that button of the app */

    std::function<void()> openSettings;                         /* for the entry "Camera settings"; without it there is none */
    bool say(const QString &text);                              /* something else, at the same place; false: not possible now */

    void connectAll(const QStringList &ids, const QDateTime &now);
    void stopAll(const QStringList &ids, const QDateTime &now);         /* ends what they record, too */
    void touched(QWidget *w);                                   /* the user clicked there: a camera in it is theirs again */
    void recordAll(const QStringList &ids, const QDateTime &now);       /* connects them first, if necessary */
    void endAll(const QStringList &ids, const QDateTime &now);          /* ends what they record; they stay connected */
    static int recording(const QStringList &ids);               /* how many of them do */
    void showRecording();                                       /* beside the button: how many do, in all rooms, by whomever they were started */
    void step(const QDateTime &now);                            /* twice a second until all is done, and a while longer after a stop */
    bool busy() const;
    QString text() const;                                       /* how far it is, or what came of it */

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    enum Wish { Play, Stop, Record, End };
    enum Outcome { Pending, Connected, Recording, Stopped, Ended, Offline, Asleep, NeedsPin, Paused, Unsupported, NoAnswer, NotRecorded, NotStopped, Nothing };
    struct Item {
        QByteArray did;
        Wish wish;
        Outcome outcome;
        bool pressed;                                           /* the button of the app: Play, or the end of a recording */
        bool resumed;                                           /* the button "Continue" was pressed: the app had paused it */
        QDateTime since;                                        /* of the wait for the app */
        QDateTime plays;                                        /* since then, but it does not record yet */
        QDateTime watch;                                        /* until then it is stopped again if the app goes on connecting */
        int again;                                              /* how often that was done */
    };
    void begin(const QStringList &ids, Wish wish, const QDateTime &now);
    static bool connects(const Item &i) { return i.wish == Play || i.wish == Record; }
    void stepStop(Item &i, const QDateTime &now);
    void stepWatch(Item &i, const QDateTime &now);
    void stepEnd(Item &i);
    void stepPlay(const QDateTime &now);
    void resume(QAbstractButton *button);
    void stepRecord(Item &i, QWidget *cell, const QDateTime &now);
    void menu();
    void askStop(const QStringList &ids);
    void tell();
    bool show(const QString &text);

    Connector *m_connector;
    QVector<Item> m_items;                                      /* in the order of the room */
    Wish m_wish = Play;                                         /* the last one */
    bool m_resuming = false;                                    /* the app asks the cloud, in an event loop of its own */
    QTimer m_timer, m_hide;
    QPointer<QToolButton> m_button;
    QPointer<QLabel> m_notice, m_count;
};
#endif
