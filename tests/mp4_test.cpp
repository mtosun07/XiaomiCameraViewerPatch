/* Checks src/mp4.cpp. Usage: mp4_test <empty folder> */
#include "../src/mp4.h"
#include "make_mp4.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <cstdio>
#include <windows.h>
#undef small

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static std::atomic<bool> go_on{ false };
static bool read(Mp4File *f, const QByteArray &data) { f->data = data; return f->parse(); }

/* The samples of a clip are where they should be: the same bytes, at the same time from the beginning of the clip. */
struct At { quint64 time; bool key; };
static QHash<QByteArray, At> samples(const Mp4File &f, int track)
{
    QHash<QByteArray, At> h; quint64 t = 0;
    for (const Mp4Sample &s : f.tracks[track].samples) { h.insert(f.data.mid(int(s.offset), int(s.size)), At{ t, s.key }); t += s.duration; }
    return h;
}
static bool holds(const Mp4File &out, const Mp4File &in, double begin)
{
    for (int k = 0; k < in.tracks.size(); k++) {
        const QHash<QByteArray, At> a = samples(in, k), b = samples(out, k);
        if (a.isEmpty() && !k) return false;
        for (auto i = a.begin(); i != a.end(); ++i)
            if (!b.contains(i.key()) || qAbs(double(b[i.key()].time) - begin * in.tracks[k].scale - double(i->time)) > 1 || (!k && b[i.key()].key != i->key)) return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 2) return 2;
    const QString out = QDir(QString::fromLocal8Bit(argv[1])).filePath("out.mp4");
    /* temporary files of its own: the app, or another run of this test, can have some in the usual folder */
    const QString temp_folder = QDir(QString::fromLocal8Bit(argv[1])).filePath("temp"); QDir().mkpath(temp_folder); qputenv("TMP", QDir::toNativeSeparators(temp_folder).toLocal8Bit());
    CHECK(QFileInfo(QDir::tempPath()) == QFileInfo(temp_folder));
    const auto join = [&](const QVector<Mp4File> &files, Mp4File *result) {
        Mp4Writer w; bool ok = w.open(out);
        for (const Mp4File &f : files) ok = ok && w.add(f, go_on);
        return ok && w.finish(1790000000, go_on) && result->open(out, go_on);
    };

    /* both forms are read alike */
    Mp4File p, q;
    CHECK(read(&p, plainMp4(1)) && read(&q, fragmentMp4(1, Kind())));
    CHECK(p.tracks.size() == 2 && p.tracks[0].video && p.tracks[0].samples.size() == 40 && p.tracks[0].length() == 180000 && p.tracks[1].samples.size() == 25 && p.tracks[1].length() == 16000);
    CHECK(holds(p, q, 0) && holds(q, p, 0) && samples(p, 0)[one('V', 1, 20)].key && !samples(p, 0)[one('V', 1, 21)].key && samples(p, 0)[one('V', 1, 1)].time == 4400);

    /* one after the other; the sound is a second shorter each time and must not run ahead */
    Mp4File r, two, three, joined; read(&two, plainMp4(2)); read(&three, plainMp4(3));
    CHECK(mp4_alike(p, two) && join({ p, two, three }, &joined));
    CHECK(holds(joined, p, 0) && holds(joined, two, 2) && holds(joined, three, 4) && joined.tracks[0].length() == 540000 && joined.tracks[1].length() == 96000);
    CHECK(joined.tracks[1].samples.size() == 150 && joined.data.mid(int(joined.tracks[1].samples[25].offset), 64) == QByteArray(64, char(0xD5)));   /* silence */
    CHECK(join({ q, two }, &r) && holds(r, q, 0) && holds(r, two, 2));       /* of different forms */
    /* a joined video is a recording too */
    CHECK(join({ joined, p }, &r) && r.tracks[0].samples.size() == 160 && holds(r, three, 4));

    /* sound that cannot be made silent: the last one lasts longer */
    Mp4File o1, o2; read(&o1, fragmentMp4(1)); read(&o2, fragmentMp4(2));
    CHECK(!mp4_alike(p, o1) && join({ o1, o2, o1 }, &r) && holds(r, o2, 2) && r.tracks[1].samples.size() == 75 && r.tracks[1].samples[24].duration == 640 + 16000 && r.tracks[1].samples[25].duration == 640);
    /* the picture ends first, by a part of a sound */
    Kind k; k.pictures = 7; Mp4File s1, s2; read(&s1, plainMp4(1, k)); read(&s2, plainMp4(2, k));
    CHECK(join({ s1, s2 }, &r) && holds(r, s2, 1) && r.tracks[0].samples[6].duration == 90000 - 3 * 9000);
    k = Kind(); k.sounds = 48; k.pictures = 39; read(&s1, plainMp4(1, k)); CHECK(join({ s1, p }, &r) && holds(r, p, 175400 / 90000.) && r.tracks[1].samples.size() == 48 + 50 - 0);

    /* without sound, and of another size: not in the same file */
    k = Kind(); k.sounds = 0; Mp4File mute; CHECK(read(&mute, plainMp4(4, k)) && !mp4_alike(p, mute) && mp4_alike(mute, mute) && join({ mute, mute }, &r) && r.tracks[0].samples.size() == 80);
    k = Kind(); k.height = 720; Mp4File small; CHECK(read(&small, plainMp4(5, k)) && !mp4_alike(p, small));

    /* what is damaged is refused, and never read beyond its end */
    CHECK(!read(&r, QByteArray()) && !read(&r, "not a video at all") && !read(&r, plainMp4(1).left(3000)));
    int refused = 0, kept = 0;
    for (const QByteArray &good : { plainMp4(1), fragmentMp4(1) }) {
        CHECK(!read(&r, good.left(good.size() / 2)) || r.tracks[0].samples.size() < 40);
        quint32 seed = 1;
        for (int i = 0; i < 20000; i++) {
            QByteArray bad = good;
            for (int n = 0; n < 3; n++) { seed = seed * 1103515245 + 12345; const int at = int((seed >> 8) % quint32(bad.size() - 4)); seed = seed * 1103515245 + 12345; if (i % 2) bad[at] = char(seed >> 16); else { const quint32 v = qToBigEndian(seed & 1 ? 0xFFFFFFFFu >> (seed >> 27) : seed >> 8); memcpy(bad.data() + (at & ~3), &v, 4); } }
            if (!read(&r, bad)) { refused++; continue; }
            kept++;
            for (const Mp4Track &t : r.tracks) for (const Mp4Sample &s : t.samples) if (quint64(s.offset) + s.size > quint64(bad.size())) { CHECK(!"inside the file"); i = 20000; }
        }
    }
    CHECK(refused > 1000 && kept > 1000);
    /* a small file that says it has very many pictures, or very many parts */
    {
        QByteArray runs; for (int i = 0; i < 200; i++) runs += box("trun", n4({ 0, 900000 }));
        const QByteArray head = box("tfhd", n4({ 0x20000, 1 })), much = fragmentMp4(1) + box("moof", box("traf", head + runs)) + QByteArray(4 << 20, 'x');
        CHECK(!read(&r, much));
        QByteArray one_more = box("trun", n4({ 0, 1000000 })), parts = box("moof", box("traf", head + one_more));
        for (int i = 0; i < 20000; i++) parts += box("moof", box("traf", head + box("tfdt", n4({ 0, 0 })) + box("trun", n4({ 0, 1 }))));
        QElapsedTimer time; time.start(); CHECK(read(&r, fragmentMp4(1) + parts) && r.tracks[0].samples.size() > 1000000 && time.elapsed() < 5000);
    }

    /* a small file that would make a far larger one: many samples in the same place */
    {
        const quint32 n = 1000; QByteArray places; for (quint32 i = 0; i < n; i++) places += n4({ 24 });
        const auto file = [&](quint32 size) { return box("ftyp", "mp42" + n4({ 0 })) + box("mdat", QByteArray(100000, 'x')) + box("moov", track(1, true, Kind(), box("stts", n4({ 0, 1, n, 90 })) + box("stsz", n4({ 0, size, n })) + box("stsc", n4({ 0, 1, 1, 1, 1 })) + box("stco", n4({ 0, n }) + places))); };
        CHECK(!read(&r, file(50000)) && read(&r, file(50)));
    }
    /* silence for a sound that lasts next to nothing: not billions of samples, and the times are still right */
    {
        Mp4File odd = p; odd.tracks[1].samples.resize(1); odd.tracks[1].samples[0].duration = 1; odd.tracks[1].samples[0].size = 1; odd.tracks[1].scale = 4000000;
        Mp4Writer w; QElapsedTimer time; time.start();
        CHECK(w.open(out) && w.add(odd, go_on) && w.finish(1, go_on) && time.elapsed() < 3000 && QFileInfo(out).size() < 100000 && r.open(out, go_on) && r.tracks[1].length() == 8000000 && r.tracks[1].samples.size() == 1);
    }
    /* each recording can be taken out again exactly as it was, in any order, whatever was added behind it */
    {
        const std::atomic<bool> halt{ true }; const auto same = [](const Mp4File &a, const Mp4File &b) {
            if (a.tracks.size() != b.tracks.size()) return false;
            for (int k = 0; k < a.tracks.size(); k++) { const Mp4Track &x = a.tracks[k], &y = b.tracks[k]; if (x.video != y.video || x.scale != y.scale || x.entry != y.entry || x.samples.size() != y.samples.size()) return false;
                for (int i = 0; i < x.samples.size(); i++) if (x.samples[i].duration != y.samples[i].duration || (x.video && x.samples[i].key != y.samples[i].key) || a.data.mid(int(x.samples[i].offset), int(x.samples[i].size)) != b.data.mid(int(y.samples[i].offset), int(y.samples[i].size))) return false; }
            return true; };
        Kind shorter; shorter.pictures = 7; shorter.sounds = 48; Kind longer; longer.pictures = 61; longer.sounds = 11; Kind opus = shorter; opus.sound = "Opus"; Kind quiet; quiet.sounds = 0;
        QVector<QVector<Mp4File>> sets(3); const auto put = [](QVector<Mp4File> &s, const QByteArray &d) { Mp4File f; CHECK(read(&f, d)); s << f; };
        put(sets[0], plainMp4(1)); put(sets[0], fragmentMp4(2, longer)); put(sets[0], plainMp4(3, shorter)); put(sets[0], plainMp4(4, longer)); put(sets[0], fragmentMp4(5, Kind()));     /* silence is added */
        put(sets[1], fragmentMp4(1)); put(sets[1], fragmentMp4(2, opus)); put(sets[1], fragmentMp4(3));      /* the last sound lasts longer */
        put(sets[2], plainMp4(1, quiet)); { Kind q = quiet; q.pictures = 3; put(sets[2], plainMp4(2, q)); } put(sets[2], plainMp4(3, quiet));
        for (const QVector<Mp4File> &s : sets) {
            { Mp4Writer w; bool ok = w.open(out); for (int i = 0; i < s.size(); i++) ok = ok && w.add(s[i], go_on, 1000 + quint32(i)); CHECK(ok && w.finish(1, go_on)); }
            Mp4Parts p; Mp4File f; CHECK(p.open(out) && !p.has(999) && !p.read(999, &f, go_on) && !p.read(1000, &f, halt));
            for (int round = 0; round < 2; round++) for (int i = 0; i < s.size(); i++) CHECK(p.read(1000 + quint32(i), &f, go_on) && same(f, s[i]));
            for (int i = s.size() - 1; i >= 0; i--) CHECK(p.read(1000 + quint32(i), &f, go_on) && same(f, s[i]) && p.bytes(1000 + quint32(i)) == quint32(f.data.size()));
            /* and joined again, the result is the same as from the recordings; so it can be repeated without an end */
            const QString again = out + ".2"; { Mp4Writer w; bool ok = w.open(again); for (int i = 1; i < s.size(); i++) ok = ok && p.read(1000 + quint32(i), &f, go_on) && w.add(f, go_on, 1000 + quint32(i)); CHECK(ok && w.finish(7, go_on)); }
            const QString direct = out + ".3"; { Mp4Writer w; bool ok = w.open(direct); for (int i = 1; i < s.size(); i++) ok = ok && w.add(s[i], go_on, 1000 + quint32(i)); CHECK(ok && w.finish(7, go_on)); }
            QFile a(again), b(direct); CHECK(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly) && a.readAll() == b.readAll()); a.close(); b.close();
            /* damaged: refused, or something of the same size, but never read beyond the file; a recording is not a joined video */
            QFile o(out); CHECK(o.open(QIODevice::ReadOnly)); const QByteArray good = o.readAll(); o.close(); quint32 seed = 7; int opened = 0;
            for (int i = 0; i < 400; i++) { QByteArray bad = good; const int from = i % 2 ? bad.lastIndexOf("uuid") : bad.indexOf("moov"); for (int n = 0; n < 2; n++) { seed = seed * 1103515245 + 12345; const int at = from + int((seed >> 8) % quint32(bad.size() - from - 4)); seed = seed * 1103515245 + 12345; const quint32 v = seed & 1 ? 0xFFFFFFFFu >> (seed >> 27) : seed >> 8; memcpy(bad.data() + at, &v, 4); }
                QFile x(out + ".4"); if (x.open(QIODevice::WriteOnly | QIODevice::Truncate)) x.write(bad); x.close(); Mp4Parts q; if (!q.open(out + ".4")) continue; opened++;
                for (int k = 0; k < s.size(); k++) if (q.read(1000 + quint32(k), &f, go_on)) for (const Mp4Track &t : f.tracks) for (const Mp4Sample &m : t.samples) if (quint64(m.offset) + m.size > quint64(f.data.size())) { CHECK(!"inside the data"); i = 400; } }
            CHECK(opened > 20);
        }
        { QFile x(out); CHECK(x.open(QIODevice::WriteOnly)); x.write(plainMp4(1)); x.close(); Mp4Parts q; CHECK(!q.open(out) && !q.error && !q.open(out + ".none") && q.error); }
        for (const char *e : { ".2", ".3", ".4" }) QFile::remove(out + e);
    }
    /* whole or not */
    {
        const auto whole = [&](const QByteArray &d) { QFile f(out); if (f.open(QIODevice::WriteOnly)) f.write(d); f.close(); return mp4_whole(out); };
        QByteArray cut = plainMp4(1); cut.chop(1); QByteArray many = plainMp4(1); for (int i = 0; i < 200000; i++) many += n4({ 8 }) + "free";
        CHECK(whole(plainMp4(1)) && whole(fragmentMp4(1)) && !whole(cut) && !whole(QByteArray()) && !whole(box("ftyp", "mp42")) && !whole("x" + plainMp4(1)) && !whole(many));
    }

    /* a file of the C201 can have very many recordings, but not as many as a made-up one */
    {
        const auto le = [](quint32 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<const char *>(&v), 4); };
        const auto slices = [&](int n, int hidden, QVector<Mp4Slice> *v, qint64 *head) {
            QByteArray d = box("ftyp", "iso5" + n4({ 0 })) + box("moov", "index"); *head = d.size(); const qint64 begin = *head;
            for (int i = 0; i < n; i++) d += box("uuid", QByteArray("mike_index\0\0\0\0\0\0", 16) + le(0) + le(1000 + quint32(i)) + le(i < hidden ? 0x100013C : 0x13C) + le(quint32(d.size())) + le(57) + QByteArray(12, 0)) + 'x';
            QFile f(out); if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(d); f.close(); const bool ok = mp4_slices(out, head, v); return ok && *head == begin; };
        QVector<Mp4Slice> v; qint64 head;
        CHECK(slices(10000, 0, &v, &head) && v.size() == 10000 && v[9999].start == 10999 && v[9999].at == head + 9999 * 57 && v[9999].size == 57);
        CHECK(!slices(10001, 0, &v, &head) && v.isEmpty()); CHECK(slices(10000, 9999, &v, &head) && v.size() == 1); CHECK(!slices(10001, 9999, &v, &head) && v.isEmpty());
    }

    /* the index cannot be written, as when the drive of the temporary folder is full: that is an error, and no video */
    {
        Mp4Writer w; CHECK(w.open(out) && w.add(p, go_on) && w.add(two, go_on)); QVector<HANDLE> locks; const QDir temp(QDir::tempPath());
        for (const QString &n : temp.entryList({ "XiaomiCameraViewerPatch-*.tmp" })) { const HANDLE h = CreateFileW(LPCWSTR(QDir::toNativeSeparators(temp.filePath(n)).utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); if (h != INVALID_HANDLE_VALUE && LockFile(h, 0, 0, 0, 1)) locks << h; }
        CHECK(!locks.isEmpty()); w.room(p, 1 << 30); const bool done = w.finish(1, go_on); CHECK(!done && w.error());
        for (HANDLE h : locks) CloseHandle(h);
    }

    /* stopped, or not writable */
    { Mp4Writer w; const std::atomic<bool> stop{ true }; CHECK(w.open(out) && !w.add(p, stop) && !w.error()); }
    { const std::atomic<bool> stop{ true }; Mp4Writer w; CHECK(w.open(out) && w.add(p, go_on) && !w.finish(1, stop)); CHECK(!r.open(out, stop)); }
    { CHECK(!r.open(out + "x", go_on) && r.error); QFile f(out); CHECK(f.open(QIODevice::WriteOnly)); f.write("no video"); f.close(); CHECK(!r.open(out, go_on) && !r.error); }
    { Mp4Writer w; CHECK(w.open(out) && w.add(p, go_on)); const qint64 before = QFileInfo(out).size(); int n = 1; while (w.room(p, 200000)) { CHECK(w.add(p, go_on)); n++; } CHECK(n > 2 && w.finish(1, go_on) && before < 200000 && QFileInfo(out).size() <= 200000); }
    { Mp4Writer w; CHECK(!w.open(QString::fromLocal8Bit(argv[1])) && w.error()); }
    CHECK(QDir(QDir::tempPath()).entryList({ "XiaomiCameraViewerPatch-*.tmp" }).isEmpty());
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
