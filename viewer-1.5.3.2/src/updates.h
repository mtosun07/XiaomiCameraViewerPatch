/* When to look for a new version, what is known about one, and its download. Shows nothing, and asks nobody. */
#ifndef UPDATES_H
#define UPDATES_H
#include "install.h"
#include "net.h"
#include "update_info.h"
#include "version.h"
#include <QSet>
#include <windows.h>

/* In settings.ini, [update]: "check", "asked", "last" (the last attempt), "date" (of the newest information until now),
 * "told" (the versions that the user has been told about) and "installed" (by this one, for the next start). Nothing there can lead to another address or key. */
class Updates : public QObject {
public:
    Updates(const UpdateSource &source, QObject *parent, const QString &viewer = VIEWER_VERSION, const QString &patch = PATCH_VERSION);
    ~Updates() override { stop(); }

    enum Often { AtStart, Daily, Weekly, Off };                 /* no request goes out by itself with Off */
    Often often() const;
    void setOften(Often often);                                 /* the choice of the user */

    /* Before the first request the user is told about it, and that has to be answered. */
    bool noticeNeeded() const;
    void noticeShown() { m_noticed = true; }                    /* once in each start */
    void accept();                                              /* "OK": requests may go out */
    void windowClosed();                                        /* counts as an answer if the user has chosen there how often */

    void shown(const QDateTime &now);                           /* the main window is there */
    void step(const QDateTime &now);                            /* every few seconds */
    bool checkNow(const QDateTime &now);                        /* the user wants it, and knows what is sent. false: there is a request already */

    bool pressed(const QDateTime &now);                         /* the button that says that there is a new version: checks if nothing more is known about it yet. Not if the user has turned that off, or has not answered the notice */

    enum Check { NotChecked, Checking, Checked, NoConnection, NotSecure, NotReadable, NotVerified, NewFormat, OldInfo };
    Check check() const { return m_check; }                     /* the last one of this start */
    QDateTime lastCheck() const;                                /* also of an earlier start; UTC, or invalid */
    QDateTime infoDate() const;                                 /* the same for the date in the information */
    bool informed() const { return m_info.date.isValid(); }     /* there is information that can be used */
    UpdateOffers offers() const;                                /* what that has for this computer */

    bool available() const;                                     /* there is a later version. Until it is installed, also before the first check of a start */
    QVector<UpdateEntry> news() const;                          /* the offers that the user has not been told about */
    void told();                                                /* about all of them */

    /* The package stays in memory until it is complete and what was signed. Only then it is written. */
    enum Save { NothingSaved, Loading, Saved, SaveCancelled, SaveNoConnection, SaveNotSecure, SaveNotExpected, SaveNoSpace, SaveNotWritten,
        Installed, NotOffered, NotConfirmed, InstallAfterStart, NotInstalled };     /* only of install(). NotOffered: withdrawn meanwhile; NotConfirmed: it is not known whether it still is; InstallAfterStart: an earlier one is not in use yet */
    struct Download {
        Save state = NothingSaved;
        UpdateEntry entry;
        bool install = false;                                   /* libmiss.rec for this place, not the package */
        int size = 0, bytes = 0;                                /* of the file, and until now */
        QString file;                                           /* Saved: where it is; SaveNotWritten: the folder */
    };
    const Download &download() const { return m_download; }
    static bool ownDownloads();                                 /* false: the desktop belongs to another account of Windows, which cannot open the folder of this one. Then the user has to choose one */
    bool begin(const UpdateEntry &entry, const QString &folder = QString());     /* empty: the folder for downloads. false: there is one already */
    void cancel();

    /* The new module is put in the place of the one that is running, and is used from the next start. The information is
     * read once more before that, because the version may have been withdrawn. */
    void setPlace(const InstallPlace &place) { m_place = place; }
    bool canInstall(const UpdateEntry &entry) const;            /* only the module is another one, and this patch and this EXE are those that it is for */
    bool install(const UpdateEntry &entry, const QDateTime &now);       /* false: there is a download already, or it is not possible */
    const QString &installed() const { return m_installed; }    /* the patch that waits for the next start, or empty */
    bool broken() const { return m_broken; }                    /* the new module was taken away or changed, and the old one could not be put back. Without it the app does not start */
    QString installedBefore() const;                            /* the patch of this start, if it was installed in the one before and the user does not know yet that it runs */
    void installedTold();
    const InstallPlace &place() const { return m_place; }

    const QString &viewer() const { return m_viewer; }
    const QString &patch() const { return m_patch; }
    const QString &releases() const { return m_source.releases; }
    const QString &project() const { return m_source.project; }

    /* If the signed hash of the user agreement differs from the one in the module, it is read on the same queue (64 KB)
     * and compared with the hash. Until it is verified, the agreement cannot be accepted. */
    enum TermsState { TermsLocal, TermsNeeded, TermsLoading, TermsReady, TermsFailed };
    struct Terms {
        TermsState state = TermsLocal;
        QString text;                                           /* plain UTF-8 text when Local or Ready */
    };
    Terms terms(const UpdateEntry &entry, const QString &language, const QByteArray &embedded) const;
    bool loadTerms(const UpdateEntry &entry, const QString &language, const QByteArray &embedded);

    bool idle() const { return m_doing == Nothing; }            /* no request is on its way */
    int version() const { return m_version; }                   /* changes with everything that can be seen above */
    void stop();                                                /* nothing goes out or is written afterwards */

    static BOOL (WINAPI *writeFile)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);

private:
    enum Doing { Nothing, Checks, Loads, TermsLoad };
    bool asked() const;
    void look(const QDateTime &now, bool automatic, bool again);
    void checked(const Net::Answer &a, const QDateTime &now, bool again);
    void next(const QDateTime &now);
    void load();
    void put(const QByteArray &data);
    void keep();
    QString latest() const { return m_installed.isEmpty() ? m_patch : m_installed; }
    void loaded(const Net::Answer &a);
    void startTerms();
    void termsLoaded(const Net::Answer &a, const QByteArray &expected);
    void end(Save state, const QString &file = QString());

    const UpdateSource m_source;
    const QString m_viewer, m_patch;
    Net m_net;
    Doing m_doing = Nothing;
    bool m_noticed = false, m_chosen = false, m_looked = false;
    QDateTime m_shown, m_retry;                                 /* m_retry: of the check that had no connection */
    Check m_check = NotChecked;
    UpdateInfo m_info;
    Download m_download;
    QString m_folder, m_installed;
    InstallPlace m_place;
    mutable QByteArray m_exe;                                   /* SHA-256 of the EXE, once it is needed */
    bool m_confirmed = false, m_broken = false, m_damaged = false;
    QByteArray m_unseen;                                        /* what the SHA-256 of the new module should be, as long as it could not be opened */
    QDateTime m_asked;                                          /* when the user wanted the download */
    QMap<QByteArray, QString> m_termsCache;                     /* by SHA-256 */
    QSet<QByteArray> m_termsFailed;
    QString m_termsWantAddress;
    QByteArray m_termsWantHash, m_termsActiveHash;
    bool m_termsPending = false;
    int m_version = 0;
};
#endif
