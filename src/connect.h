/* Opens cameras in the app's main window, for downloads from cameras that are not playing. */
#ifndef CONNECT_H
#define CONNECT_H
#include "library.h"
#include <QAbstractButton>
#include <QDateTime>
#include <QObject>
#include <QWidget>

bool cell_id_of(const QWidget *w);              /* w is the cell of a camera in the main window */
QString cell_id(const QWidget *cell);           /* and that is the camera */
QString cell_model(const QWidget *cell);

enum CellState {                                /* the numbers of the app */
    CellReading = 1, CellStopped, CellSleeping, CellPlayFailed, CellPinWanted, CellAuthing, CellConnecting, CellStopping, CellWaiting,
    CellPlaying, CellOffline, CellUnattended = 13, CellUnsupported
};
QWidget *cell_find(const QByteArray &did);
int cell_state(const QWidget *cell);            /* 0: it was never shown */
QAbstractButton *cell_button(QWidget *cell, const char *name);      /* one of the app's, also in a cell that was never shown */

class Connector : public QObject {
public:
    enum State { Idle, Opening, Failed };
    enum Reason { NoReason, Offline, Asleep, NeedsPin, NoAnswer };

    Connector(Library *library, QObject *parent) : QObject(parent), m_library(library) {}
    bool open(const QByteArray &did, const QDateTime &now);     /* false: reason() tells why */
    void needed(const QByteArray &did) { m_items[did].left = false; }   /* the user wants something from a camera that is playing */
    void started(const QByteArray &did, const QDateTime &now);  /* the user has it played: it is not closed after a download */
    void stopped(const QByteArray &did, const QDateTime &now);  /* the user has it stopped: it is not opened again for the queue */
    State state(const QByteArray &did) const { return m_items.value(did).state; }
    Reason reason(const QByteArray &did) const { return m_items.value(did).reason; }
    void touched(QWidget *w, const QDateTime &now);                                   /* the user clicked there: a camera in it is theirs */
    void step(const QDateTime &now);                            /* every few seconds */
    QHash<QByteArray, Reason> blocked() const;                  /* cameras that could not be opened, although they are neither offline nor asleep; until they are connected */
    int version() const { return m_version; }

private:
    struct Item {
        State state = Idle;
        Reason reason = NoReason;
        Reason failed = NoReason;                               /* the last one; stays during another try */
        bool ours = false;                                      /* opened here, so it is closed here too */
        bool on = false;                                        /* connected at the last look */
        bool left = false;                                      /* stopped by the user: not opened again for the queue */
        QDateTime touched;
        QDateTime since;                                        /* of the state, or of the last download */
        QDateTime tried;
    };
    void close(const QByteArray &did);
    bool fail(Item &i, Reason r);

    Library *m_library;
    QHash<QByteArray, Item> m_items;
    int m_version = 0;
};
#endif
