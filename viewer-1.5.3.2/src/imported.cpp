/* The part of the library that copies recordings from an SD card in a card reader.
 *
 * On the card: MIJIA_RECORD_VIDEO\2026120509\13M54S_1796451234.mp4. The folder has the date and
 * the hour, the name has the minute, the second and the start as Unix time. That is also the start
 * in the list that the camera sends, and the file is the one that the camera sends.
 *
 * On the card of the C201: video_0002_0_10_20261205093000_20261205101500.mp4 and others in the main folder, with many
 * recordings in each. See mp4_slices(). */
#include "library.h"
#include "mp4.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <new>

static const char CARD_FOLDER[] = "MIJIA_RECORD_VIDEO";
qint64 Library::spareRoom = qint64(100) << 20;                  /* stays free on the drive */

struct ImportFile { DWORD start; qint64 size; QString from, to; qint64 head, at; };

/* Onto the disk, before the file gets its name. A file that cannot be opened for it, for example a read-only one, stays as it is. */
DWORD flushFile(const QString &path)
{
    const HANDLE f = CreateFileW(LPCWSTR(nativePath(path).utf16()), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    const DWORD e = dl_flush(f);
    CloseHandle(f);
    return e;
}

class ImportThread : public QThread {
public:
    QVector<ImportFile> files;
    QString card, folder;
    BOOL stop = FALSE;
    std::atomic<bool> began{ false };                           /* false at the end: there was no memory for the thread */
    std::atomic<qint64> bytes{ 0 };
    QMutex lock;                                                /* for these two */
    QVector<QPair<DWORD, bool>> done;
    int error = 0;                                              /* ended by this error of Windows; -1: the card is gone */

protected:
    /* What is not caught here would end the whole app. */
    void run() override
    {
        began = true;
        try { copyAll(); }
        catch (const std::bad_alloc &) { end(ERROR_NOT_ENOUGH_MEMORY); }
    }

private:
    /* One that does not fit into memory does not keep the others from coming, now and with the next import. */
    void copyAll()
    {
        bool too_large = false;
        for (const ImportFile &f : files) {
            if (stop) return;
            bool ok = false;
            try { ok = copy(f); }
            catch (const std::bad_alloc &) { too_large = true; }
            if (stop && !ok) return;
            QMutexLocker l(&lock);
            if (error) return;
            done << qMakePair(f.start, ok);
            bytes += f.size;
        }
        if (too_large) end(ERROR_NOT_ENOUGH_MEMORY);
    }

    void end(int e) { QMutexLocker l(&lock); error = e; }

    static DWORD write(const QString &path, const QByteArray &data)
    {
        QFile f(path);
        return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(data) == data.size() && f.flush() ? 0 : DWORD(file_error(f));
    }

    bool copy(const ImportFile &f)
    {
        const QString part = f.to + ".import";
        QByteArray cut;
        if (f.head ? !mp4_cut(f.from, f.head, f.at, f.size - f.head, &cut, stop) : !mp4_whole(f.from)) {        /* cut off by a power failure, for example */
            if (!stop && !QFile::exists(card)) end(-1);
            return false;
        }
        QDir().mkpath(QFileInfo(f.to).path());
        const QString part_native = nativePath(part);           /* before there is a file */
        try { return put(f, part, cut); }
        catch (const std::bad_alloc &) { DeleteFileW(LPCWSTR(part_native.utf16())); throw; }
    }

    bool put(const ImportFile &f, const QString &part, const QByteArray &cut)
    {
        const QStorageInfo disk(folder);
        if (disk.isValid() && disk.bytesAvailable() < f.size + Library::spareRoom) { end(ERROR_DISK_FULL); return false; }
        DWORD e = 0;
        if (f.head) e = write(part, cut);
        else if (!CopyFileExW(LPCWSTR(nativePath(f.from).utf16()), LPCWSTR(nativePath(part).utf16()), nullptr, nullptr, &stop, 0)) e = GetLastError();
        if (e) {}
        else if (QFileInfo(part).size() != f.size) e = ERROR_HANDLE_EOF;
        else if ((e = flushFile(part)) != 0) {}
        else if (!MoveFileExW(LPCWSTR(nativePath(part).utf16()), LPCWSTR(nativePath(f.to).utf16()), 0)) e = GetLastError();
        if (!e) return true;
        QFile::remove(part);
        if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) return true;       /* it was downloaded meanwhile */
        if (stop) return false;
        if (!QFile::exists(card)) end(-1);
        else if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_DISK_QUOTA_EXCEEDED || !QFile::exists(folder)) end(int(e));
        return false;
    }
};

/* ---- the card ---- */

static bool manyInOne(const QString &file)
{
    static const QRegularExpression name("^video_\\d+_\\d+_\\d+_\\d{14}_\\d{14}\\.mp4$");
    return name.match(file).hasMatch();
}

static bool isCard(const QString &folder)
{
    if (QFile::exists(folder + CARD_FOLDER)) return true;
    const QStringList files = QDir(folder).entryList(QStringList("video_*.mp4"), QDir::Files);
    return std::any_of(files.cbegin(), files.cend(), manyInOne);
}

QStringList Library::cardDrives()
{
    QStringList v;
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        const QString d = QString(QChar('A' + i)) + ":/";
        if (drives >> i & 1 && GetDriveTypeW(LPCWSTR(QDir::toNativeSeparators(d).utf16())) == DRIVE_REMOVABLE && isCard(d)) v << d;
    }
    return v;
}

static Card contentOf(const QString &folder)
{
    static const QRegularExpression name("^\\d\\dM(\\d\\d)S_(\\d{9,10})\\.mp4$"), hour("^\\d{10}$");
    Card card = { QDir(folder).filePath(CARD_FOLDER), {}, 0, 0 };
    if (!QFile::exists(card.folder)) card.folder = folder;
    QSet<DWORD> starts;
    QDirIterator i(card.folder, QStringList("*.mp4"), QDir::Files, QDirIterator::Subdirectories);
    while (i.hasNext()) {
        i.next();
        const QFileInfo f = i.fileInfo();
        if (f.fileName() == "tmp.mp4") continue;                /* what the camera was writing */
        qint64 head;
        QVector<Mp4Slice> slices;
        if (manyInOne(f.fileName()) && mp4_slices(f.filePath(), &head, &slices)) {
            for (const Mp4Slice &s : slices) if (!starts.contains(s.start)) { starts.insert(s.start); card.clips << CardClip{ s.start, head + s.size, f.filePath(), head, s.at }; }
            continue;
        }
        const QRegularExpressionMatch m = name.match(f.fileName());
        const DWORD start = m.hasMatch() ? m.captured(2).toUInt() : 0;
        if (!start || int(start % 60) != m.captured(1).toInt() || !hour.match(f.dir().dirName()).hasMatch() || starts.contains(start)) { card.others++; continue; }
        starts.insert(start);
        card.clips << CardClip{ start, f.size(), f.filePath(), 0, 0 };
    }
    std::sort(card.clips.begin(), card.clips.end(), [](const CardClip &a, const CardClip &b) { return a.start < b.start; });
    return card;
}

/* On a thread of its own, so nothing may leave it. A part of the card would look like all of it. */
Card Library::readCard(const QString &folder)
{
    try { return contentOf(folder); }
    catch (const std::bad_alloc &) { return Card{ folder, {}, 0, ERROR_NOT_ENOUGH_MEMORY }; }
}

/* What is known of a camera from the time of the card has to be on its card. Another camera
 * has a recording that begins in the same second only now and then. */
CardOwner Library::cardOwner(const dl_camera &c, const Card &card)
{
    if (card.clips.isEmpty()) return CardUnknown;
    QSet<DWORD> known = saved(c), on_card;
    for (const dl_clip &k : clips(c.did)) known.insert(k.start);
    for (const CardClip &k : card.clips) on_card.insert(k.start);
    int all = 0, there = 0;
    for (DWORD start : known) if (start >= card.clips.first().start && start <= card.clips.last().start) { all++; there += on_card.contains(start); }
    return !all ? CardUnknown : there * 2 >= all ? CardMatches : CardDiffers;
}

QVector<CardClip> Library::notHere(const dl_camera &c, const Card &card)
{
    const QSet<DWORD> here = saved(c);
    QVector<CardClip> v;
    for (const CardClip &k : card.clips) if (!here.contains(k.start)) v << k;
    return v;
}

/* ---- the work ---- */

bool Library::importCard(const dl_camera &c, const Card &card)
{
    if (m_import) return false;
    try { return beginImport(c, card); }
    catch (const std::bad_alloc &) {
        endImport();
        m_importState.error = ERROR_NOT_ENOUGH_MEMORY;
        return false;
    }
}

bool Library::beginImport(const dl_camera &c, const Card &card)
{
    m_importState = ImportState();
    m_importState.did = c.did;
    m_importState.total = card.clips.size();                    /* if there is not enough memory for the rest */
    refreshJobs();
    const QVector<CardClip> clips = notHere(c, card);
    const QString top = folder() + '/' + cameraFolder(c) + '/';
    m_importState.total = clips.size();
    m_version++;
    if (clips.isEmpty()) return false;
    m_import = new ImportThread;
    m_import->card = card.folder;
    m_import->folder = folder();
    m_importBytes = 0;
    for (const CardClip &k : clips) {
        const ClipKey key(c.did, k.start);
        QString place = m_targets.value(key);                   /* it waits for the camera: the same place */
        if (place.isEmpty()) { place = newPlace(c, dl_clip{ k.start, 0 }); count(c.did, place, 1); }
        m_importing.insert(key, place);
        m_import->files << ImportFile{ k.start, k.size, k.file, top + place, k.head, k.at };
        m_importBytes += k.size;
    }
    m_importState.running = true;
    m_import->start(QThread::LowPriority);
    return true;
}

void Library::importStep()
{
    if (!m_import) return;
    const bool over = m_import->isFinished();
    QVector<QPair<DWORD, bool>> done;
    {
        QMutexLocker l(&m_import->lock);
        done.swap(m_import->done);
        m_importState.error = over && !m_import->began ? ERROR_NOT_ENOUGH_MEMORY : m_import->error;
    }
    const int percent = m_importBytes ? int(m_import->bytes * 100 / m_importBytes) : 0;
    if (!over && done.isEmpty() && percent == m_importState.percent) return;
    m_importState.percent = percent;
    refreshJobs();
    const QByteArray did = m_importState.did;
    QSet<ClipKey> copied;
    for (const QPair<DWORD, bool> &d : done) {
        const ClipKey key(did, d.first);
        const QString place = m_importing.take(key);
        if (!d.second) { m_importState.failed++; dropPlace(key, place); continue; }
        m_importState.done++;
        copied.insert(key);
        if (m_saved.contains(did)) { m_saved[did].insert(d.first); m_counts.remove(did); m_alone[did].insert(d.first, place); }
        const dl_job j = m_jobs.value(key, dl_job());
        if (j.id && j.state == DL_QUEUED) dl_cancel(j.id);      /* it need not come from the camera any more */
    }
    keepAlone(copied);                                          /* also when they were to go into a joined video only */
    if (over) endImport();
    m_version++;
}

void Library::endImport()
{
    delete m_import;
    m_import = nullptr;
    m_importState.running = false;
    for (auto i = m_importing.cbegin(); i != m_importing.cend(); ++i) dropPlace(i.key(), *i);
    m_importing.clear();
    m_version++;
}

void Library::dropPlace(const ClipKey &clip, const QString &place)
{
    if (m_saved.contains(clip.first) && !m_targets.contains(clip) && !m_alone[clip.first].contains(clip.second)) count(clip.first, place, -1);
}

/* What is complete stays; the same card can be imported again and goes on from there. */
void Library::stopImport()
{
    if (!m_import) return;
    m_import->stop = TRUE;
    m_import->wait();
    importStep();
}
