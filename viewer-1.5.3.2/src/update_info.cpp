#include "update_info.h"
#include <windows.h>
#include <bcrypt.h>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <cstring>

static const char ALGORITHM[] = "ecdsa-p256-sha256", PRODUCT[] = "XiaomiCameraViewerPatch", DATE_FORM[] = "yyyy-MM-dd'T'HH:mm:ss'Z'";
static const int LINES = 4, POINT_SIZE = 64, SIGNATURE_SIZE = 64, HASH_SIZE = 32, NOTES = 1000;
static const QStringList &languages() { static const QStringList l = { "en", "tr", "zh" }; return l; }

/* ---- Windows ---- */

class Sha256 {
public:
    Sha256() { m_ok = BCryptOpenAlgorithmProvider(&m_algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 && BCryptCreateHash(m_algorithm, &m_hash, nullptr, 0, nullptr, 0, 0) >= 0; }
    ~Sha256() { if (m_hash) BCryptDestroyHash(m_hash); if (m_algorithm) BCryptCloseAlgorithmProvider(m_algorithm, 0); }
    Sha256(const Sha256 &) = delete;
    Sha256 &operator=(const Sha256 &) = delete;
    void add(const char *data, int size) { m_ok = m_ok && BCryptHashData(m_hash, reinterpret_cast<PUCHAR>(const_cast<char *>(data)), ULONG(size), 0) >= 0; }
    QByteArray result()
    {
        QByteArray out(HASH_SIZE, 0);
        m_ok = m_ok && BCryptFinishHash(m_hash, reinterpret_cast<PUCHAR>(out.data()), HASH_SIZE, 0) >= 0;
        return m_ok ? out : QByteArray();
    }

private:
    BCRYPT_ALG_HANDLE m_algorithm = nullptr;
    BCRYPT_HASH_HANDLE m_hash = nullptr;
    bool m_ok;
};

QByteArray update_sha256(const QByteArray &data)
{
    Sha256 h;
    h.add(data.constData(), data.size());
    return h.result();
}

QByteArray update_sha256_file(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) return QByteArray();
    Sha256 h;
    char part[16384];
    qint64 n;
    while ((n = f.read(part, sizeof part)) > 0) h.add(part, int(n));
    return n < 0 ? QByteArray() : h.result();
}

static bool verify(const QByteArray &hash, const QByteArray &signature, const QByteArray &point)
{
    if (hash.size() != HASH_SIZE || signature.size() != SIGNATURE_SIZE || point.size() != POINT_SIZE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    const BCRYPT_ECCKEY_BLOB head = { BCRYPT_ECDSA_PUBLIC_P256_MAGIC, POINT_SIZE / 2 };
    QByteArray blob = QByteArray(reinterpret_cast<const char *>(&head), sizeof head) + point, h = hash, s = signature;
    const bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0
        && BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, reinterpret_cast<PUCHAR>(blob.data()), ULONG(blob.size()), 0) >= 0
        && BCryptVerifySignature(key, nullptr, reinterpret_cast<PUCHAR>(h.data()), HASH_SIZE, reinterpret_cast<PUCHAR>(s.data()), SIGNATURE_SIZE, 0) == 0;
    if (key) BCryptDestroyKey(key);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}

/* ---- the file in the module ---- */

/* Qt leaves out what is not Base64, so it is written back and compared. */
static QByteArray base64(const QByteArray &text, int size)
{
    const QByteArray b = QByteArray::fromBase64(text);
    return b.size() == size && b.toBase64() == text ? b : QByteArray();
}

UpdateSource UpdateSource::from(const QJsonObject &file)
{
    UpdateSource s;
    s.project = file["project"].toString();
    s.info = file["info"].toString();
    s.releases = file["releases"].toString();
    s.m_tag = file["tag"].toString();
    s.m_package = file["package"].toString();
    s.m_download = file["download"].toString();
    for (const QJsonValue &r : file["redirects"].toArray()) s.redirects << r.toString();
    const QJsonObject terms = file["terms"].toObject();
    for (const QString &l : languages()) s.m_terms.insert(l, terms[l].toString());
    for (const QJsonValue &v : file["keys"].toArray()) {
        const QJsonObject k = v.toObject();
        const Key key = { k["number"].toInt(), base64(k["public"].toString().toLatin1(), POINT_SIZE) };
        if (k["algorithm"].toString() == QLatin1String(ALGORITHM) && key.number > 0 && !key.point.isEmpty()) s.keys << key;
    }
    s.valid = !s.keys.isEmpty() && !s.project.isEmpty() && !s.info.isEmpty() && !s.releases.isEmpty() && !s.redirects.isEmpty();
    for (const QString &p : { s.m_tag, s.m_package, s.m_download }) s.valid &= p.contains("%1") && p.contains("%2");
    for (const QString &t : s.m_terms) s.valid &= t.contains("%1") && t.contains("%2");
    return s;
}

QString UpdateSource::packageName(const UpdateEntry &e) const { return m_package.arg(e.viewer, e.patch); }
QString UpdateSource::packageAddress(const UpdateEntry &e) const { return m_download.arg(m_tag.arg(e.viewer, e.patch), packageName(e)); }
QString UpdateSource::moduleAddress(const UpdateEntry &e) const { return m_download.arg(m_tag.arg(e.viewer, e.patch), "libmiss.rec"); }
QString UpdateSource::termsAddress(const UpdateEntry &e, const QString &language) const
{
    const QString t = m_terms.value(language);
    return t.isEmpty() ? QString() : t.arg(m_tag.arg(e.viewer, e.patch), e.viewer);
}

/* ---- versions and dates ---- */

static bool isVersion(const QString &s, int numbers)
{
    static const QRegularExpression three("^(0|[1-9][0-9]{0,4})(\\.(0|[1-9][0-9]{0,4})){2}\\z"), four("^(0|[1-9][0-9]{0,4})(\\.(0|[1-9][0-9]{0,4})){3}\\z");
    return (numbers == 3 ? three : four).match(s).hasMatch();
}

int compare_versions(const QString &a, const QString &b)
{
    const QStringList x = a.split('.'), y = b.split('.');
    for (int i = 0; i < qMax(x.size(), y.size()); i++) {
        const int d = x.value(i).toInt() - y.value(i).toInt();
        if (d) return d;
    }
    return 0;
}

QDateTime update_date(const QString &text)
{
    static const QRegularExpression form("^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z\\z");
    if (!form.match(text).hasMatch()) return QDateTime();
    QDateTime t = QDateTime::fromString(text, DATE_FORM);
    t.setTimeSpec(Qt::UTC);
    return t;
}

QString update_date_text(const QDateTime &date) { return date.toUTC().toString(DATE_FORM); }

/* ---- updates.txt ---- */

/* Up to an empty line, each line is "signature <algorithm> <number of the key> <Base64>". What follows is signed, byte
 * for byte. One line that is right is enough; the others may be for later versions of the patch. */
static bool isSigned(const QByteArray &file, const QVector<UpdateSource::Key> &keys, QByteArray *text)
{
    const int end = file.indexOf("\n\n");
    if (end <= 0) return false;
    const QList<QByteArray> lines = file.left(end).split('\n');
    if (lines.size() > LINES) return false;
    *text = file.mid(end + 2);
    const QByteArray hash = update_sha256(*text);
    for (const QByteArray &line : lines) {
        const QList<QByteArray> part = line.split(' ');
        if (part.size() != 4 || part[0] != "signature" || part[1] != ALGORITHM) continue;
        const QByteArray signature = base64(part[3], SIGNATURE_SIZE);
        for (const UpdateSource::Key &k : keys) if (part[2] == QByteArray::number(k.number) && verify(hash, signature, k.point)) return true;
    }
    return false;
}

/* Qt takes the last one if a name is in an object twice, and says nothing. For text that Qt has read without an error. */
static bool nameTwice(const QByteArray &json, const QSet<QString> &known)
{
    QVector<QSet<QString>> open(1);
    for (int i = 0; i < json.size(); i++) {
        const char c = json[i];
        if (c == '{' || c == '[') open.append(QSet<QString>());
        else if ((c == '}' || c == ']') && open.size() > 1) open.removeLast();
        if (c != '"') continue;
        int end = i + 1;
        while (end < json.size() && json[end] != '"') end += json[end] == '\\' ? 2 : 1;
        int next = end + 1;
        while (next < json.size() && strchr(" \t\r\n", json[next]) && json[next]) next++;
        if (next < json.size() && json[next] == ':') {
            const QString name = QJsonDocument::fromJson('[' + json.mid(i, end - i + 1) + ']').array().at(0).toString();     /* it can be written with \u.... */
            if (known.contains(name)) {
                if (open.last().contains(name)) return true;
                open.last().insert(name);
            }
        }
        i = end;
    }
    return false;
}

static QByteArray readHash(const QJsonValue &v)
{
    static const QRegularExpression form("^[0-9A-F]{64}\\z");
    return form.match(v.toString()).hasMatch() ? QByteArray::fromHex(v.toString().toLatin1()) : QByteArray();
}

/* Here a field that is not known counts, because it can be a condition of a later version. Then the file is not put in
 * place by itself, and the rest of the entry can still be used. */
static UpdateEntry::Direct readDirect(const QJsonValue &v)
{
    const QJsonObject o = v.toObject();
    UpdateEntry::Direct d;
    const double size = o["size"].toDouble();
    d.exe = readHash(o["exe"]);
    if (o.size() != 3 || !isVersion(o["from"].toString(), 3) || !(size >= 1 && size <= PACKAGE_LIMIT) || std::floor(size) != size || d.exe.isEmpty()) return UpdateEntry::Direct();
    d.size = int(size);
    d.from = o["from"].toString();
    return d;
}

/* A field that is not known is left alone, so that others can be added. */
static bool readEntry(const QJsonObject &o, UpdateEntry *e)
{
    e->viewer = o["viewer"].toString();
    e->patch = o["patch"].toString();
    if (!isVersion(e->viewer, 4) || !isVersion(e->patch, 3)) return false;
    const double size = o["size"].toDouble();                   /* 0 if it is not a number */
    if (!(size >= 1 && size <= PACKAGE_LIMIT) || std::floor(size) != size) return false;
    e->size = int(size);
    e->sha256 = readHash(o["sha256"]);
    e->module = readHash(o["module"]);
    if (e->sha256.isEmpty() || e->module.isEmpty()) return false;
    if (o.contains("terms")) for (const QString &l : languages()) {
        e->terms[l] = readHash(o["terms"].toObject()[l]);
        if (e->terms[l].isEmpty()) return false;
    }
    if (o.contains("notes")) for (const QString &l : languages()) {
        const QString n = o["notes"].toObject()[l].toString();
        if (n.trimmed().isEmpty() || n.size() > NOTES) return false;
        e->notes[l] = n;
    }
    e->direct = readDirect(o["direct"]);
    return true;
}

InfoResult read_update_info(const QByteArray &file, const QVector<UpdateSource::Key> &keys, const QDateTime &seen, const QDateTime &now, UpdateInfo *info)
{
    QByteArray text;
    if (file.size() > INFO_LIMIT) return InfoTooLarge;
    if (!isSigned(file, keys, &text)) return InfoNotVerified;

    const QJsonDocument document = QJsonDocument::fromJson(text);
    static const QSet<QString> names = { "product", "format", "date", "viewers", "viewer", "patch", "size", "sha256", "module", "terms", "notes", "en", "tr", "zh" }, direct = { "direct", "from", "exe" };
    if (!document.isObject() || nameTwice(text, names)) return InfoInvalid;
    const bool unclear = nameTwice(text, direct);
    const QJsonObject o = document.object();
    if (!o["format"].isDouble()) return InfoInvalid;
    if (o["format"].toDouble() != 1) return InfoNewFormat;
    UpdateInfo i;
    i.date = update_date(o["date"].toString());
    if (o["product"].toString() != QLatin1String(PRODUCT) || !i.date.isValid() || !o["viewers"].isArray()) return InfoInvalid;
    for (const QJsonValue &v : o["viewers"].toArray()) {
        UpdateEntry e;
        if (!readEntry(v.toObject(), &e)) return InfoInvalid;
        if (unclear) e.direct = UpdateEntry::Direct();
        for (const UpdateEntry &other : i.entries) if (other.viewer == e.viewer) return InfoInvalid;
        i.entries << e;
    }
    /* A date in the settings that is far ahead is damaged, and does not keep new information away for ever. */
    if (seen.isValid() && seen <= now.addDays(1) && i.date < seen) return InfoOld;
    *info = i;
    return InfoGood;
}

UpdateOffers update_offers(const UpdateInfo &info, const QString &viewer, const QString &patch)
{
    UpdateOffers o;
    const UpdateEntry *same = nullptr, *later = nullptr;
    for (const UpdateEntry &e : info.entries) {
        const int d = compare_versions(e.viewer, viewer);
        if (!d) { o.listed = true; if (compare_versions(e.patch, patch) > 0) same = &e; }
        else if (d > 0 && (!later || compare_versions(e.viewer, later->viewer) > 0)) later = &e;
    }
    if (same) o.entries << *same;
    if (later) o.entries << *later;
    return o;
}
