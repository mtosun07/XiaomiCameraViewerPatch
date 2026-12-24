/* Writes several MP4 recordings one after the other into a new file. The video and the
 * sound are copied as they are. Reads the two forms that the cameras make: with one index
 * for the whole file, and in fragments. The new file always has one index. */
#ifndef MP4_H
#define MP4_H
#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QString>
#include <QTemporaryFile>
#include <QVector>
#include <atomic>
#include <memory>
#include <vector>

struct Mp4Sample { quint32 offset, size, duration; bool key; };
struct Mp4Track {
    bool video = false;
    quint32 id = 0, scale = 0;                                  /* scale: units of time per second */
    QByteArray entry;                                           /* the description of the format */
    QVector<Mp4Sample> samples;
    quint64 length() const { quint64 n = 0; for (const Mp4Sample &s : samples) n += s.duration; return n; }
};

/* A recording. It is held in memory; they are a few MB each. */
struct Mp4File {
    bool open(const QString &path, const std::atomic<bool> &stop);  /* false: not a video of the kind described above, or error() */
    bool parse();
    int error = 0;                                              /* of Windows: the file could not be read */
    QByteArray data;
    QVector<Mp4Track> tracks;                                   /* the video, then the sound if there is any */
};

int file_error(const QFileDevice &f);                           /* the error of Windows behind the last call that failed; never 0 */
bool mp4_whole(const QString &path);                            /* begins like a video, has an index, and does not end inside one of its parts */

/* The C201 does not write a file for each recording to its card. It fills files of the same size one after the other:
 * a head, then for each recording a box of its own that says where it is, and the fragments. */
struct Mp4Slice { quint32 start; qint64 at, size; };            /* start: Unix time */
bool mp4_slices(const QString &path, qint64 *head, QVector<Mp4Slice> *out);     /* head: the size of what each recording needs from the beginning. false: another kind of file, or more recordings than a camera writes into one */
bool mp4_cut(const QString &path, qint64 head, qint64 at, qint64 size, QByteArray *out, const volatile int &stop);      /* as the camera sends it. false: damaged, or it cannot be read */

bool mp4_alike(const Mp4File &a, const Mp4File &b);             /* they can go into the same file */

/* A joined video says at its end where each of its recordings is, in a box that players skip: 32 bytes for each. So
 * a recording can be taken out again exactly as it was: the same pictures and sounds, with the same times. */
struct Mp4Part {
    quint32 start = 0, bytes = 0;                               /* Unix time; the size of the samples */
    struct { quint32 samples = 0, padding = 0, last = 0; } track[2];    /* padding: samples of silence that were added behind; last: the length that its last sample had */
};

class Mp4Parts {
public:
    Mp4Parts();
    ~Mp4Parts();
    bool open(const QString &path);                             /* false: no video that says it, or error */
    bool has(quint32 start) const { return find(start) >= 0; }
    quint32 bytes(quint32 start) const { const int i = find(start); return i < 0 ? 0 : m_parts[i].bytes; }
    bool read(quint32 start, Mp4File *out, const std::atomic<bool> &stop);      /* fastest in the order of the video */
    int error = 0;                                              /* of Windows: the file could not be read */

private:
    struct Track;
    int find(quint32 start) const { return m_index.value(start, -1); }
    bool readTrack(Track &t, quint64 first, const Mp4Part &p, int number, Mp4File *out, const std::atomic<bool> &stop);
    QFile m_file;
    QVector<Mp4Part> m_parts;
    QHash<quint32, int> m_index;                                /* by start */
    std::vector<std::unique_ptr<Track>> m_tracks;
};

class Mp4Writer {
public:
    bool open(const QString &path);
    bool full() const;                                          /* no room for another one */
    bool room(const Mp4File &f, qint64 largest) const;          /* with it, the file does not get larger than that */
    bool add(const Mp4File &f, const std::atomic<bool> &stop, quint32 start = 0);    /* start: Unix time, for Mp4Parts */
    bool finish(quint32 created, const std::atomic<bool> &stop);    /* Unix time; the file is on the disk afterwards */
    void close() { m_file.close(); }
    int error() const { return m_error; }

private:
    struct Table {                                              /* can get large, so it is not kept in memory */
        QTemporaryFile file;
        quint32 entries = 0;
        quint64 bytes = 0;                                      /* that were given to the file; the last ones can fail to get there */
        bool put(std::initializer_list<quint32> values);
    };
    struct Track {
        Mp4Track format;                                        /* without samples */
        Table sizes, times, chunks, places, keys;
        quint64 time = 0;
        quint32 samples = 0, size = 0, run = 0, duration = 0, per_chunk = 0;
        bool same_size = true, all_keys = true;
    };
    struct Box;
    bool sample(Track &t, const char *data, quint32 size, quint32 duration, bool key);
    bool chunk(Track &t, qint64 place, quint32 samples);
    bool padTo(Track &t, quint64 time, const std::atomic<bool> &stop);
    bool failed(const QFileDevice &f);

    QFile m_file;
    int m_error = 0;
    std::vector<std::unique_ptr<Track>> m_tracks;
    QVector<Mp4Part> m_parts;
    double m_time = 0;                                          /* seconds: where the next recording begins */
};
#endif
