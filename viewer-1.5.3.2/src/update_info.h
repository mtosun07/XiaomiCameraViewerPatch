/* What updates.txt says about new versions: its signature, its fields, and which entry is for this computer. Knows
 * nothing of the network, the settings or a window. */
#ifndef UPDATE_INFO_H
#define UPDATE_INFO_H
#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

enum { INFO_LIMIT = 64 * 1024, PACKAGE_LIMIT = 16 * 1024 * 1024 };      /* bytes */

/* The latest patch for one version of the app. */
struct UpdateEntry {
    QString viewer, patch;                                      /* "1.5.3.2", "1.4.0" */
    int size = 0;                                               /* of the package */
    QByteArray sha256, module;                                  /* of the package, and of libmiss.rec in it: 32 bytes */
    QMap<QString, QByteArray> terms;                            /* by language, the SHA-256 of the user agreement; empty: not given */
    QMap<QString, QString> notes;                               /* by language, what is new; plain text; empty: not given */

    /* If only libmiss.rec is another one, that file alone can be put in place. */
    struct Direct {
        QString from;                                           /* the earliest patch for which that is so; empty: not given, or with something that this version does not know */
        int size = 0;                                           /* of libmiss.rec */
        QByteArray exe;                                         /* SHA-256 of the patched EXE that it is for */
    } direct;
};

struct UpdateInfo {
    QDateTime date;                                             /* UTC */
    QVector<UpdateEntry> entries;                               /* one for each version of the app */
};

/* From settings\update.json in the module. None of it can be changed in settings.ini. */
struct UpdateSource {
    struct Key { int number; QByteArray point; };               /* X and Y, 64 bytes */
    QString project, info, releases;                            /* addresses of the page of the project, of updates.txt and of the page with the releases; the first and the last are only shown */
    QStringList redirects;                                      /* hosts that the package may come from */
    QVector<Key> keys;
    bool valid = false;

    static UpdateSource from(const QJsonObject &file);
    QString packageName(const UpdateEntry &e) const;
    QString packageAddress(const UpdateEntry &e) const;
    QString moduleAddress(const UpdateEntry &e) const;          /* libmiss.rec as a file of its own */
    QString termsAddress(const UpdateEntry &e, const QString &language) const;     /* empty: there is no such language */

private:
    QString m_tag, m_package, m_download;                       /* %1 and %2 in the first two are the versions of the app and of the patch, in the third one the first two */
    QMap<QString, QString> m_terms;                             /* by language; %1 in them is the tag, %2 the version of the app */
};

enum InfoResult {
    InfoGood,
    InfoTooLarge,
    InfoNotVerified,                                            /* no signature, a wrong one, or none with a key that is known */
    InfoNewFormat,                                              /* a later version of the patch can read it */
    InfoInvalid,                                                /* signed, but not as it has to be: nothing of it is used */
    InfoOld                                                     /* older than one that was here before: it may be shown again by somebody else */
};

/* seen: the date of the newest one until now, or invalid. *info is only written if the result is InfoGood. */
InfoResult read_update_info(const QByteArray &file, const QVector<UpdateSource::Key> &keys, const QDateTime &seen, const QDateTime &now, UpdateInfo *info);
QDateTime update_date(const QString &text);                     /* "2026-12-30T18:00:00Z"; anything else is invalid */
QString update_date_text(const QDateTime &date);

int compare_versions(const QString &a, const QString &b);       /* number by number: below 0, 0, above 0 */

/* What can be offered: first a later patch for this version of the app, then the patch for the latest version of the app
 * that is later than this one. Never one that is the same or older. */
struct UpdateOffers {
    bool listed = false;                                        /* there is an entry for this version of the app */
    QVector<UpdateEntry> entries;
};
UpdateOffers update_offers(const UpdateInfo &info, const QString &viewer, const QString &patch);

QByteArray update_sha256(const QByteArray &data);               /* 32 bytes, or nothing if Windows cannot do it */
QByteArray update_sha256_file(const QString &path);             /* the same for a file, also if there is no room for all of it in memory */
#endif
