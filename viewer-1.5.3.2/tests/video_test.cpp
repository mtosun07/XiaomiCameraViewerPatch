/* Checks which files src/video.cpp opens, and what the preview says about the others.
 * Usage: video_test <empty folder>, with fake_ffmpeg.c under the names of the FFmpeg libraries beside it, and tr.json and zh.json in the current folder */
#include "../src/preview.h"
#include "../src/text.h"
#include "../src/video.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontMetrics>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <cstdio>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static QJsonObject texts;                                       /* empty: English */
QString T(const char *s) { return texts.value(QString::fromUtf8(s)).toString(QString::fromUtf8(s)); }
template <class V> static V *of(const char *library, const char *name) { return reinterpret_cast<V *>(GetProcAddress(GetModuleHandleA(library), name)); }
template <class F> static bool wait(F f) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < 30000) { QCoreApplication::processEvents(); Sleep(5); } return f(); }

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication app(argc, argv); app.setFont(QFont("Tahoma", 8));
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1])) + "/";
    const auto file = [&](const QString &name, const QByteArray &content) { QFile f(dir + name); CHECK(f.open(QIODevice::WriteOnly) && f.write(content) == content.size()); return dir + name; };
    const auto mp4 = [&](const char *codec) { return file(QString(codec) + ".mp4", QByteArray("\0\0\0\x18" "ftypisom\0\0\2\0isomiso2", 24) + codec); };
    CHECK(Video::available()); if (fails) return 1;
    const int &opened = *of<int>("avformat-58.dll", "fake_opened"), &decoders = *of<int>("avcodec-58.dll", "fake_decoders"), &options = *of<int>("avutil-56.dll", "fake_options");
    const char *reader = of<char>("avformat-58.dll", "fake_reader"), *formats = of<char>("avformat-58.dll", "fake_formats"), *codecs = of<char>("avformat-58.dll", "fake_codecs");

    /* what the cameras send. FFmpeg is told what it may use for it, also for the sound */
    for (const char *codec : { "hevc", "h264" }) {
        Video v; const int before = decoders; CHECK(v.open(mp4(codec)) && !v.foreign() && v.length() == 60000 && decoders == before + 1);
        CHECK(!strcmp(reader, "mp4") && !strcmp(formats, "mov,mp4,m4a,3gp,3g2,mj2") && !strcmp(codecs, "hevc,h264") && !options);
        CHECK(!v.open(mp4("mpeg4")) && v.foreign() && !v.open(mp4("broken")) && !v.foreign() && v.open(mp4(codec)) && !v.foreign());        /* nothing stays from the one before */
    }
    /* another codec: no decoder is opened for it */
    for (const char *codec : { "mpeg4", "av1", "h26", "nobody knows" }) { Video v; const int before = decoders; CHECK(!v.open(mp4(codec)) && v.foreign() && decoders == before); }
    /* not MP4, whatever its name says: FFmpeg does not get to see it */
    for (const QByteArray &content : { QByteArray("RIFF\x24\0\0\0AVI LIST", 16) + QByteArray(100, 'x'), QByteArray("\x1A\x45\xDF\xA3 matroska webm hevc"), QByteArray("ftyp") + QByteArray(100, 'x'), QByteArray() }) { Video v; const int before = opened; CHECK(!v.open(file("other.mp4", content)) && v.foreign() && opened == before); }
    /* these are MP4, but damaged, without a video, or not there: another thing to say */
    for (const char *codec : { "broken", "none" }) { Video v; const int before = decoders; CHECK(!v.open(mp4(codec)) && !v.foreign() && decoders == before && !options); }
    { Video v; CHECK(!v.open(dir + "gone.mp4") && !v.foreign()); }

    /* the preview tells the two apart, in every language, and there is room for the text */
    for (const char *language : { "", "tr", "zh" }) {
        texts = QJsonObject(); if (*language) { QFile f(QString(language) + ".json"); CHECK(f.open(QIODevice::ReadOnly)); texts = QJsonDocument::fromJson(f.readAll()).object().value("window").toObject(); }
        Preview p; QLabel *l = p.findChild<QLabel *>("picture"); CHECK(l); if (!l) return 1;
        const QString foreign = T("The preview only shows MP4 videos with HEVC or H.264"), broken = T("The video cannot be shown"); CHECK(foreign != broken && (!*language || !foreign.startsWith("The ")));
        p.open(mp4("mpeg4"), true); CHECK(wait([&] { return l->text() == foreign; }) && l->wordWrap()); CHECK(p.file() == mp4("mpeg4"));       /* not tried again and again */
        const QRect r = l->fontMetrics().boundingRect(QRect(0, 0, l->width(), 10000), Qt::TextWordWrap | Qt::AlignCenter, foreign); CHECK(r.width() <= l->width() && r.height() <= l->height());
        p.grab().save(dir + "preview-" + language + ".png");
        p.open(mp4("broken"), true); CHECK(wait([&] { return l->text() == broken; })); p.open(file("other.mp4", "GIF89a, not a video at all"), true); CHECK(wait([&] { return l->text() == foreign; }));
    }
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
