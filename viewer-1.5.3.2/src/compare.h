/* Finds out what a setting of a camera really does by watching it while the user changes it in the Mi Home app.
 * Nothing here knows of windows, the cloud or settings.ini: it takes snapshots of all properties and says what to ask next
 * and what follows from them. */
#ifndef COMPARE_H
#define COMPARE_H
#include "corrections.h"
#include <QJsonValue>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

class Compare {
public:
    enum Outcome {
        Pending,                                                /* still asking steps */
        Right,                                                  /* every value matches the original definition */
        Different,                                              /* distinct values on this property, different from the original definition */
        Swap,                                                   /* this property never changed; another property of the same type did */
        Useless,                                                /* no property changed at all */
        UnlistedValue,                                          /* the camera gave a value that the definition does not list */
        Unclear                                                 /* several other properties changed, or the values do not fit */
    };
    enum StepState {
        Next,                                                   /* ask current() next */
        NoChange,                                               /* a change was expected and none was seen */
        RepeatPair,                                             /* two choices gave the same value; they are asked once more */
        Done                                                    /* all steps are over; result() has the outcome */
    };
    struct Entry {
        QVariant asked;                                         /* bool, choice word, qint64, or "HH:mm:ss" */
        bool missing = false;                                   /* the user said there is no such choice */
        bool changed = false;                                   /* at least one writable property changed at this step */
        QMap<QString, QJsonValue> snapshot;                     /* all properties after this step */
        QStringList changedIds;                                 /* writable properties that changed compared to the step before */
    };
    struct Result {
        Outcome outcome = Pending;
        QString property;                                       /* the property that was asked about */
        QString other;                                          /* Swap: the other property that changed instead */
        Correction correction;                                  /* without the final verification yet; see finalCorrection() */
        bool complete = false;                                  /* every choice saw a change, none was missing, and no two had to be repeated */
        QStringList alsoChanged;                                /* other writable properties that changed along with this one */
        QJsonValue unlisted = QJsonValue::Undefined;            /* UnlistedValue: the value that the camera gave */
        QString unlistedProperty;
        QMap<QString, QJsonValue> toRestore;                    /* every writable property that changed, with its initial value */
        QVariant expectedAfterRestore;                          /* what Mi Home should show after restoring; invalid if initial was in "other" */
        bool initialWasOther = false;                           /* the initial value of the effective property has no choice word */
    };

    Compare() = default;
    Compare(const Model &original, const Model &current, const QString &property, const QMap<QString, QJsonValue> &start);

    bool valid() const { return m_valid; }
    QString property() const { return m_property; }
    QString targetName() const { return m_targetName; }
    Setting::Type type() const { return m_type; }
    bool hasMissingOption() const { return m_type == Setting::Choice; }

    int stepNumber() const { return m_index + 1; }
    int stepCount() const { return m_queue.size(); }
    bool finished() const { return m_valid && m_index >= m_queue.size(); }
    QVariant current() const { return m_index < m_queue.size() ? m_queue[m_index] : QVariant(); }
    const QVector<Entry> &entries() const { return m_done; }
    const QMap<QString, QJsonValue> &startSnapshot() const { return m_start; }
    const QMap<QString, QJsonValue> &lastSnapshot() const { return m_last; }

    /* Whether two readings of the camera agree (ignoring card space numbers that change on their own). */
    static bool stable(const Model &original, const QMap<QString, QJsonValue> &a, const QMap<QString, QJsonValue> &b);

    /* Records a stable reading after the user made the current step in Mi Home.
     * If a change was expected and nothing changed, returns NoChange without advancing; call record() again after re-reading
     * or acceptNoChange() to move on. */
    StepState record(const QMap<QString, QJsonValue> &snapshot);
    /* The first step of a bool or a choice may be one without a change. It looks the same as a change that is still on its way. */
    bool firstUnchanged(const QMap<QString, QJsonValue> &snapshot) const;
    StepState acceptNoChange(const QMap<QString, QJsonValue> &snapshot);
    StepState markMissing();

    Result result() const { return m_result; }
    /* The properties to restore if the user cancels before the end: every writable property that differs from start. */
    QMap<QString, QJsonValue> changedFromStart() const;
    /* Checks the user's answer to "What does the Mi Home app show now?" after restoring.
     * Pass an invalid QVariant if the user chose "Something else". */
    bool verify(const QVariant &shown) const;
    /* The correction to pass to CameraSettings::correct(model, property(), ...). */
    Correction finalCorrection(bool verified) const;

    /* For the UI: choices offered in the final "What does Mi Home show now?" step. */
    QVector<QVariant> verificationOptions() const;

private:
    static bool isClosing(Setting::Type type, const QVariant &v);
    static QStringList changedProperties(const Model &original, const QMap<QString, QJsonValue> &a, const QMap<QString, QJsonValue> &b);
    static QString keyOf(const QVariant &v);
    StepState advance(const Entry &e);
    StepState finish();

    bool m_valid = false;
    Model m_original, m_current;
    QString m_property, m_targetName;
    Setting::Type m_type = Setting::Bool;
    QMap<QString, QJsonValue> m_start, m_last;
    QVector<QVariant> m_queue;
    QVector<QVariant> m_baseChoices;                            /* distinct choices asked (for verification UI and completeness) */
    int m_index = 0;
    QVector<Entry> m_done;
    QSet<QString> m_reasked;
    bool m_repeatedPair = false;
    Result m_result;
};
#endif
