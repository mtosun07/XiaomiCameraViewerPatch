/* Reads the pictures of a recording with the FFmpeg libraries of the app. */
#ifndef VIDEO_H
#define VIDEO_H
#include <QImage>
#include <QString>

class Video {
public:
    Video() = default;
    ~Video();
    Video(const Video &) = delete;
    Video &operator=(const Video &) = delete;

    static bool available();                    /* the libraries are there */
    bool open(const QString &path);             /* only MP4 with HEVC or H.264, which is what the cameras send */
    bool foreign() const { return m_foreign; }  /* it was not opened because it is something else */
    qint64 length() const { return m_length; }  /* milliseconds */
    bool next(qint64 *time);                    /* the next picture; false at the end */
    QImage picture(const QSize &most);          /* the current one, not larger than that */
    bool seek(qint64 time);                     /* the next picture is the one at that time */

private:
    void close();
    struct Format *m_format = nullptr;
    struct Packet *m_packet = nullptr;
    struct Frame *m_frame = nullptr;
    void *m_codec = nullptr, *m_scaler = nullptr;
    int m_stream = -1, m_num = 0, m_den = 1;    /* seconds of one tick */
    bool m_end = false, m_foreign = false;
    qint64 m_first = 0, m_length = 0, m_skip = -1, m_last = -1;
};
#endif
