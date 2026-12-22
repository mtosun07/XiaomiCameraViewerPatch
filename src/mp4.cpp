#include "mp4.h"
#include <QDateTime>
#include <QDir>
#include <QtEndian>
#include <cstring>
#include <io.h>
#include <windows.h>

int file_error(const QFileDevice &f)
{
    const DWORD e = GetLastError();
    return f.error() != QFileDevice::NoError && e ? int(e) : ERROR_GEN_FAILURE;
}

/* ---- reading ---- */

static const quint32 MAX_FILE = 256u << 20;
static const quint32 MAX_SECONDS = 24 * 3600;                   /* of one recording */
static const quint32 MAX_SAMPLES = 1 << 20;                     /* of each track of it */
static const int MAX_BOXES = 100000;
static const quint64 MAX_SILENCE = 100000, MAX_SILENT_BYTES = 64 << 20;     /* after one recording */

/* A part of the file. Reading behind its end gives 0. */
struct Span {
    const char *p = nullptr;
    quint32 n = 0;
    quint32 u32(quint32 at) const { return n >= 4 && at <= n - 4 ? qFromBigEndian<quint32>(p + at) : 0; }
    quint64 u64(quint32 at) const { return quint64(u32(at)) << 32 | u32(at + 4); }
    Span from(quint32 at) const { Span s; if (at < n) { s.p = p + at; s.n = n - at; } return s; }
};
struct BoxIn { char type[5] = {}; Span head, body; };           /* head: the whole box */

static bool nextBox(Span &rest, BoxIn *b)
{
    if (rest.n < 8) return false;
    quint64 size = rest.u32(0);
    quint32 head = 8;
    if (size == 1) { size = rest.u64(8); head = 16; }
    else if (!size) size = rest.n;
    if (size < head || size > rest.n) return false;
    memcpy(b->type, rest.p + 4, 4);
    b->head = rest;
    b->head.n = quint32(size);
    b->body = b->head.from(head);
    rest = rest.from(quint32(size));
    return true;
}

static Span child(Span parent, const char *type)
{
    BoxIn b;
    while (nextBox(parent, &b)) if (!strcmp(b.type, type)) return b.body;
    return Span();
}

/* The index of a file that is not in fragments. */
static bool readTables(Span stbl, quint32 file, QVector<Mp4Sample> *out)
{
    const Span stsz = child(stbl, "stsz"), stts = child(stbl, "stts"), stsc = child(stbl, "stsc"), stss = child(stbl, "stss"), stco = child(stbl, "stco"), co64 = child(stbl, "co64");
    const quint32 size = stsz.u32(4), n = stsz.u32(8), chunks = stco.p ? stco.u32(4) : co64.u32(4), runs = stsc.u32(4);
    if (!n) return true;
    if (child(stbl, "ctts").u32(4) || n > MAX_SAMPLES || (!size && stsz.n / 4 < n) || chunks > n || (stco.p ? stco.n / 4 : co64.n / 8) < chunks || stsc.n / 12 < runs || stsc.u32(8) != 1) return false;
    out->resize(int(n));
    quint32 i = 0;
    for (quint32 c = 0, run = 0; c < chunks && i < n; c++) {
        while (run + 1 < runs && stsc.u32(8 + 12 * (run + 1)) <= c + 1) run++;
        quint64 at = stco.p ? stco.u32(8 + 4 * c) : co64.u64(8 + 8 * c);
        for (quint32 k = stsc.u32(12 + 12 * run); k && i < n; k--, i++) {
            Mp4Sample &s = (*out)[int(i)];
            s.size = size ? size : stsz.u32(12 + 4 * i);
            s.key = !stss.u32(4);
            if (at > file || s.size > file - at) return false;
            s.offset = quint32(at);
            at += s.size;
        }
    }
    if (i < n) return false;
    i = 0;
    for (quint32 r = 0; r < stts.u32(4) && r < stts.n / 8 && i < n; r++)
        for (quint32 k = stts.u32(8 + 8 * r); k && i < n; k--) (*out)[int(i++)].duration = stts.u32(12 + 8 * r);
    if (i < n) return false;
    for (quint32 k = 0; k < stss.u32(4) && k < stss.n / 4; k++) { const quint32 s = stss.u32(8 + 4 * k); if (s && s <= n) (*out)[int(s - 1)].key = true; }
    return true;
}

struct Defaults { quint32 duration = 0, size = 0, flags = 0; };
struct Progress { Defaults defaults; quint64 begin = 0, length = 0; };

static bool readFragment(Span traf, quint32 moof, quint32 file, Mp4Track &t, Progress &so_far)
{
    Defaults d = so_far.defaults;
    const Span tfhd = child(traf, "tfhd"), tfdt = child(traf, "tfdt");
    const quint32 f = tfhd.u32(0);
    quint32 at = 8;
    quint64 base = moof;
    if (f & 1) { base = tfhd.u64(at); at += 8; }
    if (f & 2) at += 4;
    if (f & 8) { d.duration = tfhd.u32(at); at += 4; }
    if (f & 0x10) { d.size = tfhd.u32(at); at += 4; }
    if (f & 0x20) d.flags = tfhd.u32(at);
    if (tfdt.p) {
        const quint64 time = tfdt.u32(0) >> 24 ? tfdt.u64(4) : tfdt.u32(4), now = so_far.begin + so_far.length;
        if (t.samples.isEmpty()) so_far.begin = time;
        else if (time > now) {                                  /* a gap */
            const quint64 gap = time - now;
            if (gap > quint64(t.scale) * MAX_SECONDS) return false;
            t.samples.last().duration += quint32(gap);
            so_far.length += quint32(gap);
        }
    }
    quint64 place = base;
    BoxIn b;
    while (nextBox(traf, &b)) {
        if (strcmp(b.type, "trun")) continue;
        const Span r = b.body;
        const quint32 flags = r.u32(0) & 0xFFFFFF, n = r.u32(4);
        const quint32 each = 4 * (!!(flags & 0x100) + !!(flags & 0x200) + !!(flags & 0x400) + !!(flags & 0x800));
        quint32 p = 8, first = d.flags;
        if (flags & 1) { place = base + qint64(qint32(r.u32(p))); p += 4; }
        if (flags & 4) { first = r.u32(p); p += 4; }
        if (flags & 0x800 || n > MAX_SAMPLES - quint32(t.samples.size()) || r.n < p || (each && (r.n - p) / each < n)) return false;    /* 800h: pictures in another order */
        for (quint32 i = 0; i < n; i++) {
            Mp4Sample s;
            s.duration = d.duration;
            s.size = d.size;
            quint32 sf = !i && flags & 4 ? first : d.flags;
            if (flags & 0x100) { s.duration = r.u32(p); p += 4; }
            if (flags & 0x200) { s.size = r.u32(p); p += 4; }
            if (flags & 0x400) { sf = r.u32(p); p += 4; }
            if (place > file || s.size > file - place) return false;
            s.offset = quint32(place);
            s.key = !(sf & 0x10000);
            place += s.size;
            so_far.length += s.duration;
            t.samples << s;
        }
    }
    return true;
}

bool mp4_whole(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    bool movie = false;
    qint64 at = 0;
    for (int boxes = 0; at < f.size(); boxes++) {
        uchar b[16];
        const qint64 n = boxes < MAX_BOXES && f.seek(at) ? f.read(reinterpret_cast<char *>(b), 16) : 0;
        if (n < 8) return false;
        quint64 size = qFromBigEndian<quint32>(b);
        if (size == 1 && n == 16) size = qFromBigEndian<quint64>(b + 8);
        if (!at && memcmp(b + 4, "ftyp", 4)) return false;
        movie = movie || !memcmp(b + 4, "moov", 4);
        if (!size) size = quint64(f.size() - at);
        if (size < 8 || size > quint64(f.size() - at)) return false;
        at += qint64(size);
    }
    return movie;
}

bool Mp4File::open(const QString &path, const std::atomic<bool> &stop)
{
    QFile f(path);
    error = 0;
    if (!f.open(QIODevice::ReadOnly)) { error = file_error(f); return false; }
    if (f.size() > MAX_FILE) return false;
    data.resize(int(f.size()));
    for (int at = 0; at < data.size(); ) {                      /* a drive can be slow */
        const qint64 n = stop ? -1 : f.read(data.data() + at, qMin(data.size() - at, 1 << 20));
        if (n <= 0) { error = file_error(f); return false; }
        at += int(n);
    }
    return parse();
}

bool Mp4File::parse()
{
    tracks.clear();
    Span all;
    all.p = data.constData();
    all.n = quint32(data.size());
    const Span moov = child(all, "moov");
    QVector<Progress> progress;
    BoxIn b;
    for (Span rest = moov; nextBox(rest, &b); ) {
        if (strcmp(b.type, "trak")) continue;
        const Span mdia = child(b.body, "mdia"), tkhd = child(b.body, "tkhd"), mdhd = child(mdia, "mdhd"), hdlr = child(mdia, "hdlr"), stbl = child(child(mdia, "minf"), "stbl"), stsd = child(stbl, "stsd"), elst = child(child(b.body, "edts"), "elst");
        Mp4Track t;
        t.video = hdlr.u32(8) == 0x76696465;                    /* vide */
        if (!t.video && hdlr.u32(8) != 0x736F756E) continue;    /* soun */
        t.id = tkhd.u32(tkhd.u32(0) >> 24 ? 20 : 12);
        t.scale = mdhd.u32(mdhd.u32(0) >> 24 ? 20 : 12);
        BoxIn entry;
        Span entries = stsd.from(8);
        if (!t.scale || stsd.u32(4) != 1 || !nextBox(entries, &entry) || entry.head.n < 36 || elst.u32(4) > 1 || (elst.u32(4) && elst.u32(0) >> 24 == 0 && elst.u32(12)) || elst.u32(0) >> 24) return false;
        t.entry = QByteArray(entry.head.p, int(entry.head.n));
        if (tracks.size() == 2 || !readTables(stbl, all.n, &t.samples)) return false;
        Progress so_far;
        Defaults &d = so_far.defaults;
        so_far.length = t.length();
        BoxIn x;
        for (Span mvex = child(moov, "mvex"); nextBox(mvex, &x); )
            if (!strcmp(x.type, "trex") && x.body.u32(4) == t.id) { d.duration = x.body.u32(12); d.size = x.body.u32(16); d.flags = x.body.u32(20); }
        if (t.video) { tracks.prepend(t); progress.prepend(so_far); } else { tracks << t; progress << so_far; }
    }
    if (tracks.isEmpty() || !tracks[0].video || (tracks.size() == 2 && tracks[1].video)) return false;
    for (Span rest = all; nextBox(rest, &b); ) {
        if (strcmp(b.type, "moof")) continue;
        BoxIn traf;
        for (Span in = b.body; nextBox(in, &traf); ) {
            if (strcmp(traf.type, "traf")) continue;
            for (int i = 0; i < tracks.size(); i++)
                if (child(traf.body, "tfhd").u32(4) == tracks[i].id && !readFragment(traf.body, quint32(b.head.p - all.p), all.n, tracks[i], progress[i])) return false;
        }
    }
    quint64 bytes = 0;
    for (const Mp4Track &t : tracks) {
        if (t.length() > quint64(t.scale) * MAX_SECONDS) return false;
        for (const Mp4Sample &s : t.samples) bytes += s.size;
    }
    if (bytes > all.n) return false;                            /* samples in the same place: they would make a far larger file */
    return !tracks[0].samples.isEmpty() && tracks[0].length();
}

/* ---- writing ---- */

static QByteArray be(std::initializer_list<quint32> values)
{
    QByteArray a;
    for (quint32 v : values) { v = qToBigEndian(v); a.append(reinterpret_cast<const char *>(&v), 4); }
    return a;
}
static QByteArray be64(quint64 v) { return be({ quint32(v >> 32), quint32(v) }); }

/* The index is measured, then written. */
struct Mp4Writer::Box {
    QByteArray content;                                         /* the type and what comes first */
    std::vector<Box> boxes;
    Table *table = nullptr;
    quint64 size() const
    {
        quint64 n = 4 + quint64(content.size()) + (table ? table->bytes : 0);
        for (const Box &b : boxes) n += b.size();
        return n;
    }
    bool write(QFile &f, const std::atomic<bool> &stop) const
    {
        const quint64 n = size();
        if (n > 0xFFFFFFFFu || f.write(be({ quint32(n) })) != 4 || f.write(content) != content.size()) return false;
        if (table) {
            if (!table->file.seek(0)) return false;
            quint64 copied = 0;
            for (QByteArray a; !(a = table->file.read(1 << 20)).isEmpty(); copied += quint64(a.size())) if (stop || f.write(a) != a.size()) return false;
            if (copied != table->bytes) return false;
        }
        for (const Box &b : boxes) if (!b.write(f, stop)) return false;
        return true;
    }
};

bool Mp4Writer::failed(const QFileDevice &f)
{
    if (!m_error) m_error = file_error(f);
    return false;
}

bool Mp4Writer::Table::put(std::initializer_list<quint32> values)
{
    if (!file.isOpen()) {
        file.setFileTemplate(QDir::tempPath() + "/XiaomiCameraViewerPatch-XXXXXX.tmp");
        if (!file.open()) return false;
    }
    entries++;
    const QByteArray a = be(values);
    bytes += quint64(a.size());
    return file.write(a) == a.size();
}

bool Mp4Writer::open(const QString &path)
{
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return failed(m_file);
    /* the size of the second box is filled in at the end */
    const QByteArray start = be({ 28 }) + "ftypisom" + be({ 0x200 }) + "isomiso2mp41" + be({ 1 }) + "mdat" + be64(0);
    return m_file.write(start) == start.size() || failed(m_file);
}

bool mp4_alike(const Mp4File &a, const Mp4File &b)
{
    if (a.tracks.size() != b.tracks.size()) return false;
    for (int i = 0; i < a.tracks.size(); i++) {
        const Mp4Track &x = a.tracks[i], &y = b.tracks[i];
        if (x.entry != y.entry || x.scale != y.scale || x.samples.isEmpty() != y.samples.isEmpty()) return false;
    }
    return true;
}

bool Mp4Writer::full() const
{
    for (const std::unique_ptr<Track> &t : m_tracks) if (t->samples > 100000000) return true;    /* its index would pass 4 GB one day */
    return false;
}

bool Mp4Writer::room(const Mp4File &f, qint64 largest) const
{
    qint64 size = m_file.pos() + f.data.size() + (1 << 16);
    for (const std::unique_ptr<Track> &t : m_tracks) for (const Table *x : { &t->sizes, &t->times, &t->chunks, &t->places, &t->keys }) size += qint64(x->bytes);
    for (const Mp4Track &t : f.tracks) size += qint64(t.samples.size()) * 40;    /* at most, in the index */
    return size <= largest;
}

bool Mp4Writer::sample(Track &t, const char *data, quint32 size, quint32 duration, bool key)
{
    if (m_file.write(data, size) != qint64(size)) return failed(m_file);
    if (t.samples && size != t.size) t.same_size = false;
    if (!t.sizes.put({ size })) return failed(t.sizes.file);
    if (t.run && t.duration != duration && !t.times.put({ t.run, t.duration })) return failed(t.times.file);
    t.run = t.run && t.duration == duration ? t.run + 1 : 1;
    t.duration = duration;
    t.size = size;
    t.time += duration;
    t.samples++;
    if (!key) t.all_keys = false;
    else if (t.format.video && !t.keys.put({ t.samples })) return failed(t.keys.file);
    return true;
}

bool Mp4Writer::chunk(Track &t, qint64 place, quint32 samples)
{
    if (!samples) return true;
    if (!t.places.put({ quint32(place >> 32), quint32(place) })) return failed(t.places.file);
    if (samples != t.per_chunk && !t.chunks.put({ t.places.entries, samples, 1 })) return failed(t.chunks.file);
    t.per_chunk = samples;
    return true;
}

/* The tracks of a recording do not end at the same moment, but the next one begins there for both. */
bool Mp4Writer::padTo(Track &t, quint64 time, const std::atomic<bool> &stop)
{
    if (!t.samples || time <= t.time) return true;
    const bool a_law = t.format.entry.mid(4, 4) == "alaw", u_law = t.format.entry.mid(4, 4) == "ulaw";
    const quint32 duration = t.duration;
    const quint64 missing = duration ? (time - t.time) / duration : 0;
    if ((a_law || u_law) && missing <= MAX_SILENCE && missing * t.size <= MAX_SILENT_BYTES && missing) {
        const QByteArray silence(int(t.size), a_law ? char(0xD5) : char(0xFF));
        const qint64 place = m_file.pos();
        quint32 n = 0;
        for (; time - t.time >= duration; n++) if (stop || !sample(t, silence, quint32(silence.size()), duration, true)) return false;
        if (!chunk(t, place, n)) return false;
    }
    const quint32 rest = quint32(time - t.time);                /* the last one is shown, or followed by silence, for longer */
    if (!rest) return true;
    if (t.run > 1 && !t.times.put({ t.run - 1, t.duration })) return failed(t.times.file);
    t.run = 1;
    t.duration += rest;
    t.time = time;
    return true;
}

bool Mp4Writer::add(const Mp4File &f, const std::atomic<bool> &stop)
{
    if (m_tracks.empty()) for (const Mp4Track &t : f.tracks) {
        m_tracks.emplace_back(new Track);
        Mp4Track &m = m_tracks.back()->format;
        m.video = t.video;
        m.scale = t.scale;
        m.entry = t.entry;
    }
    double end = 0;
    for (const Mp4Track &t : f.tracks) end = qMax(end, double(t.length()) / t.scale);
    QVector<int> next(f.tracks.size());
    QVector<quint64> time(f.tracks.size());
    for (quint64 second = 1; ; second++) {                      /* a second of each in turn */
        bool more = false;
        for (int i = 0; i < f.tracks.size(); i++) {
            const Mp4Track &t = f.tracks[i];
            const qint64 place = m_file.pos();
            quint32 n = 0;
            for (; next[i] < t.samples.size() && time[i] < second * t.scale; n++) {
                const Mp4Sample &s = t.samples[next[i]++];
                if (stop || !sample(*m_tracks[size_t(i)], f.data.constData() + s.offset, s.size, s.duration, s.key)) return false;
                time[i] += s.duration;
            }
            if (!chunk(*m_tracks[size_t(i)], place, n)) return false;
            more = more || next[i] < t.samples.size();
        }
        if (stop) return false;
        if (!more) break;
    }
    m_time += end;
    for (const std::unique_ptr<Track> &t : m_tracks) if (!padTo(*t, quint64(m_time * t->format.scale + 0.5), stop)) return false;
    return true;
}

bool Mp4Writer::finish(quint32 created, const std::atomic<bool> &stop)
{
    const quint64 made = quint64(created) + 2082844800u;        /* since 1904 */
    const auto matrix = [] { return be({ 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 }); };
    const qint64 end = m_file.pos();
    quint64 length = 0;                                         /* ms */
    for (const std::unique_ptr<Track> &t : m_tracks) length = qMax(length, t->time * 1000 / t->format.scale);
    Box moov{ "moov", {}, nullptr };
    moov.boxes.push_back({ "mvhd" + be({ 0x1000000 }) + be64(made) + be64(made) + be({ 1000 }) + be64(length) + be({ 0x10000, 0x1000000, 0, 0 }) + matrix() + be({ 0, 0, 0, 0, 0, 0, quint32(m_tracks.size() + 1) }), {}, nullptr });
    quint32 id = 0;
    for (const std::unique_ptr<Track> &p : m_tracks) {
        Track &t = *p;
        if (t.run && !t.times.put({ t.run, t.duration })) return failed(t.times.file);
        t.run = 0;
        const bool v = t.format.video;
        const quint32 size = v ? qFromBigEndian<quint32>(t.format.entry.constData() + 32) : 0;    /* width and height, 16 bits each */
        Box stbl{ "stbl", {}, nullptr };
        stbl.boxes.push_back({ "stsd" + be({ 0, 1 }) + t.format.entry, {}, nullptr });
        stbl.boxes.push_back({ "stts" + be({ 0, t.times.entries }), {}, t.times.entries ? &t.times : nullptr });
        if (v && !t.all_keys) stbl.boxes.push_back({ "stss" + be({ 0, t.keys.entries }), {}, t.keys.entries ? &t.keys : nullptr });
        stbl.boxes.push_back({ "stsc" + be({ 0, t.chunks.entries }), {}, t.chunks.entries ? &t.chunks : nullptr });
        stbl.boxes.push_back({ "stsz" + be({ 0, t.same_size ? t.size : 0, t.samples }), {}, t.same_size ? nullptr : &t.sizes });
        stbl.boxes.push_back({ "co64" + be({ 0, t.places.entries }), {}, t.places.entries ? &t.places : nullptr });
        Box minf{ "minf", {}, nullptr };
        minf.boxes.push_back({ v ? "vmhd" + be({ 1, 0, 0 }) : "smhd" + be({ 0, 0 }), {}, nullptr });
        minf.boxes.push_back({ "dinf", { { "dref" + be({ 0, 1, 12 }) + "url " + be({ 1 }), {}, nullptr } }, nullptr });
        minf.boxes.push_back(std::move(stbl));
        Box mdia{ "mdia", {}, nullptr };
        mdia.boxes.push_back({ "mdhd" + be({ 0x1000000 }) + be64(made) + be64(made) + be({ t.format.scale }) + be64(t.time) + be({ 0x55C40000 }), {}, nullptr });
        mdia.boxes.push_back({ "hdlr" + be({ 0, 0 }) + (v ? "vide" : "soun") + be({ 0, 0, 0 }) + QByteArray(1, 0), {}, nullptr });
        mdia.boxes.push_back(std::move(minf));
        Box trak{ "trak", {}, nullptr };
        trak.boxes.push_back({ "tkhd" + be({ 0x1000003 }) + be64(made) + be64(made) + be({ ++id, 0 }) + be64(length) + be({ 0, 0, 0, v ? 0u : 0x1000000u }) + matrix() + be({ size & 0xFFFF0000u, size << 16 }), {}, nullptr });
        trak.boxes.push_back(std::move(mdia));
        moov.boxes.push_back(std::move(trak));
    }
    /* the recordings are removed soon, so the index has to be complete: the drive of the temporary folder can be full */
    for (const std::unique_ptr<Track> &t : m_tracks) for (Table *x : { &t->sizes, &t->times, &t->chunks, &t->places, &t->keys }) if (x->file.isOpen() && !x->file.flush()) return failed(x->file);
    const QByteArray data = be64(quint64(end - 28));
    if (!moov.write(m_file, stop) || !m_file.seek(36) || m_file.write(data) != data.size() || !m_file.flush()) return failed(m_file);
    if (_commit(m_file.handle())) { m_error = file_error(m_file); return false; }     /* the recordings are removed soon */
    m_file.close();
    return m_file.error() == QFileDevice::NoError || failed(m_file);
}
