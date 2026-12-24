/* Small recordings in the two forms of the cameras. Every sample says what it is, so that
 * it can be found again: 'V' or 'A', the clip, and its number. */
#ifndef MAKE_MP4_H
#define MAKE_MP4_H
#include <QByteArray>
#include <QtEndian>
#include <initializer_list>

static QByteArray n4(std::initializer_list<quint32> l) { QByteArray a; for (quint32 v : l) { v = qToBigEndian(v); a.append(reinterpret_cast<const char *>(&v), 4); } return a; }
static QByteArray box(const char *type, const QByteArray &body) { return n4({ quint32(body.size() + 8) }) + type + body; }
struct Kind { const char *sound = "alaw"; int pictures = 40, sounds = 25, height = 1080; };    /* 20 pictures and 25 sounds a second */
static QByteArray one(char what, int clip, int i) { QByteArray a = QByteArray(1, what) + char(clip) + char(i); return what == 'V' ? a + QByteArray(100 + i, char(i)) : a + QByteArray(61, '.'); }

static QByteArray track(int id, bool video, const Kind &k, const QByteArray &tables)
{
    const QByteArray entry = video ? box("hvc1", n4({ 0, 1, 0, 0, 0, 0, (1920u << 16) | quint32(k.height) }) + QByteArray(50, 0) + box("hvcC", "format")) : box(k.sound, n4({ 0, 1, 0, 0, 0x10010, 0, 16000u << 16 }));
    return box("trak", box("tkhd", n4({ 1, 0, 0, quint32(id), 0, 0 }) + QByteArray(60, 0)) + box("mdia", box("mdhd", n4({ 0, 0, 0, video ? 90000u : 16000u, 0, 0 })) + box("hdlr", n4({ 0, 0 }) + (video ? "vide" : "soun") + QByteArray(13, 0))
               + box("minf", box("stbl", box("stsd", n4({ 0, 1 }) + entry) + tables))));
}

static QByteArray plainMp4(int clip, const Kind &k = Kind())
{
    QByteArray file = box("ftyp", "mp42" + n4({ 0 })), data, vs, vo, as;
    const int at = file.size() + 8;
    for (int i = 0; i < k.pictures; i++) { const QByteArray s = one('V', clip, i); vo += n4({ quint32(at + data.size()) }); vs += n4({ quint32(s.size()) }); data += s; }
    for (int i = 0; i < k.sounds; i++) data += one('A', clip, i);
    const quint32 first_sound = quint32(at + data.size() - 64 * k.sounds), v = quint32(k.pictures), a = quint32(k.sounds);
    /* pictures: 4400 and 4600 in turn, a key picture every 20; sounds: 10 in the first chunk, the rest in the second */
    QByteArray times; for (int i = 0; i < k.pictures; i++) times += n4({ 1, i % 2 ? 4600u : 4400u });
    QByteArray keys; quint32 nk = 0; for (int i = 0; i < k.pictures; i += 20, nk++) keys += n4({ quint32(i + 1) });
    return file + box("mdat", data) + box("moov", box("mvhd", QByteArray(100, 0))
        + track(1, false, k, !a ? box("stsz", n4({ 0, 0, 0 })) + box("stts", n4({ 0, 0 })) : box("stts", n4({ 0, 1, a, 640 })) + box("stsz", n4({ 0, 64, a })) + box("stsc", n4({ 0, 2, 1, 10, 1, 2, a - 10, 1 })) + box("stco", n4({ 0, 2, first_sound, first_sound + 640 })) + box("stss", n4({ 0, 0 })))
        + track(2, true, k, box("stts", n4({ 0, v }) + times) + box("stsz", n4({ 0, 0, v }) + vs) + box("stsc", n4({ 0, 1, 1, 1, 1 })) + box("stco", n4({ 0, v }) + vo) + box("stss", n4({ 0, nk }) + keys)));
}

/* A fragment for each second. before: so many of them were in the file already. */
static QByteArray fragmentMp4(int clip, const Kind &k = Kind{ "Opus" }, int before = 0)
{
    QByteArray file = box("ftyp", "iso5" + n4({ 0 })) + box("moov", box("mvhd", QByteArray(100, 0)) + box("mvex", box("trex", n4({ 0, 1, 1, 0, 0, 0 })) + box("trex", n4({ 0, 2, 1, 0, 0, 0 })))
        + track(1, true, k, box("stsz", n4({ 0, 0, 0 }))) + track(2, false, k, box("stsz", n4({ 0, 0, 0 }))));
    for (int s = 0; s * 20 < k.pictures; s++) {
        QByteArray vd, ad, vr, ar;
        const int nv = qMin(20, k.pictures - s * 20), na = qBound(0, k.sounds - s * 25, 25);
        for (int i = s * 20; i < s * 20 + nv; i++) { const QByteArray d = one('V', clip, i); vr += n4({ i % 2 ? 4600u : 4400u, quint32(d.size()) }); vd += d; }
        for (int i = s * 25; i < s * 25 + na; i++) { ar += n4({ 640, 64 }); ad += one('A', clip, i); }
        const auto moof = [&](quint32 size) {
            return box("moof", box("mfhd", n4({ 0, quint32(before + s + 1) }))
                + box("traf", box("tfhd", n4({ 0x20020, 1, 0x1010000 })) + box("tfdt", n4({ 0x1000000, 0, quint32(before + s) * 90000 })) + box("trun", n4({ 0x305, quint32(nv), size + 8, 0x2000000 }) + vr))
                + box("traf", box("tfhd", n4({ 0x20020, 2, 0x1010000 })) + box("tfdt", n4({ 0x1000000, 0, quint32(before + s) * 16000 })) + box("trun", n4({ 0x305, quint32(na), size + 8 + quint32(vd.size()), 0x1010000 }) + ar)));
        };
        file += moof(quint32(moof(0).size())) + box("mdat", vd + ad);
    }
    return file;
}
#endif
