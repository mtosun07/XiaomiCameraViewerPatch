/* The settings of the camera models that are known, from settings/models.json. */
#ifndef MODELS_H
#define MODELS_H
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QPair>
#include <QString>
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

QHash<QString, Model> models_read(const QJsonObject &file);     /* by the name of the model; without those that have a mistake */
#endif
