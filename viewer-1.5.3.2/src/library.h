/* Where recordings are saved, which ones are there already, and the automatic downloads. */
#ifndef LIBRARY_H
#define LIBRARY_H
#include "download.h"
#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QPair>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QTime>
#include <QVector>

QSettings &settings();
QString offsetText(const QDateTime &t);                     /* from UTC: "+0300" */
QString fileId(const QByteArray &did);                      /* the camera ID at the end of file names */
DWORD flushFile(const QString &path);                       /* onto the disk; an error of Windows, or 0 */
int fatEntries(const QString &name);                        /* that a file takes in a folder of a FAT drive */
QString nativePath(const QString &path);                    /* for functions of Windows, also when it is long. There is room for more at the end of the name */

enum AutoMode { AutoOff, AutoAlways, AutoDaily };

typedef QPair<QByteArray, DWORD> ClipKey;   /* camera ID, start time */

/* Recordings can be joined into one video: those of an hour, a day... None is ever split. */
enum JoinPeriod { JoinNone, JoinHour, JoinDay, JoinMonth, JoinMinutes, JoinAll, JoinLength };   /* stored as numbers. JoinLength: as many as fit in LENGTH_MINUTES */
enum { LENGTH_MINUTES = 60 };
struct JoinChoice { JoinPeriod period; int minutes; };      /* minutes: for JoinMinutes */
inline bool operator==(const JoinChoice &a, const JoinChoice &b) { return a.period == b.period && (a.period != JoinMinutes || a.minutes == b.minutes); }

/* What comes of a selection: the clips that go into joined videos, the number of videos, the length of the longest, and the clips that stay alone. */
struct JoinPlan { int clips, videos; qint64 seconds; int alone; };

/* An SD card in a card reader. */
struct CardClip { DWORD start; qint64 size; QString file; qint64 head, at; };     /* size: here; head, at: if the file has many recordings, see mp4_cut(), or 0 */
struct Card { QString folder; QVector<CardClip> clips; int others, error; };    /* others: videos of another kind; error: of Windows, and there are no clips then */
enum CardOwner { CardUnknown, CardMatches, CardDiffers };

/* Why the downloads need the user, although the window may be closed. */
struct Trouble {
    int paused;                                             /* as dl_paused(), with something in the queue */
    QString folder;                                         /* it cannot be used */
    QVector<dl_job> failed;                                 /* the latest one first */
    int join, exported, missing;                            /* joined videos that were not written: errors of Windows, and recordings that did not come */
    QVector<QByteArray> cameras;                            /* they do not open, and something waits for them */
    bool any() const { return paused || !folder.isEmpty() || !failed.isEmpty() || join || exported || missing || !cameras.isEmpty(); }
};

struct JoinClip { QString file; dl_clip clip; bool inside; };   /* inside: the file is a joined video that has the clip */
class ImportThread;
class JoinThread;

class Library {
public:
    ~Library();
    QString folder() const;
    void setFolder(const QString &path);                    /* also for what is still in the queue */
    bool oneFolder() const;                                 /* for all recordings of a camera, instead of one for each day */
    void setOneFolder(bool on);                             /* what is here stays in its place and is still known */
    static int folderEntries;                               /* on a drive with the FAT file system another folder begins then: 15,000 files of 4 entries */
    static QString (*fileSystem)(const QString &folder);

    QVector<dl_camera> cameras() const;                     /* by name; also those that were not connected yet */
    void setKnown(const QVector<dl_camera> &c) { m_known = c; }
    QVector<dl_camera> pastCameras();                       /* there are recordings of them in the folder, but the app does not show them any more */
    void removePast(const QByteArray &did);                 /* from the list above; the files stay */
    QVector<dl_clip> clips(const QByteArray &did) const;    /* oldest first */
    QVector<dl_clip> recordings(const dl_camera &c, QSet<DWORD> *unlisted);     /* the same with those that are here but not in the camera's list; their length is 0 */
    int recordingCount(const dl_camera &c);                 /* as recordings().size(), cached until the list or saved files change */
    struct Offsets { qint64 day; bool same; int offset; int at(DWORD start); };     /* from UTC, for many clips in order; begins with day -1 */
    static bool inHours(const dl_clip &clip, const QTime &from, const QTime &to, Offsets &offsets);     /* some of it was recorded then, on any day; over midnight if to is earlier */
    static bool inPeriod(const dl_clip &clip, const QDateTime &from, const QDateTime &to, Offsets &offsets);    /* some of it was recorded between the two; they are what the clock shows, given as UTC */
    static QString cameraName(const dl_camera &c);
    QString path(const dl_camera &c, const dl_clip &clip);  /* of the clip alone: where it is, or where it will be */
    QSet<DWORD> saved(const dl_camera &c);                  /* start times of the clips that are here, alone or in a joined video; looked for once */
    QSet<DWORD> joined(const dl_camera &c);                 /* those in a joined video that are not here as a file of their own too */
    QSet<DWORD> damaged(const dl_camera &c);                /* those that are only here as a file that is damaged: they never go into a joined video */
    QString joinedFile(const dl_camera &c, DWORD start);    /* the joined video that has the clip, or nothing */
    void lookAgain() { m_saved.clear(); m_lookedForPast = false; }      /* files may have been moved or deleted */

    bool add(const dl_camera &c, const dl_clip &clip, bool first = false, bool keep = false);  /* false: already in the queue, or it failed. keep: see dl_add() */
    bool addDamaged(const dl_camera &c, const dl_clip &clip);   /* once more, and saved although it is damaged. Only when the user wants it */
    void cancelAll();
    void cancel(const QSet<ClipKey> &clips);
    void cancelCamera(const QByteArray &did);
    QSet<QByteArray> retryFailed();                         /* those of the batch; returns their cameras */
    bool working(const QDateTime &now);                     /* downloads are running, or stopped only a moment ago */
    bool keepAwake() const;                                 /* no sleep of the computer meanwhile */
    void setKeepAwake(bool on);

    /* A recording that is only looked at goes to a temporary file. */
    void preview(const dl_camera &c, const dl_clip &clip);  /* takes the place of the one before */
    const dl_job &previewJob() const { return m_preview; }  /* id 0: none; brought up to date by refreshJobs() */
    QString previewFile(const dl_camera &c, const dl_clip &clip);   /* the saved or the temporary file, empty if there is none */
    void cancelPreview();
    static void clearPreviews();                            /* until then they are kept, up to this size */
    static qint64 previewLimit;

    bool folderThere();                                     /* makes it, if need be */
    const QString &badFolder() const { return m_badFolder; }        /* the one that folderThere() could not make */
    Trouble trouble(const QSet<QByteArray> &closed, const QDateTime &now);  /* closed: cameras that could not be opened. After refreshJobs() */
    void seen();                                            /* the user knows of what failed until now: it is no trouble any more */

    void refreshJobs();                                     /* call before jobs(), add() or trouble() */
    const QHash<ClipKey, dl_job> &jobs() const { return m_jobs; }   /* the last job of each clip */
    bool inBatch(const dl_job &j) const { return j.id >= m_batch; }  /* a batch starts when the queue was empty */

    /* What is left of the queue is kept in a file for the next time the app runs. */
    void loadQueue();
    int resumeQueue();                                      /* adds the clips of the cameras that are known by now */
    void storeQueue();
    int waitingForCamera() const { return m_kept.size(); }  /* clips that resumeQueue could not add yet */

    /* Joined videos: the clips are downloaded as usual. Once all are here, they are written into
     * one file, and those that were only downloaded for it are removed. */
    JoinChoice joinChoice(bool automatic) const;
    void setJoinChoice(bool automatic, const JoinChoice &how);
    int join(const dl_camera &c, QVector<dl_clip> clips, const JoinChoice &how);    /* number of clips added to the queue */
    bool inJoin(const ClipKey &clip) const { return m_joining.contains(clip); }
    void dropFromJoins(const QSet<ClipKey> &clips);
    void joinStep(const QDateTime &now);                    /* every few seconds */
    void stopJoin();                                        /* waits until the file is closed; it starts again with joinStep */
    struct JoinState { int waiting; int percent; QByteArray did; DWORD first, last; int error; int exports; int fetching; };   /* percent -1: none is being written; error: of Windows; exports: what exportJoined() has left; fetching: the recordings that it waits for */
    JoinPlan planned(const dl_camera &c, const QVector<dl_clip> &clips, const JoinChoice &how);     /* what join() would do */
    void keepAlone(const QSet<ClipKey> &clips);            /* the files stay when they are in the joined video */
    static qint64 largestFile;

    /* Joined videos of recordings that are all here, in a place that the user chose. They are copies: nothing is
     * removed for them, and the recordings can be joined again. */
    static JoinPlan exportPlan(QVector<dl_clip> clips, const JoinChoice &how, bool *known);     /* known: the lengths are, and so is the rest of the plan */
    QString exportFolder(const dl_camera &c, const dl_clip &first);     /* to begin with: that of the clip, or the next one if a numbered folder is full */
    static QString exportName(const dl_camera &c, const dl_clip &first, const dl_clip &last);
    QSet<DWORD> outside(const dl_camera &c, const QVector<dl_clip> &clips);     /* those that are only in a joined video that does not say where they are in it: exportJoined() downloads them again, and removes them afterwards */
    static QString freeName(const QString &folder, const QString &name);     /* the same with a number, if there is such a video already */
    bool exportJoined(const dl_camera &c, QVector<dl_clip> clips, const JoinChoice &how, const QString &target, bool folder);     /* target: a folder, or one file, which is replaced. false: it is one of the clips */
    struct ExportState { int videos = 0, alone = 0, error = 0, missing = 0; };  /* what came of it; error: of Windows; missing: recordings that the camera did not send, so there is no video */
    const ExportState &exportState() const { return m_exportState; }
    void forgetExport() { if (m_exports.isEmpty()) m_exportState = m_exportSeen = ExportState(); }
    JoinState joinState() const;
    int version() const { return m_version; }               /* changes with joinState() and importState() */

    /* Recordings are copied from a card; nothing on it is changed. */
    static QStringList cardDrives();
    static Card readCard(const QString &folder);            /* the card, or a folder with its content */
    CardOwner cardOwner(const dl_camera &c, const Card &card);      /* whether it is the card of this camera */
    QVector<CardClip> notHere(const dl_camera &c, const Card &card);
    bool importCard(const dl_camera &c, const Card &card);  /* what is not here; false: nothing to do, or there is an import already */
    void importStep();                                      /* every few seconds */
    void stopImport();
    static qint64 spareRoom;
    struct ImportState { bool running = false; QByteArray did; int total = 0, done = 0, failed = 0, percent = 0, error = 0; };  /* error: of Windows, or -1 when the card is gone */
    const ImportState &importState() const { return m_importState; }
    void forgetImport() { if (!m_import) m_importState = ImportState(); }   /* the one that is over */

    AutoMode autoMode() const;
    QTime autoTime() const;
    bool autoOlder() const;
    bool autoCamera(const QByteArray &did) const;
    void setAuto(AutoMode mode, const QTime &time, bool older);
    void setAutoCamera(const QByteArray &did, bool on);
    bool autoOpen() const;                                  /* also from cameras that are not playing */
    void setAutoOpen(bool on);
    bool autoDue(const QByteArray &did, const QDateTime &now) const;    /* the camera should be opened for it */
    void leaveOut(const QSet<ClipKey> &clips);             /* of the automatic downloads */
    int autoStep(const QDateTime &now);                     /* number of clips added to the queue */

private:
    struct Member { dl_clip clip; bool own; int tries; QDateTime again; };  /* own: only downloaded for the joined video */
    typedef QPair<int, qint64> Bucket;
    struct Group { int id; QByteArray did; bool automatic; JoinChoice how; Bucket bucket; QVector<Member> clips; QDateTime again; int fails; int error; int seen; };    /* seen: the error that the user knows of */
    static Bucket bucket(const JoinChoice &how, DWORD start);
    static Bucket bucket(const JoinChoice &how, DWORD start, int offset);
    static int groupEnd(const QVector<dl_clip> &clips, int first, const JoinChoice &how, Offsets &offsets);   /* the first clip that is not in the same video */
    QVector<dl_clip> notJoined(const QByteArray &did, QVector<dl_clip> clips) const;    /* oldest first, without those in a joined video or waiting for one, and without damaged ones. After saved() */
    Group &group(const QByteArray &did, bool automatic, const JoinChoice &how, DWORD start);
    void noteJoins();
    bool periodOver(const Group &g, const dl_camera &c, const QDateTime &now);
    bool lookAtGroup(Group &g, const dl_camera &c, const QDateTime &now);   /* true: complete */
    void addFromBefore(Group &g, const dl_camera &c);
    bool collect(const QDateTime &now);                     /* false: not yet */
    void loadJoins();
    void storeJoins();
    struct Export { dl_camera camera; QVector<JoinClip> clips; int minutes; QString folder, file, id; bool small_files; QSet<DWORD> fetched, own; };     /* minutes: at most in one video, or 0; fetched: downloaded again for it; own: and removed afterwards */
    QVector<Export> m_exports;                              /* the first one is being written; m_threadGroup is 0 meanwhile */
    ExportState m_exportState, m_exportSeen;
    void startExport();
    bool nextExport();                                      /* the first one becomes one that has all its recordings; false: there is none */
    void removeFetched(const Export &x);
    JoinClip source(const dl_camera &c, const dl_clip &clip);
    bool collectExport();                                   /* false: not yet */
    QVector<Group> m_groups;
    QSet<ClipKey> m_joining;                                /* the clips of all groups */
    QHash<QByteArray, QHash<DWORD, QString>> m_alone;       /* files of their own, as found by saved(): their places in the camera's folder */
    QHash<QByteArray, QHash<DWORD, QString>> m_damaged;     /* the same for the files that are damaged */
    bool isDamaged(const dl_camera &c, DWORD start);
    QHash<ClipKey, QString> m_targets;                      /* the same for the clips in the queue */
    QHash<QByteArray, QVector<int>> m_entries;              /* used in the folders "1", "2"... of the camera */
    bool m_fat = false;
    QString newPlace(const dl_camera &c, const dl_clip &clip);
    void count(const QByteArray &did, const QString &place, int sign);
    QString target(const dl_camera &c, const dl_clip &clip);
    void retarget(bool active);
    QHash<QByteArray, QHash<DWORD, QString>> m_joined;      /* by camera ID and start: file name; read by saved() */
    ImportThread *m_import = nullptr;
    ImportState m_importState;
    qint64 m_importBytes = 0;
    QHash<ClipKey, QString> m_importing;                    /* the places of what is still to be copied, like m_targets */
    bool beginImport(const dl_camera &c, const Card &card);
    void endImport();
    void dropPlace(const ClipKey &clip, const QString &place);
    JoinThread *m_thread = nullptr;
    int m_threadGroup = 0, m_lastGroup = 0, m_percent = 0, m_version = 0;
    bool m_smallFiles = false;                              /* the drive of the folder does not take files larger than largestFile */
    QDateTime m_awake, m_lastStep;
    QByteArray m_storedJoins;

    DWORD autoDone(const QByteArray &did) const;
    QString cameraFolder(const dl_camera &c);
    QHash<QByteArray, QString> m_folders;                   /* by camera ID; looked up again by saved() */
    DWORD handled(const dl_camera &c, const QVector<dl_clip> &clips);
    const QSet<DWORD> &leftOut(const QByteArray &did);
    void storeLeft(const QByteArray &did);
    QHash<QByteArray, QSet<DWORD>> m_left;
    struct Kept { QByteArray did; dl_clip clip; bool first, keep; };
    QVector<Kept> m_kept;
    QByteArray m_stored;                                    /* content of the file */
    QVector<dl_camera> m_known, m_past;
    bool m_lookedForPast = false;
    QHash<ClipKey, dl_job> m_jobs;
    QHash<QByteArray, QSet<DWORD>> m_saved;                 /* by camera ID; new files are added by refreshJobs() */
    struct Count { unsigned list, clips; int total; };
    QHash<QByteArray, Count> m_counts;                      /* cached recordingCount(), by camera ID */
    QHash<ClipKey, QDateTime> m_retry;                      /* when a failed automatic download is tried again */
    QSet<unsigned> m_failuresSeen;                          /* jobs */
    QString m_badFolder;
    QDateTime m_folderAgain;                                /* when it is looked at again */
    dl_job m_preview = {};
    QSet<unsigned> m_previews;                              /* the jobs that were for a preview */
    QDateTime m_worked;
    unsigned m_batch = 0;
    bool m_running = false;
};
#endif
