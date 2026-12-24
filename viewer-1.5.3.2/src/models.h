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
    QString name;
    int siid = 0, piid = 0;                                     /* service and property in the catalogue */
    Type type = Bool;
    bool readOnly = false;
    QVector<QPair<QString, qint64>> choices;                    /* in the order of the numbers */
    qint64 from = 0, to = 0;
    bool untested = false;
    bool doubt = false;                                         /* the catalogue contradicts itself, so the meaning of the numbers is not known */
    QVector<qint64> other;                                      /* numbers of the catalogue without a known meaning: never a choice */
    bool inverted = false;                                      /* a bool: what the camera calls true is off */

    QString id() const { return QString("%1.%2").arg(siid).arg(piid); }

    QVariant checked(const QVariant &value) const;              /* invalid if the setting cannot have it */
    QVariant fromCamera(const QJsonValue &value) const;         /* the same for what the camera calls it */
    QJsonValue toCamera(const QVariant &value) const;           /* undefined if the setting cannot have it */
    QVariant fromText(const QString &text) const;               /* the same for settings.ini */
    static QString toText(const QVariant &value) { return value.toString(); }
};

struct Model {
    QVector<Setting> settings;
    const Setting *find(const QString &name) const;
};

/* By the name of the model; without those that have a mistake. A setting of the second file is left out if the first one has its
 * name or its property for this model. */
QHash<QString, Model> models_read(const QJsonObject &file, const QJsonObject &untested = QJsonObject());

/* What a setting can be. Nothing else is taken from the second file. */
bool setting_can_be(const QString &name, Setting::Type type);
QStringList setting_words(const QString &name);                 /* of a choice */
#endif
