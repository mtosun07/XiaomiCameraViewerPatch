/* What the user has put right in the definitions of the settings. A correction belongs to a property of a model and gives it
 * another meaning. It never adds a property or a value: what may be written is only what the files of the module list. */
#ifndef CORRECTIONS_H
#define CORRECTIONS_H
#include "models.h"
#include <QMap>

struct Correction {
    enum Kind {
        Meaning,                                                /* the name and the words below. If they are those of the definition, it says that this is right */
        Swap,                                                   /* the property and another one have each other's meaning */
        Useless, Unlisted                                       /* as in Setting */
    };
    Kind kind = Meaning;
    QString name;
    QVector<QPair<QString, qint64>> choices;                    /* numbers that are left out are no choices any more */
    bool inverted = false;
    QString with;                                               /* Swap: the other property */
    bool compared = false;                                      /* with the Mi Home app, every value in both directions; else set by hand */
    bool withCompared = false;                                  /* Swap: the same for the other property */
};

/* In settings.ini: correction/<model>/<property>. A line that cannot be used does not bring back the definition without a word,
 * because the user knows that this is wrong: the setting is locked. */
class Corrections {
public:
    explicit Corrections(const QHash<QString, Model> &models);
    const Model *model(const QString &name) const;              /* with the corrections; nullptr: not known */
    const Model *original(const QString &name) const;
    int count(const QString &model) const;                      /* without those that say that the definition is right */

    /* false: nothing was changed, because this cannot be. Properties are given as Setting::id(). */
    bool set(const QString &model, const QString &property, const Correction &c);
    bool keep(const QString &model, const QString &property);   /* Outdated: the correction is right for the new definition, too */
    bool remove(const QString &model, const QString &property);
    bool remove(const QString &model);

    struct News { QString model, name; };
    QVector<News> takeNews();                                   /* corrections that are part of the definition now; once */

private:
    typedef QMap<QString, QString> Lines;                       /* as in settings.ini, by the property */
    struct Entry { Model original, corrected; Lines lines; int count = 0; };
    static Entry applied(const Model &original, const Lines &lines, QStringList *news);
    void store(const QString &model, const Entry &e);

    QHash<QString, Entry> m_models;
    QVector<News> m_news;
};
#endif
