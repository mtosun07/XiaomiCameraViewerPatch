/* Checks src/update_info.cpp. Usage: update_test <empty folder>, with updates.txt in the current one */
#include "../src/library.h"
#include "../src/text.h"
#include "../src/update_info.h"
#include "sign.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <cstdio>
#include <random>

static int fails, checks;
#define CHECK(...) do { checks++; if (!(__VA_ARGS__)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

unsigned dl_cameras(dl_camera *, unsigned) { return 0; }
unsigned dl_clips(const char *, dl_clip *, unsigned) { return 0; }
unsigned dl_jobs(dl_job *, unsigned) { return 0; }
int dl_paused() { return 0; }
void dl_cancel(unsigned) {}
void dl_forget(const char *, DWORD, unsigned) {}
int dl_move(unsigned, const WCHAR *) { return 1; }
unsigned dl_add(const char *, dl_clip, const WCHAR *, int, int) { return 0; }

static const QByteArray SHA = QByteArray(32, '\xAB').toHex().toUpper(), MODULE = QByteArray(32, '\x1C').toHex().toUpper(), WHEN = "2026-12-30T18:00:00Z";
static const QDateTime NOW(QDate(2026, 12, 31), QTime(12, 0), Qt::UTC);
static TestKey &key() { static TestKey k; return k; }
static QVector<UpdateSource::Key> keys() { return { { 1, key().point } }; }

static QByteArray entry(const QByteArray &viewer, const QByteArray &patch, const QByteArray &more = QByteArray())
{
    return "{\"viewer\": \"" + viewer + "\", \"patch\": \"" + patch + "\", \"size\": 412345, \"sha256\": \"" + SHA + "\", \"module\": \"" + MODULE + '"' + more + '}';
}
static QByteArray text(const QByteArray &entries, const QByteArray &date = WHEN, const QByteArray &format = "1")
{
    return "{\n  \"product\": \"XiaomiCameraViewerPatch\",\n  \"format\": " + format + ",\n  \"date\": \"" + date + "\",\n  \"viewers\": [" + entries + "]\n}\n";
}
static InfoResult read(const QByteArray &file, UpdateInfo *info = nullptr, const QDateTime &seen = QDateTime()) { UpdateInfo i; return read_update_info(file, keys(), seen, NOW, info ? info : &i); }
static InfoResult readText(const QByteArray &t, UpdateInfo *info = nullptr) { return read(key().file(t), info); }

/* ---- 1. the signature ---- */

static void signature()
{
    const QByteArray t = text(entry("1.5.3.2", "1.4.0")), good = key().file(t);
    UpdateInfo i;
    CHECK(read(good, &i) == InfoGood && i.entries.size() == 1 && i.date == QDateTime(QDate(2026, 12, 30), QTime(18, 0), Qt::UTC));

    /* one bit at any place of the signed text, or something before, after or in it */
    int passed = 0;
    for (int at = good.size() - t.size(); at < good.size(); at++) { QByteArray b = good; b[at] = char(b[at] ^ 1); passed += read(b) != InfoNotVerified; }
    CHECK(passed == 0);
    CHECK(read(good + '\n') == InfoNotVerified && read(good.left(good.size() - 1)) == InfoNotVerified);
    { QByteArray b = good; CHECK(read(b.replace("\n", "\r\n")) == InfoNotVerified); }
    CHECK(read("\xEF\xBB\xBF" + good) == InfoNotVerified);

    /* no signature at all, and what only looks like one */
    CHECK(read(QByteArray()) == InfoNotVerified && read(t) == InfoNotVerified && read('\n' + t) == InfoNotVerified && read("\n\n" + t) == InfoNotVerified);
    CHECK(read(key().line(t) + '\n' + t) == InfoNotVerified);
    const QByteArray value = key().sign(t).toBase64();
    const auto with = [&](const QByteArray &line) { return read(line + "\n\n" + t); };
    CHECK(with("signature ecdsa-p256-sha256 1 " + value) == InfoGood);
    for (const QByteArray &line : { QByteArray("signature ecdsa-p256-sha256 1 "), "signature ecdsa-p256-sha256 2 " + value, "signature ecdsa-p256-sha256 01 " + value, "signature ecdsa-p256-sha256  1 " + value,
             "signature ecdsa-p256-sha512 1 " + value, "signature ml-dsa-65 1 " + value, "Signature ecdsa-p256-sha256 1 " + value, "ecdsa-p256-sha256 1 " + value, "signature ecdsa-p256-sha256 1 " + value + ' ',
             "signature ecdsa-p256-sha256 1 " + value + " x", "signature ecdsa-p256-sha256 1 " + value.left(87), "signature ecdsa-p256-sha256 1 *" + value })
        CHECK(with(line) == InfoNotVerified);
    /* the same number in the form of other programs (DER), and values that are never right */
    const QByteArray raw = key().sign(t), zero(32, 0);
    const auto number = [](QByteArray n) { if (n[0] & 0x80) n.prepend('\0'); return QByteArray("\x02", 1) + char(n.size()) + n; };
    const QByteArray both = number(raw.left(32)) + number(raw.mid(32));
    for (const QByteArray &s : { QByteArray("\x30", 1) + char(both.size()) + both, QByteArray(64, 0), zero + raw.mid(32), raw.left(32) + zero, QByteArray(64, '\xFF'), raw.mid(32) + raw.left(32), raw + raw })
        CHECK(with("signature ecdsa-p256-sha256 1 " + s.toBase64()) == InfoNotVerified);

    /* another key, also under the number of ours; a key that is no point of the curve; no key */
    const TestKey other;
    UpdateInfo x;
    CHECK(read(other.file(t)) == InfoNotVerified && read(other.file(t, 2)) == InfoNotVerified);
    CHECK(read_update_info(other.file(t, 2), { { 1, key().point }, { 2, other.point } }, QDateTime(), NOW, &x) == InfoGood);
    CHECK(read_update_info(other.file(t, 1), { { 1, key().point }, { 2, other.point } }, QDateTime(), NOW, &x) == InfoNotVerified);
    CHECK(read_update_info(good, { { 1, QByteArray(64, 1) } }, QDateTime(), NOW, &x) == InfoNotVerified && read_update_info(good, {}, QDateTime(), NOW, &x) == InfoNotVerified);

    /* several lines: one that is right is enough, among four */
    const QByteArray unknown = "signature ml-dsa-65 7 " + QByteArray(90, 'x').toBase64() + '\n', wrong = other.line(t) + '\n';
    CHECK(read(unknown + good) == InfoGood && read(wrong + good) == InfoGood && read(key().line(t) + '\n' + unknown + wrong + "what is this\n\n" + t) == InfoGood);
    CHECK(read(unknown + unknown + unknown + good) == InfoGood && read(unknown + unknown + unknown + unknown + good) == InfoNotVerified);

    /* the size counts before the signature */
    const int rest = INFO_LIMIT - good.size();
    CHECK(read(key().file(t + QByteArray(rest, ' '))) == InfoGood && read(key().file(t + QByteArray(rest + 1, ' '))) == InfoTooLarge);
    CHECK(update_sha256("abc").toHex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

/* ---- 2. the fields ---- */

static void fields()
{
    UpdateInfo i;
    const QByteArray terms = ", \"terms\": {\"en\": \"" + SHA + "\", \"tr\": \"" + MODULE + "\", \"zh\": \"" + SHA + "\"}", notes = ", \"notes\": {\"en\": \"<b>New</b>\", \"tr\": \"Yeni\", \"zh\": \"\xE6\x96\xB0\"}";
    CHECK(readText(text(entry("1.5.3.2", "1.4.0", terms + notes) + ", " + entry("1.6.0.0", "1.0.0")), &i) == InfoGood && i.entries.size() == 2);
    const UpdateEntry e = i.entries.value(0), f = i.entries.value(1);
    CHECK(e.viewer == "1.5.3.2" && e.patch == "1.4.0" && e.size == 412345 && e.sha256 == QByteArray(32, '\xAB') && e.module == QByteArray(32, '\x1C'));
    CHECK(e.terms.value("en") == QByteArray(32, '\xAB') && e.terms.value("tr") == QByteArray(32, '\x1C') && e.terms.size() == 3 && e.notes.value("en") == "<b>New</b>" && e.notes.value("zh") == QString(QChar(0x65B0)) && e.notes.size() == 3);
    CHECK(f.viewer == "1.6.0.0" && f.terms.isEmpty() && f.notes.isEmpty());
    CHECK(readText(text(QByteArray()), &i) == InfoGood && i.entries.isEmpty());

    /* a field that is not known is left alone, wherever it is */
    CHECK(readText(text(entry("1.5.3.2", "1.4.0", ", \"later\": {\"x\": [1, {\"y\": null}]}")).replace("\"format\"", "\"other\": \"a\", \"other\": \"b\", \"format\""), &i) == InfoGood && i.entries.size() == 1);

    /* what is wrong anywhere makes all of it unusable, and what was read before stays */
    const QByteArray good = text(entry("1.5.3.2", "1.4.0", terms + notes));
    const auto refused = [&](const QByteArray &from, const QByteArray &to, InfoResult r = InfoInvalid) {
        QByteArray t = good; t.replace(from, to); UpdateInfo kept; kept.date = NOW;
        const InfoResult got = readText(t, &kept); if (t == good || got != r || kept.date != NOW || !kept.entries.isEmpty()) printf("  %s => %s: %d\n", from.constData(), to.constData(), int(got));
        return t != good && got == r && kept.date == NOW && kept.entries.isEmpty();
    };
    CHECK(refused("}\n", "\n") && refused("\"viewers\"", "viewers") && refused(good, "[]") && refused(good, "1"));
    CHECK(refused("XiaomiCameraViewerPatch", "Other") && refused("\"XiaomiCameraViewerPatch\"", "null") && refused("\"product\"", "\"Product\""));
    CHECK(refused("\"format\": 1", "\"format\": 2", InfoNewFormat) && refused("\"format\": 1", "\"format\": 0", InfoNewFormat) && refused("\"format\": 1", "\"format\": \"1\"") && refused("\"format\": 1", "\"formats\": 1"));
    for (const char *d : { "2026-13-30T18:00:00Z", "2026-02-30T18:00:00Z", "2026-12-30T24:00:00Z", "2026-12-30T18:00Z", "2026-12-30 18:00:00Z", "2026-12-30T18:00:00", "2026-12-30T18:00:00+03", " 2026-12-30T18:00:00Z", "2026-12-30T18:00:00Z\\n", "+026-12-30T18:00:00Z", "2026-12-30T +8:00:00Z", "2026-12- 3T18:00:00Z", "2026-1-030T18:00:00Z", "\xD9\xA2\xD9\xA0\xD9\xA2\xD9\xA6-12-30T18:00:00Z", "" }) CHECK(refused(WHEN, d));
    CHECK(refused("\"viewers\"", "\"viewer\"") && refused("\"viewers\": [", "\"viewers\": null, \"more\": ["));
    for (const char *v : { "1.5.3", "1.5.3.2.1", "1.5.3.02", "1.5.3.x", "1.5.3.-2", "1.5.3. 2", "1.5.3.2 ", "1.5.3.123456", "1..3.2", "", "../../x" }) CHECK(refused("\"1.5.3.2\"", '"' + QByteArray(v) + '"'));
    for (const char *p : { "1.4", "1.4.0.0", "01.4.0", "1.4.0\\n", "v1.4.0", "1.4.0-rc", "" }) CHECK(refused("\"1.4.0\"", '"' + QByteArray(p) + '"'));
    CHECK(refused("\"1.4.0\"", "1.4") && refused("\"patch\"", "\"Patch\""));
    for (const char *s : { "0", "-1", "412345.5", "16777217", "1e99", "\"412345\"", "null", "true" }) CHECK(refused("412345", s));
    { QByteArray t = good; CHECK(readText(t.replace("412345", "16777216"), &i) == InfoGood && i.entries[0].size == 16777216); }
    { QByteArray t = good; CHECK(readText(t.replace("412345", "1"), &i) == InfoGood && i.entries[0].size == 1); }
    for (const char *name : { "\"sha256\": \"", "\"module\": \"", "\"en\": \"", "\"zh\": \"" }) { const QByteArray h = QByteArray(name) + (strstr(name, "module") ? MODULE : SHA); CHECK(refused(h, h.left(h.size() - 1)) && refused(h, h + 'A') && refused(h, h.left(h.size() - 1) + 'G') && refused(h, h.left(h.size() - 1) + 'a')); }
    CHECK(refused("\"sha256\"", "\"sha1\"") && refused("\"module\"", "\"modul\"") && refused(", \"zh\": \"" + SHA + '"', "") && refused(terms, ", \"terms\": null") && refused(notes, ", \"notes\": \"New\""));
    CHECK(refused("\"Yeni\"", "\"\"") && refused("\"Yeni\"", "\" \\n\"") && refused("\"Yeni\"", "5") && refused("\"tr\": \"Yeni\", ", "") && refused("Yeni", QByteArray(1001, 'x')));
    { QByteArray t = good; CHECK(readText(t.replace("Yeni", QByteArray(1000, 'x')), &i) == InfoGood && i.entries[0].notes["tr"].size() == 1000); }

    /* the same version of the app twice, and a name twice in one object: Qt would take the last one */
    CHECK(readText(text(entry("1.5.3.2", "1.4.0") + ',' + entry("1.5.3.2", "1.5.0"))) == InfoInvalid);
    CHECK(refused("\"patch\"", "\"patch\": \"1.3.0\", \"patch\"") && refused("\"patch\"", "\"p\\u0061tch\" : \"1.3.0\", \"patch\"") && refused("\"date\"", "\"date\"\n : 5, \"date\"") && refused("\"tr\": \"Yeni\"", "\"tr\": \"Yeni\", \"tr\": \"Yeni\"") && refused("\"viewers\"", "\"viewers\": [], \"viewers\""));
    CHECK(refused("\"Yeni\"", "\"\\\"\", \"tr\": \"Yeni\""));                 /* also behind a quotation mark in a text */
    /* but not in a text, or in two objects */
    CHECK(readText(text(entry("1.5.3.2", "1.4.0", ", \"notes\": {\"en\": \"patch\", \"tr\": \"\\\"patch\\\": \\\\\", \"zh\": \"{[\\\"patch\\\": \"}")), &i) == InfoGood && i.entries[0].notes["tr"] == "\"patch\": \\");
}

/* ---- 3. dates and versions ---- */

static void comparisons()
{
    const auto at = [](const char *s) { return update_date(s); };
    const QByteArray f = key().file(text(entry("1.5.3.2", "1.4.0")));
    CHECK(read(f, nullptr, at("2026-12-30T18:00:00Z")) == InfoGood && read(f, nullptr, at("2026-12-30T17:59:59Z")) == InfoGood && read(f, nullptr, at("2026-12-30T18:00:01Z")) == InfoOld);
    { UpdateInfo i; CHECK(read(f, &i, at("2026-12-30T18:00:01Z")) == InfoOld && !i.date.isValid() && i.entries.isEmpty()); }
    /* a day ahead of the clock still counts, more does not */
    CHECK(read(f, nullptr, NOW.addDays(1)) == InfoOld && read(f, nullptr, NOW.addDays(1).addSecs(1)) == InfoGood && read(f, nullptr, at("9999-01-01T00:00:00Z")) == InfoGood);
    /* what is wrong is told before that it is old */
    CHECK(read(key().file(text(entry("1.5.3.2", "1.4"))), nullptr, at("2026-12-30T18:00:01Z")) == InfoInvalid);
    CHECK(update_date_text(at("2026-12-30T18:00:00Z")) == "2026-12-30T18:00:00Z" && update_date_text(QDateTime(QDate(2026, 12, 30), QTime(21, 0), Qt::OffsetFromUTC, 3 * 3600)) == "2026-12-30T18:00:00Z");

    CHECK(compare_versions("1.10.0", "1.9.0") > 0 && compare_versions("1.9.0", "1.10.0") < 0 && compare_versions("1.4.0", "1.4.0") == 0 && compare_versions("2.0.0", "1.99.99") > 0 && compare_versions("1.5.3.10", "1.5.3.9") > 0);

    const auto offers = [](const QByteArray &entries, const char *viewer = "1.5.3.2", const char *patch = "1.9.0") {
        UpdateInfo i; CHECK(readText(text(entries), &i) == InfoGood); const UpdateOffers o = update_offers(i, viewer, patch); QStringList l(o.listed ? "listed" : "not listed"); for (const UpdateEntry &e : o.entries) l << e.viewer + ' ' + e.patch; return l.join(", ");
    };
    CHECK(offers(entry("1.5.3.2", "1.10.0")) == "listed, 1.5.3.2 1.10.0" && offers(entry("1.5.3.2", "1.9.0")) == "listed" && offers(entry("1.5.3.2", "1.8.9")) == "listed" && offers("") == "not listed");
    CHECK(offers(entry("1.5.3.1", "9.0.0")) == "not listed" && offers(entry("1.5.3.10", "0.1.0")) == "not listed, 1.5.3.10 0.1.0");
    /* the latest app, whatever the order, below the one for this app */
    CHECK(offers(entry("1.6.0.0", "1.0.0") + ',' + entry("1.10.0.0", "1.0.1") + ',' + entry("1.9.9.9", "3.0.0") + ',' + entry("1.5.3.2", "2.0.0") + ',' + entry("1.0.0.0", "4.0.0")) == "listed, 1.5.3.2 2.0.0, 1.10.0.0 1.0.1");
    CHECK(offers(entry("1.6.0.0", "1.0.0") + ',' + entry("1.5.3.2", "1.9.0")) == "listed, 1.6.0.0 1.0.0");
}

/* ---- 4. the file in the module ---- */

static void source()
{
    const QJsonObject file = text_file(GetModuleHandleW(nullptr), L"UPDATE");
    const UpdateSource s = UpdateSource::from(file);
    UpdateEntry e; e.viewer = "1.6.0.0"; e.patch = "1.0.2";
    CHECK(s.valid && s.keys.size() == 1 && s.redirects == QStringList({ "github.com", "*.githubusercontent.com" }));
    CHECK(s.info == "https://raw.githubusercontent.com/mtosun07/XiaomiCameraViewerPatch/main/updates.txt" && s.releases == "https://github.com/mtosun07/XiaomiCameraViewerPatch/releases");
    CHECK(s.packageName(e) == "XiaomiCameraViewerPatch-1.0.2-viewer-1.6.0.0.zip");
    CHECK(s.packageAddress(e) == "https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/download/viewer-1.6.0.0-v1.0.2/XiaomiCameraViewerPatch-1.0.2-viewer-1.6.0.0.zip");
    CHECK(s.termsAddress(e, "en") == "https://raw.githubusercontent.com/mtosun07/XiaomiCameraViewerPatch/viewer-1.6.0.0-v1.0.2/viewer-1.6.0.0/TERMS.md" && s.termsAddress(e, "tr").endsWith("/viewer-1.6.0.0/TERMS.tr.md") && s.termsAddress(e, "zh").endsWith("/viewer-1.6.0.0/TERMS.zh.md") && s.termsAddress(e, "de").isEmpty());

    /* The file of the repository, signed by its script. */
    QFile f("updates.txt"); CHECK(f.open(QIODevice::ReadOnly)); const QByteArray real = f.readAll();
    UpdateInfo i; CHECK(read_update_info(real, s.keys, QDateTime(), NOW, &i) == InfoGood && update_offers(i, "1.5.3.2", "1.0.0").listed);
    CHECK(read(real) == InfoNotVerified);                       /* not with another key */

    /* It is not used if something is missing. */
    CHECK(!UpdateSource::from(QJsonObject()).valid);
    for (const QString &k : file.keys()) { QJsonObject o = file; o.remove(k); CHECK(!UpdateSource::from(o).valid); }
    const auto keyWith = [&](const char *name, const QJsonValue &v) { QJsonObject k = file["keys"].toArray()[0].toObject(), o = file; k[name] = v; o["keys"] = QJsonArray({ k }); return UpdateSource::from(o).keys.size(); };
    CHECK(keyWith("number", 2) == 1 && keyWith("number", 0) == 0 && keyWith("algorithm", "rsa") == 0 && keyWith("public", "AAAA") == 0);
}

/* ---- 5. signed, but anything can be in it ---- */

static void random()
{
    std::mt19937 r(5);
    const QByteArray good = text(entry("1.5.3.2", "1.4.0", ", \"notes\": {\"en\": \"a\", \"tr\": \"b\", \"zh\": \"c\"}") + ',' + entry("1.6.0.0", "1.0.0"));
    static const char *const pieces[] = { "{", "}", "[", "]", ",", ":", "\"", "\\", "\\u00", "\"patch\":", "\"viewers\":[", "null", "-", "1e999", "9999999999999999999", "\"\"", "\xFF", "\xC3", "\"en\":{", " " };
    int read = 0, wrong = 0;
    for (int n = 0; n < 20000; n++) {
        QByteArray t = good;
        for (int k = 1 + int(r() % 4); k; k--) {
            const int at = int(r() % unsigned(t.size() + 1)); const QByteArray p = pieces[r() % (sizeof pieces / sizeof *pieces)];
            switch (r() % 4) { case 0: t.insert(at, p); break; case 1: t.remove(at, 1 + int(r() % 20)); break; case 2: t.replace(at, p.size(), p); break; default: t.insert(at, t.mid(int(r() % unsigned(t.size())), int(r() % 60))); }
            if (t.isEmpty()) t = "{";
        }
        UpdateInfo i; const InfoResult got = readText(t, &i);
        if (got == InfoNotVerified || got == InfoTooLarge) wrong++;
        if (got == InfoGood) { read++; for (const UpdateEntry &e : i.entries) if (e.size < 1 || e.size > PACKAGE_LIMIT || e.sha256.size() != 32 || e.module.size() != 32 || e.viewer.count('.') != 3 || e.patch.count('.') != 2) wrong++; }
    }
    CHECK(wrong == 0 && read > 0 && read < 20000);
    { QByteArray deep(30000, '['); CHECK(readText(deep) == InfoInvalid && readText("{\"a\":" + deep) == InfoInvalid); }
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication app(argc, argv);
    signature();
    fields();
    comparisons();
    source();
    random();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
