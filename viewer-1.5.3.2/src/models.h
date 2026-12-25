/* The settings of the camera models that are known: those in settings/models.json were compared with real cameras, those in
 * settings/untested.json come from the public catalogue and were not. */
#ifndef MODELS_H
#define MODELS_H
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

/* A value is a bool, a word such as "auto" (a choice), a qlonglong, or a time "HH:mm:ss". The numbers that stand for the
 * words differ from model to model, so they are used in requests only. */
struct Setting {
    enum Type { Bool, Choice, Number, Time };
    enum Standing { Tested, Compared, Untested };               /* with real cameras; by the user with the Mi Home app; not at all */
    enum Lock {                                                 /* why it can only be read, although the camera would take a value */
        Free,
        Doubtful,                                               /* it has to be compared with the Mi Home app first */
        Useless, Unlisted,                                      /* the user says: it does nothing; it is none of the known settings */
        Invalid,                                                /* there is a correction, but it cannot be used */
        Clash,                                                  /* two corrections, or one and the definition, give the same name */
        Outdated                                                /* the definition is another one since the correction was made */
    };
    QString name;                                               /* no two settings of a model have the same */
    QString origin;                                             /* the name in the file; differs from the other one only because of a correction */
    int siid = 0, piid = 0;                                     /* service and property in the catalogue */
    Type type = Bool;
    bool readOnly = false;
    QVector<QPair<QString, qint64>> choices;                    /* in the order of the numbers */
    qint64 from = 0, to = 0;
    bool untested = false;                                      /* it comes from the second file */
    bool doubt = false;                                         /* the catalogue contradicts itself, so the meaning of the numbers is not known */
    QVector<qint64> other;                                      /* numbers of the catalogue without a known meaning: never a choice */
    bool inverted = false;                                      /* a bool: what the camera calls true is off */

    Standing standing = Tested;                                 /* of what is here, with the correction */
    bool corrected = false;                                     /* the user has given it another meaning */
    Lock lock = Free;

    bool writable() const { return !readOnly && lock == Free; }
    bool obscure() const { return lock != Free && lock != Useless && lock != Unlisted; }     /* a value is shown as the camera calls it: its meaning may be wrong */
    bool plain() const { return standing == Tested && !corrected && lock == Free; }          /* as in the first file */
    bool compareFirst() const { return standing == Untested && (doubt || name == "card_recording" || origin == "card_recording"); }     /* a wrong number would stop the recording, and nobody would notice */
    bool recorded() const { return corrected || standing == Compared || (lock != Free && lock != Doubtful); }       /* there is a line of the user about it, which can be taken back */
    bool same(const Setting &s) const                           /* the user sees no difference */
    {
        return name == s.name && choices == s.choices && inverted == s.inverted && standing == s.standing && lock == s.lock && corrected == s.corrected;
    }
    QString id() const { return QString("%1.%2").arg(siid).arg(piid); }

    QVariant checked(const QVariant &value) const;              /* invalid if the setting cannot have it */
    QVariant fromCamera(const QJsonValue &value) const;         /* the same for what the camera calls it */
    QJsonValue toCamera(const QVariant &value) const;           /* undefined if the setting cannot have it */
    QVariant fromText(const QString &text) const;               /* the same for settings.ini */
    static QString toText(const QVariant &value) { return value.toString(); }

    /* What the camera sends, whatever it means: "true", "3" or "08:30:15". */
    bool lists(const QJsonValue &raw) const;                    /* the definition has this value, with or without a meaning */
    static QString rawText(const QJsonValue &raw);
    QJsonValue fromRawText(const QString &text) const;          /* undefined if the definition does not have it */
};

struct Model {
    QVector<Setting> settings;
    const Setting *find(const QString &name) const;
    const Setting *property(const QString &id) const;
};

/* By the name of the model; without those that have a mistake. A setting of the second file is left out if the first one has its
 * name or its property for this model. */
QHash<QString, Model> models_read(const QJsonObject &file, const QJsonObject &untested = QJsonObject());

/* What a setting can be. Nothing else is taken from the second file. */
bool setting_can_be(const QString &name, Setting::Type type);
QStringList setting_names(Setting::Type type);                  /* correctable names of this type */
QStringList setting_words(const QString &name);                 /* of a choice */
#endif
