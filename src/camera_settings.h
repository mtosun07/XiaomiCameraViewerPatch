/* The settings of the cameras: what is known of them, and what the user wants changed. A change waits until the camera is
 * online, also over restarts of the app, and counts as applied once the camera has been asked for it again. */
#ifndef CAMERA_SETTINGS_H
#define CAMERA_SETTINGS_H
#include "cloud.h"
#include "models.h"
#include <QByteArray>
#include <QDateTime>
#include <QMap>

class CameraSettings : public QObject {
public:
    enum Reach { Gone, Unclear, Offline, Online };              /* Gone: the app has no such camera now; Unclear: it still finds out */
    enum State { Settled, Waiting, Sending, Failed };           /* Sending: also until the camera was asked again */
    enum Problem { NoProblem, Refused, NoAnswer, NotTaken };    /* stored as numbers. NotTaken: accepted, but the camera has another value */
    struct Known { QVariant value; QDateTime read; };           /* invalid: it was never read */
    struct Change { QVariant value; State state = Settled; Problem problem = NoProblem; int code = 0; };     /* value: that the user wants; the problem of the last try, and the number that came with it */
    struct Applied { QByteArray did; QString name; QVariant value; };

    CameraSettings(const QJsonObject &models, QObject *parent);
    bool available() const { return !m_off && Cloud::there(); } /* false: not the version of the app that this was made for */
    const Model *model(const QByteArray &did) const;            /* nullptr: there are no settings for this model, or no such camera */
    static Reach reach(const QByteArray &did);

    bool read(const QByteArray &did);                           /* asks the camera for all of its settings; false: that is not possible now */
    bool reading(const QByteArray &did) const { return m_reads.contains(did) || (m_sent == All && m_did == did); }
    Known known(const QByteArray &did, const QString &name);
    Change change(const QByteArray &did, const QString &name);

    bool want(const QByteArray &did, const QString &name, const QVariant &value);      /* takes the place of an earlier wish; false: the setting does not have this value or cannot be changed */
    void cancel(const QByteArray &did, const QString &name);    /* what is on its way is not taken back */
    void cancel(const QByteArray &did);
    QVector<Applied> takeApplied();                             /* since the last call */

    void step();                                                /* every few seconds */
    void stop() { m_cloud.stop(); }                             /* before the app ends */
    bool busy() const { return m_sent != Nothing; }             /* a request is on its way */
    int version() const { return m_version; }                   /* changes with everything above */
    static QDateTime (*clock)();

private:
    enum Kind { Nothing, All, Some, Write };                    /* All and Some are read */
    struct Wish {
        QVariant value;
        bool accepted = false;                                  /* by the cloud: the camera is to be asked again */
        bool failed = false;
        int tries = 0;
        int looks = 0;                                          /* how often the camera still had another value after this try */
        Problem problem = NoProblem;
        int code = 0;
        QDateTime due;                                          /* invalid: now */
    };
    struct Item {
        bool loaded = false;
        bool offline = false;                                   /* at the last look */
        QMap<QString, Known> known;
        QMap<QString, Wish> wishes;
        QMap<QString, QDateTime> checks;                        /* settings to be read again, and when */
    };
    struct Result { bool there = false; int code = 0; QJsonValue value; };
    Item *item(const QByteArray &did);                          /* read from settings.ini once the model is known; nullptr before that */
    void next();
    bool sendWrite(const QByteArray &did, const Item &i);
    bool sendCheck(const QByteArray &did, const Item &i);
    void request(Kind kind, const QByteArray &did, const QMap<QString, QVariant> &values);      /* values: only used for Write */
    void answered(const Cloud::Answer &a);
    void written(Item &i, const QMap<QString, Result> &results, Problem problem, int code);
    void readAgain(const Model &m, Item &i, const QMap<QString, Result> &results, Problem problem, int code);
    void failed(Wish &w, Problem problem, int code);
    void store(const QByteArray &did, const QString &name, const Wish &w);
    void forget(const QByteArray &did, const QString &name);

    QHash<QString, Model> m_models;
    QMap<QByteArray, Item> m_items;
    QList<QByteArray> m_reads;
    QVector<Applied> m_applied;
    Cloud m_cloud;
    bool m_off = false;                                         /* the functions of the app are not the expected ones */
    int m_version = 0;
    /* the request that is on its way */
    Kind m_sent = Nothing;
    QByteArray m_did;
    QMap<QString, QVariant> m_values;
};
#endif
