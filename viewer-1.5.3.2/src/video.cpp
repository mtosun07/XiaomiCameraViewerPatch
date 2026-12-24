#include "video.h"
#include <windows.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <cstddef>

/* The beginnings of the FFmpeg 4 structures (32-bit), up to the last field that is used here.
 * The app is one fixed version, and so are its libraries; the versions are checked all the same. */
struct Stream {
    int index, id;
    void *codec, *priv;
    int num, den;                                               /* time base */
    qint64 start, duration;
    char more[176 - 40];
    int *parameters;                                            /* AVCodecParameters: type, codec ID, ... */
};
struct Format { void *cls, *in, *out, *priv, *io; int flags; unsigned count; Stream **streams; };
struct Packet { void *buffer; qint64 pts, dts; quint8 *data; int size, stream, flags; };
struct Frame {
    quint8 *data[8]; int line[8]; quint8 **extended;
    int width, height, samples, format, key, type, aspect[2];
    qint64 pts;
};
static_assert(offsetof(Stream, start) == 24 && offsetof(Stream, parameters) == 176 && offsetof(Packet, stream) == 32 && offsetof(Frame, pts) == 104, "layout");
enum { VideoType = 0, Backward = 1, Again = -11, Bgra = 28, Bilinear = 2 };
static const char READER[] = "mov,mp4,m4a,3gp,3g2,mj2", DECODERS[] = "hevc,h264";

struct Libraries {
    int (__cdecl *open)(Format **, const char *, void *, void **);
    void *(__cdecl *reader)(const char *);
    int (__cdecl *setOption)(void **, const char *, const char *, int);
    void (__cdecl *freeOptions)(void **);
    const char *(__cdecl *codecName)(int);
    int (__cdecl *info)(Format *, void **);
    int (__cdecl *best)(Format *, int, int, int, void **, int);
    int (__cdecl *read)(Format *, Packet *);
    int (__cdecl *seek)(Format *, int, qint64, int);
    void (__cdecl *closeInput)(Format **);
    void *(__cdecl *context)(void *);
    int (__cdecl *parameters)(void *, void *);
    int (__cdecl *openCodec)(void *, void *, void **);
    int (__cdecl *send)(void *, Packet *);
    int (__cdecl *receive)(void *, Frame *);
    void (__cdecl *flush)(void *);
    void (__cdecl *freeContext)(void **);
    Packet *(__cdecl *packet)();
    void (__cdecl *unref)(Packet *);
    void (__cdecl *freePacket)(Packet **);
    Frame *(__cdecl *frame)();
    void (__cdecl *freeFrame)(Frame **);
    void *(__cdecl *scaler)(void *, int, int, int, int, int, int, int, void *, void *, void *);
    int (__cdecl *scale)(void *, quint8 *const *, const int *, int, int, quint8 *const *, const int *);
    void (__cdecl *freeScaler)(void *);
    int (__cdecl *option)(void *, const char *, qint64, int);
    bool ok = true;

    Libraries()
    {
        const HMODULE util = load("avutil-56.dll"), swr = load("swresample-3.dll"), codec = load("avcodec-58.dll"), format = load("avformat-58.dll"), sws = load("swscale-5.dll");
        Q_UNUSED(swr);
        unsigned (__cdecl *version)() = nullptr;
        get(version, format, "avformat_version");
        ok = ok && version() >> 16 == 58;
        get(open, format, "avformat_open_input");
        get(reader, format, "av_find_input_format");
        get(setOption, util, "av_dict_set");
        get(freeOptions, util, "av_dict_free");
        get(codecName, codec, "avcodec_get_name");
        get(info, format, "avformat_find_stream_info");
        get(best, format, "av_find_best_stream");
        get(read, format, "av_read_frame");
        get(seek, format, "av_seek_frame");
        get(closeInput, format, "avformat_close_input");
        get(context, codec, "avcodec_alloc_context3");
        get(parameters, codec, "avcodec_parameters_to_context");
        get(openCodec, codec, "avcodec_open2");
        get(send, codec, "avcodec_send_packet");
        get(receive, codec, "avcodec_receive_frame");
        get(flush, codec, "avcodec_flush_buffers");
        get(freeContext, codec, "avcodec_free_context");
        get(packet, codec, "av_packet_alloc");
        get(unref, codec, "av_packet_unref");
        get(freePacket, codec, "av_packet_free");
        get(frame, util, "av_frame_alloc");
        get(freeFrame, util, "av_frame_free");
        get(option, util, "av_opt_set_int");
        get(scaler, sws, "sws_getCachedContext");
        get(scale, sws, "sws_scale");
        get(freeScaler, sws, "sws_freeContext");
    }

private:
    /* Only from the folder of the app. */
    HMODULE load(const char *name)
    {
        const QString path = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + '/' + QLatin1String(name));
        const HMODULE m = LoadLibraryExW(reinterpret_cast<const wchar_t *>(path.utf16()), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!m) ok = false;
        return m;
    }
    template <class F> void get(F &f, HMODULE m, const char *name)
    {
        f = m ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr;
        if (!f) ok = false;
    }
};
static const Libraries &ff() { static const Libraries l; return l; }

bool Video::available() { return ff().ok; }

Video::~Video() { close(); }

void Video::close()
{
    if (!ff().ok) return;
    if (m_scaler) ff().freeScaler(m_scaler);
    if (m_frame) ff().freeFrame(&m_frame);
    if (m_packet) ff().freePacket(&m_packet);
    if (m_codec) ff().freeContext(&m_codec);
    if (m_format) ff().closeInput(&m_format);
    m_scaler = nullptr;
}

/* The box that every recording begins with. */
static bool isMp4(const QString &path, bool *readable)
{
    QFile f(path);
    *readable = f.open(QIODevice::ReadOnly);
    return *readable && f.read(8).mid(4) == "ftyp";
}

/* The app runs as administrator, and a file can come from anywhere. So neither the reader nor the decoder is chosen by its
 * content: FFmpeg has some for very many formats, and also tries the decoders of the sound to find out about it. */
bool Video::open(const QString &path)
{
    void *decoder = nullptr, *options = nullptr;
    bool readable;
    close();
    m_end = m_foreign = false;
    m_skip = m_last = -1;
    if (!ff().ok) return false;
    void *const reader = ff().reader("mp4");
    if (!isMp4(path, &readable)) { m_foreign = readable; return false; }
    if (!reader) return false;
    const bool set = ff().setOption(&options, "format_whitelist", READER, 0) >= 0 && ff().setOption(&options, "codec_whitelist", DECODERS, 0) >= 0;
    const int opened = set ? ff().open(&m_format, QDir::toNativeSeparators(path).toUtf8(), reader, &options) : -1;
    ff().freeOptions(&options);
    if (opened < 0 || ff().info(m_format, nullptr) < 0) return false;
    m_stream = ff().best(m_format, VideoType, -1, -1, nullptr, 0);
    if (m_stream < 0) return false;
    const Stream *s = m_format->streams[m_stream];
    if (s->index != m_stream || s->den <= 0 || s->num <= 0 || !s->parameters || s->parameters[0] != VideoType) return false;
    m_foreign = !QByteArray(DECODERS).split(',').contains(ff().codecName(s->parameters[1]));
    if (m_foreign || ff().best(m_format, VideoType, m_stream, -1, &decoder, 0) != m_stream || !decoder) return false;
    m_num = s->num;
    m_den = s->den;
    m_first = s->start > 0 ? s->start : 0;
    m_length = s->duration > 0 ? s->duration * 1000 * m_num / m_den : 0;
    m_codec = ff().context(decoder);
    if (!m_codec || ff().parameters(m_codec, s->parameters) < 0) return false;
    ff().option(m_codec, "threads", 0, 0);                      /* as many as there are processors */
    if (ff().openCodec(m_codec, decoder, nullptr) < 0) return false;
    m_packet = ff().packet();
    m_frame = ff().frame();
    return m_packet && m_frame;
}

bool Video::next(qint64 *time)
{
    if (!m_frame) return false;
    for (;;) {
        const int r = ff().receive(m_codec, m_frame);
        if (r >= 0) {
            *time = (m_frame->pts - m_first) * 1000 * m_num / m_den;
            if (*time < m_skip) { m_last = *time; continue; }   /* between the key frame and the place that was asked for */
            m_skip = m_last = -1;
            return true;
        }
        if (r != Again || m_end) {
            const qint64 last = m_last;
            m_last = -1;
            if (m_skip < 0 || last < 0 || !seek(last)) return false;    /* nothing is left at that time: the last picture */
            continue;
        }
        if (ff().read(m_format, m_packet) < 0) {
            m_end = true;
            ff().send(m_codec, nullptr);                        /* gives out what it still holds */
            continue;
        }
        if (m_packet->stream == m_stream) ff().send(m_codec, m_packet);     /* a damaged picture is left out */
        ff().unref(m_packet);
    }
}

QImage Video::picture(const QSize &most)
{
    if (!m_frame || m_frame->width <= 0 || m_frame->height <= 0) return QImage();
    const QSize size = QSize(m_frame->width, m_frame->height).scaled(most, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    QImage i(size, QImage::Format_RGB32);
    m_scaler = ff().scaler(m_scaler, m_frame->width, m_frame->height, m_frame->format, size.width(), size.height(), Bgra, Bilinear, nullptr, nullptr, nullptr);
    if (!m_scaler || i.isNull()) return QImage();
    quint8 *const data[4] = { i.bits(), nullptr, nullptr, nullptr };
    const int line[4] = { i.bytesPerLine(), 0, 0, 0 };
    ff().scale(m_scaler, m_frame->data, m_frame->line, 0, m_frame->height, data, line);
    return i;
}

bool Video::seek(qint64 time)
{
    if (!m_codec || ff().seek(m_format, m_stream, m_first + time * m_den / 1000 / m_num, Backward) < 0) return false;
    ff().flush(m_codec);
    m_end = false;
    m_last = -1;
    m_skip = time;
    return true;
}
