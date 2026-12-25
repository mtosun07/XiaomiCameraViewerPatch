/* The settings of the cameras: what is known of them, and what the user wants changed. A change waits until the camera is
 * online, also over restarts of the app, and counts as applied once the camera has been asked for it again.
 *
 * A setting that was not compared with any camera (Setting::Untested) can only be tried: its change does not wait, is sent once and
 * is never repeated. Before that the value that the camera has is stored on the disk, as the camera calls it, so that the user can
 * go back to it whatever the setting turns out to be. */
#ifndef CAMERA_SETTINGS_H
#define CAMERA_SETTINGS_H
#include "cloud.h"
#include "corrections.h"
#include <QByteArray>
#include <QDateTime>
#include <QMap>
#include <QSet>

class CameraSettings : public QObject {
public:
    enum Reach { Gone, Unclear, Offline, Online };              /* Gone: the app has no such camera now; Unclear: it still finds out */
    enum State { Settled, Waiting, Sending, Failed };           /* Sending: also until the camera was asked again */
    enum Problem {                                              /* stored as numbers */
        NoProblem, Refused, NoAnswer,
        NotTaken,                                               /* accepted, but the camera has another value */
        /* only for a trial, and never stored: */
        NotRead,                                                /* the value that the camera has is not known, so there would be no way back */
        NotStored,                                              /* it could not be written to the disk */
        Unreachable                                             /* the camera went offline or away */
    };
    struct Known {
        QVariant value;                                         /* invalid: it was never read, or what the camera has is not known here */
        QDateTime read;
        QJsonValue raw = QJsonValue::Undefined;                 /* what the camera has sent. For a setting of models.json only if it has a meaning */
        int code = 0;                                           /* the camera did not give it at the last look, and this is why. Not for a setting of models.json */
    };
    struct Change { QVariant value; State state = Settled; Problem problem = NoProblem; int code = 0; };     /* value: that the user wants; the problem of the last try, and the number that came with it */
    struct Applied { QByteArray did; QString name; QVariant value; };
    struct Trial {
        enum State {
            None, Running,
            Done,                                               /* the camera has the value; what it means is another question */
            Failed,
            Unfinished                                          /* the app ended or the camera went away before its end */
        };
        State state = None;
        bool back = false;                                      /* this is about the way back to the old value */
        QJsonValue before = QJsonValue::Undefined;              /* as the camera calls it, before the first trial; undefined: nothing was written */
        QJsonValue tried = QJsonValue::Undefined;
        Problem problem = NoProblem;
        int code = 0;
        QStringList also;                                       /* names of other settings that have changed with it */
        bool off = false;                                       /* the camera has stopped filming after it */
        bool recording = false;                                 /* the recording to the card has changed with it */
        int seconds = -1;                                       /* until the old value is written again without being asked for; -1: never */
    };

    struct Restore {
        enum State { None, Running, Done, Failed };
        State state = None;
        Problem problem = NoProblem;
        int code = 0;
    };

    CameraSettings(const QJsonObject &models, QObject *parent, const QJsonObject &untested = QJsonObject());
    bool available() const { return !m_off && Cloud::there(); } /* false: not the version of the app that this was made for */
    const Model *model(const QByteArray &did) const;            /* nullptr: there are no settings for this model, or no such camera */
    static Reach reach(const QByteArray &did);

    bool read(const QByteArray &did);                           /* asks the camera for all of its settings; false: that is not possible now */
    bool reading(const QByteArray &did) const { return m_reads.contains(did) || (m_sent == All && m_did == did); }
    int readCount(const QByteArray &did) const { return m_items.value(did).readCount; }
    bool readSucceeded(const QByteArray &did) const { return m_items.value(did).readOk; }
    QMap<QString, QJsonValue> snapshot(const QByteArray &did);  /* raw values by property id, of the last reading only; without those that it did not give */
    Known known(const QByteArray &did, const QString &name);
    Change change(const QByteArray &did, const QString &name);

    bool want(const QByteArray &did, const QString &name, const QVariant &value);      /* takes the place of an earlier wish; false: the setting does not have this value or cannot be changed */
    void cancel(const QByteArray &did, const QString &name);    /* what is on its way is not taken back */
    void cancel(const QByteArray &did);

    /* want() begins a trial for a setting that was not compared. It is refused if the camera is not online, if its value was not read
     * or not understood, if another trial is under way, or if the user has not been told what an untested model is. */
    Trial trial(const QByteArray &did, const QString &name);
    bool trying(const QByteArray &did);                         /* nothing else should be changed now, or it is not clear what did what */
    bool tried(const QByteArray &did);                          /* there is an old value that the user has not decided about */
    bool goBack(const QByteArray &did, const QString &name);    /* writes the old value, once; it is forgotten when the camera has it. false: not possible now */
    bool keep(const QByteArray &did, const QString &name);      /* the user wants the new value: the old one is forgotten */
    bool risky(const QByteArray &did, const QString &name);     /* the user is to be asked first: the camera may stop filming or recording */
    QVector<QByteArray> takeUnfinished();                       /* cameras with a trial or a comparison that has no end; since the last call */
    bool settling(const QByteArray &did) const;                 /* a change was sent a moment ago, and the camera may still take its value: what was read is not what it stays with */
    bool beginCompare(const QByteArray &did, const QString &property);  /* stores the starting snapshot in before (keeping existing ones) and stops auto-undo; false also while settling() */
    void endCompare(const QByteArray &did, bool settled = true);        /* removes untouched before lines and exposes any remaining changed ones; settled: nothing can have changed since the last reading */
    bool restore(const QByteArray &did, const QMap<QString, QJsonValue> &values);  /* writes old raw values of all changed properties and reads them back */
    Restore restoreState(const QByteArray &did);
    void noteUnlisted(const QByteArray &did, const QString &property, const QJsonValue &value);  /* for the report: value seen during comparison that is not in the definition */
    QJsonValue unlisted(const QByteArray &did, const QString &property) const;
    static bool understood(const QString &model);               /* the user knows that nobody has compared these settings */
    void understand(const QString &model);
    QVector<Applied> takeApplied();                             /* since the last call */

    /* Corrections, for all cameras of a model; see Corrections. What was known of the settings that get another meaning is read
     * again, and changes of them that wait are dropped. */
    const Corrections &corrections() const { return m_models; }
    bool correct(const QString &model, const QString &property, const Correction &c);
    bool keepCorrection(const QString &model, const QString &property);
    bool uncorrect(const QString &model, const QString &property = QString());     /* no property: all of them */
    QVector<Corrections::News> takeCorrected() { return m_models.takeNews(); }
    struct Dropped { QByteArray did; QString name; };
    QVector<Dropped> takeDropped();                             /* changes that were dropped; since the last call */

    void step();                                                /* every few seconds */
    void stop() { m_cloud.stop(); }                             /* before the app ends */
    bool busy() const { return m_sent != Nothing; }             /* a request is on its way */
    int version() const { return m_version; }                   /* changes with everything above */
    static QDateTime (*clock)();

private:
    enum Kind { Nothing, All, Some, Write, Try, RestoreWrite }; /* All and Some are read; Try and RestoreWrite write raw values */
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
    struct Attempt {                                            /* the trials of a property, from the first one until the user decides */
        Trial::State state = Trial::None;
        bool back = false;
        QJsonValue before = QJsonValue::Undefined, tried = QJsonValue::Undefined;
        bool sent = false;                                      /* perhaps: this is stored before the request */
        bool unsure = false;                                    /* from the file and not sent: only of interest if the camera has another value */
        Problem problem = NoProblem;
        int code = 0;
        QStringList also;                                       /* properties */
        bool off = false, recording = false;
        bool slept = false;                                     /* the camera was asleep before */
        QDateTime until;                                        /* then the old value is written; invalid: never */
        QDateTime watched;                                      /* until then the camera may still turn itself off because of it */
    };
    struct Run {                                                /* the trial that is under way */
        enum Step { First, Send, Look };                        /* read all; write; read all again */
        int number = 0;                                         /* 0: there is none */
        QString property;
        QJsonValue value;
        bool back = false;
        Step step = First;
        QMap<QString, QJsonValue> start;                        /* what all properties had before */
        QSet<QString> ours;                                     /* that are changed by the user at the same time */
        QJsonValue now = QJsonValue::Undefined;
        int looks = 0;
        Problem problem = NoProblem;                            /* of the write request */
        int code = 0;
        QDateTime due;
    };
    struct RestoreRun {
        enum Step { Send, Look };
        int number = 0;                                         /* 0: none */
        QMap<QString, QJsonValue> values;
        Step step = Send;
        int looks = 0;
        Restore::State state = Restore::None;
        Problem problem = NoProblem;
        int code = 0;
        QDateTime due;
    };
    struct Item {
        bool loaded = false;
        QString model;
        bool offline = false;                                   /* at the last look */
        int readCount = 0;
        bool readOk = false;
        QMap<QString, Known> known;
        QMap<QString, QJsonValue> last;                         /* what the last reading gave, by the property. known can be older */
        QMap<QString, Wish> wishes;
        QMap<QString, QDateTime> checks;                        /* settings to be read again, and when */
        QMap<QString, QDateTime> arriving;                      /* settings that were sent and not seen since then: until when the camera may still take them, also after a request without an answer or a change that was cancelled */
        QMap<QString, Attempt> attempts;                        /* by the property */
        bool unread = false;                                    /* the app ended in a comparison, and it is not known yet whether the camera has the old values */
        bool told = false;                                      /* takeUnfinished() has this camera, or had it in this start */
        int asked = 0;                                          /* how often it was read because of that */
        QDateTime ask;                                          /* not again before this; invalid: now */
        Run run;
        bool comparing = false;
        QSet<QString> compareAdded;                             /* before lines added by beginCompare(), to clean up if unchanged */
        QDateTime late;                                         /* after a comparison, also one of an earlier start: until then a change can still arrive; invalid: no */
        RestoreRun restore;
        QMap<QString, QJsonValue> unlisted;                     /* by property id, only in memory for the report */
        bool split = false;                                     /* the camera refuses a request for all settings, but not one for each service */
    };
    struct Result { bool there = false; int code = 0; QJsonValue value; };
    Item *item(const QByteArray &did);                          /* read from settings.ini once the model is known; nullptr before that */
    void next();
    void send(const QByteArray &did, const QJsonArray &params, Kind kind);
    void readAll(const QByteArray &did, int run, int restore = 0);
    void readPart(const QByteArray &did);
    bool sendWrite(const QByteArray &did, const Item &i);
    bool sendCheck(const QByteArray &did, const Item &i);
    void request(Kind kind, const QByteArray &did, const QMap<QString, QVariant> &values);      /* values: only used for Write */
    void answered(const Cloud::Answer &a);
    void written(Item &i, const QMap<QString, Result> &results, Problem problem, int code);
    void readAgain(const Model &m, Item &i, const QMap<QString, Result> &results, Problem problem, int code);
    void failed(Wish &w, Problem problem, int code);
    void store(const QByteArray &did, const QString &name, const Wish &w);
    void forget(const QByteArray &did, const QString &name);
    void know(const QByteArray &did, Item &i, const Setting &s, const Known &k);
    void redefine(const QString &model, const Model &before);
    bool tryOut(const QByteArray &did, Item &i, const Setting &s, const QVariant &value);
    void begin(Item &i, const QString &property, const QJsonValue &value, bool back);
    bool sendTry(const QByteArray &did, Item &i);
    bool sendRestore(const QByteArray &did, Item &i);
    void looked(const QByteArray &did, Item &i, const QMap<QString, Result> &results, Problem problem, int code);
    void restoredLook(const QByteArray &did, Item &i, const QMap<QString, Result> &results, Problem problem, int code);
    void end(const QByteArray &did, Item &i, Trial::State state, Problem problem, int code);
    void watch(const QByteArray &did, Item &i, Reach r);
    bool note(const QByteArray &did, const QString &property, const Attempt &a);
    void drop(const QByteArray &did, Item &i, const QString &property);

    Corrections m_models;
    QHash<QString, int> m_revisions;                            /* of the definitions of the models, since the start */
    QMap<QByteArray, Item> m_items;
    QList<QByteArray> m_reads;
    QVector<Applied> m_applied;
    QVector<Dropped> m_dropped;
    QVector<QByteArray> m_unfinished;
    int m_number = 0;                                           /* of the last trial */
    Cloud m_cloud;
    bool m_off = false;                                         /* the functions of the app are not the expected ones */
    int m_version = 0;
    /* the request that is on its way */
    Kind m_sent = Nothing;
    QByteArray m_did;
    QMap<QString, QVariant> m_values;
    QString m_name;                                             /* of the model */
    Model m_model;                                              /* as it was when the request was made: the answer is about this one */
    int m_revision = 0;
    int m_run = 0;                                              /* the trial that it is for; 0: none */
    int m_restore = 0;                                          /* the restore that it is for; 0: none */
    int m_service = 0;                                          /* All: it asked only for this one; 0: for everything */
    QList<int> m_services;                                      /* All: those that are still to be asked for */
    bool m_some = false;                                        /* All: at least one service has answered */
    QMap<QString, Result> m_results;                            /* All: of the requests before it */
};
#endif
