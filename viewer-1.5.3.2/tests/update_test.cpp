/* Checks src/update_info.cpp and src/updates.cpp. Usage: update_test <empty folder>, with updates.txt in the current one */
#include "../src/library.h"
#include "../src/text.h"
#include "../src/update_info.h"
#include "../src/updates.h"
#include "low_memory.h"
#include "sign.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <cstdio>
#include <random>
#include <string>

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

/* What it takes to put only libmiss.rec in place. If that is not clear, the rest of the entry can still be used. */
static void direct()
{
    const auto with = [](const QByteArray &d, InfoResult want = InfoGood) { UpdateInfo i; const InfoResult r = readText(text(entry("1.5.3.2", "1.5.0", ", \"direct\": " + d)), &i); return r == want && (r != InfoGood || (i.entries.size() == 1 && i.entries[0].size == 412345)) ? i.entries.value(0).direct : UpdateEntry::Direct{ "wrong", 0, QByteArray() }; };
    const QByteArray from = "\"from\": \"1.4.0\"", size = "\"size\": 912384", exe = "\"exe\": \"" + SHA + '"';
    const UpdateEntry::Direct d = with('{' + from + ", " + size + ", " + exe + '}'); CHECK(d.from == "1.4.0" && d.size == 912384 && d.exe == QByteArray(32, '\xAB'));
    { UpdateInfo i; CHECK(readText(text(entry("1.5.3.2", "1.5.0")), &i) == InfoGood && i.entries[0].direct.from.isEmpty()); }
    for (const QByteArray &x : { QByteArray("{}"), QByteArray("null"), QByteArray("[]"), QByteArray("\"1.4.0\""), '{' + from + ", " + size + '}', '{' + from + ", " + exe + '}', '{' + size + ", " + exe + '}',
             '{' + from + ", " + size + ", " + exe + ", \"files\": 2}", '{' + from + ", " + size + ", " + exe + ", \"until\": null}", '{' + from + ", " + from + ", " + size + ", " + exe + '}', '{' + from + ", " + size + ", " + exe + ", \"\\u0065xe\": \"" + MODULE + "\"}",
             "{\"from\": \"1.4\", " + size + ", " + exe + '}', "{\"from\": 1.4, " + size + ", " + exe + '}', '{' + from + ", \"size\": 0, " + exe + '}', '{' + from + ", \"size\": 16777217, " + exe + '}', '{' + from + ", \"size\": 1.5, " + exe + '}', '{' + from + ", " + size + ", \"exe\": \"" + SHA.toLower() + "\"}", '{' + from + ", " + size + ", \"exe\": \"" + SHA.mid(1) + "\"}" }) {
        const UpdateEntry::Direct none = with(x); if (!none.from.isEmpty()) printf("  %s\n", x.constData()); CHECK(none.from.isEmpty() && !none.size && none.exe.isEmpty());
    }
    const QByteArray good = '{' + from + ", " + size + ", " + exe + '}'; CHECK(with(good + ", \"direct\": " + good).from.isEmpty());        /* twice */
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
    CHECK(s.moduleAddress(e) == "https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/download/viewer-1.6.0.0-v1.0.2/libmiss.rec");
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
    for (int n = 0; n < 6000; n++) {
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
    CHECK(wrong == 0 && read > 0 && read < 6000);
    { QByteArray deep(30000, '['); CHECK(readText(deep) == InfoInvalid && readText("{\"a\":" + deep) == InfoInvalid); }
}

/* ---- 6. when a request goes out: a network that only notes what it is asked for ---- */

struct NetCall { Net::Done done; Net::Progress progress; };
static QSharedPointer<NetCall> call;                            /* the one that is on its way */
static QVector<Net::Request> asked;
static std::function<void()> release;
static bool no_thread, cancelled;
bool Net::get(const Request &r, const Done &done, const Progress &progress)
{
    if (busy() || m_stopped || no_thread) return false;
    m_call = call = QSharedPointer<NetCall>(new NetCall{ done, progress }); asked << r; cancelled = false; release = [this] { m_call.reset(); }; return true;
}
void Net::cancel() { if (m_call) cancelled = true; }
void Net::stop() { m_stopped = true; m_call.reset(); call.reset(); }

static bool answer(Net::Error e, const QByteArray &body = QByteArray(), int status = 0)
{
    if (!call) return false;
    const QSharedPointer<NetCall> c = call; call.reset(); release(); Net::Answer a; a.error = e; a.body = body; a.status = status ? status : e == Net::None ? 200 : 0; c->done(a); return true;
}
static const UpdateSource &testSource() { static const UpdateSource s = [] { UpdateSource x = UpdateSource::from(text_file(GetModuleHandleW(nullptr), L"UPDATE")); x.keys = keys(); return x; }(); return s; }
static QString ini(const char *name) { return settings().value(QString("update/") + name).toString(); }
static void put(const char *name, const QString &v) { settings().setValue(QString("update/") + name, v); }
static void fresh() { settings().clear(); asked.clear(); call.reset(); no_thread = false; }
/* One start of the app; it takes the settings of the one before. */
struct Start : Updates {
    explicit Start(const char *patch = "1.4.0") : Updates(testSource(), nullptr, "1.5.3.2", patch) {}
    /* a step every ten seconds, or every minute if it is long; answers what comes, and returns how many requests that were */
    int run(QDateTime &now, qint64 seconds, Net::Error e = Net::None, const QByteArray &body = QByteArray()) { const int before = ::asked.size(), each = seconds > 3600 ? 60 : 10; for (qint64 i = 0; i < seconds; i += each) { now = now.addSecs(each); step(now); answer(e, body); } return ::asked.size() - before; }
};
static const qint64 MINUTE = 60, HOUR = 3600, DAY = 86400;
static QByteArray news(const QByteArray &entries = entry("1.5.3.2", "1.5.0"), const QByteArray &date = WHEN) { return key().file(text(entries, date)); }

static void notice()
{
    /* Nothing goes out before the user has answered, however long that takes. */
    QDateTime now = NOW;
    fresh(); { Start s; s.shown(now); CHECK(s.noticeNeeded() && s.often() == Updates::AtStart && !s.run(now, 3 * DAY)); s.noticeShown(); CHECK(!s.noticeNeeded() && !s.run(now, DAY)); }
    { Start s; CHECK(s.noticeNeeded()); s.shown(now); s.noticeShown(); s.accept(); CHECK(ini("asked") == "1" && s.run(now, HOUR, Net::None, news()) == 1); }
    { Start s; CHECK(!s.noticeNeeded()); s.shown(now); CHECK(s.run(now, HOUR, Net::None, news()) == 1); }

    /* "Change how often": the window decides. */
    fresh(); { Start s; s.shown(now); s.noticeShown(); CHECK(!s.run(now, HOUR)); s.windowClosed(); CHECK(ini("asked").isEmpty() && !s.run(now, HOUR)); }
    { Start s; CHECK(s.noticeNeeded()); s.shown(now); s.noticeShown(); s.setOften(Updates::Weekly); CHECK(!s.run(now, HOUR) && ini("asked").isEmpty()); s.windowClosed(); CHECK(ini("asked") == "1" && s.run(now, HOUR, Net::None, news()) == 1); }
    fresh(); { Start s; s.shown(now); s.noticeShown(); s.setOften(Updates::Off); s.windowClosed(); CHECK(ini("asked") == "1" && !s.run(now, 8 * DAY)); }
    { Start s; s.shown(now); CHECK(!s.noticeNeeded() && s.often() == Updates::Off && !s.run(now, 8 * DAY)); }

    /* "Check now" is an answer, too, and works at any time, also when it is off */
    for (const char *how : { "start", "off" }) {
        fresh(); put("check", how); Start s; CHECK(!s.lastCheck().isValid() && s.checkNow(now) && asked.size() == 1 && ini("asked") == "1" && s.check() == Updates::Checking && !s.checkNow(now) && asked.size() == 1);
        CHECK(answer(Net::None, news()) && s.check() == Updates::Checked && s.lastCheck() == now); s.shown(now); CHECK(!s.run(now, 2 * DAY));     /* it was the one of this start */
    }
    fresh(); put("check", "off"); { Start s; CHECK(!s.noticeNeeded()); }        /* nothing would go out */
    fresh(); { Updates s(UpdateSource(), nullptr); s.accept(); s.shown(now); s.step(now.addDays(1)); CHECK(!s.noticeNeeded() && !s.checkNow(now) && !s.begin(UpdateEntry()) && asked.isEmpty()); }     /* no addresses */
}

static void schedule()
{
    QDateTime now = NOW;
    const auto begin = [&](const char *how) { fresh(); put("asked", "1"); if (how) put("check", how); };
    /* 15 seconds after the main window is there, once */
    begin(nullptr); { Start s; s.step(now); s.step(now.addDays(1)); CHECK(asked.isEmpty()); s.shown(now); s.shown(now.addSecs(10)); s.step(now.addSecs(14)); CHECK(asked.isEmpty()); s.step(now.addSecs(15)); s.step(now.addSecs(16)); CHECK(asked.size() == 1);
        const Net::Request r = asked.value(0); CHECK(r.address == "https://raw.githubusercontent.com/mtosun07/XiaomiCameraViewerPatch/main/updates.txt" && r.limit == 65536 && !r.size && r.seconds == 30 && r.redirects.isEmpty());
        CHECK(ini("last") == update_date_text(now.addSecs(15)) && s.check() == Updates::Checking);       /* already now, if the app ends */
        answer(Net::None, news()); CHECK(!s.run(now, 9 * DAY)); }
    /* the clock is set back meanwhile */
    begin("start"); { Start s; s.shown(now); s.step(now.addSecs(-3600)); CHECK(asked.size() == 1); }

    for (const char *how : { "daily", "weekly" }) {
        const qint64 gap = strcmp(how, "daily") ? 7 * DAY : DAY; QDateTime t = NOW;
        begin(how); { Start s; s.shown(t); CHECK(s.run(t, MINUTE, Net::None, news()) == 1 && !s.run(t, gap - 2 * MINUTE) && s.run(t, 2 * MINUTE, Net::None, news()) == 1); if (gap == DAY) { CHECK(s.run(t, 3 * DAY, Net::None, news()) == 3); } }
        const auto after = [&](const QString &last) { begin(how); put("last", last); Start s; s.shown(NOW.addSecs(-15)); s.step(NOW); return asked.size(); };
        CHECK(after(update_date_text(NOW.addSecs(1 - gap))) == 0 && after(update_date_text(NOW.addSecs(-gap))) == 1 && after(update_date_text(NOW)) == 0);
        CHECK(after(update_date_text(NOW.addSecs(1))) == 1 && after("9999-12-31T00:00:00Z") == 1 && after("nonsense") == 1);
        { begin(how); Start s; s.shown(NOW); s.step(NOW.addSecs(14)); CHECK(asked.isEmpty()); }     /* also with these it is not at once */
    }
    /* what the file says, and what it does not say */
    fresh(); { Start s; const QMap<Updates::Often, QString> words = { { Updates::AtStart, "start" }, { Updates::Daily, "daily" }, { Updates::Weekly, "weekly" }, { Updates::Off, "off" } };
        for (Updates::Often o : words.keys()) { s.setOften(o); CHECK(ini("check") == words[o] && s.often() == o); } }
    for (const char *w : { "hourly", "", "Start", "0", "start " }) { QDateTime t = NOW; begin(w); Start s; s.shown(t); CHECK(s.often() == Updates::Off && !s.run(t, 8 * DAY)); }
    /* from every day to every start: still one for this start */
    begin("daily"); { put("last", update_date_text(NOW)); QDateTime t = NOW; Start s; s.shown(t); CHECK(!s.run(t, HOUR)); s.setOften(Updates::AtStart); CHECK(s.run(t, HOUR, Net::None, news()) == 1); }

    /* no connection: once more after half an hour */
    const auto retried = [&](Net::Error e, int status, Updates::Check shown_as) {
        begin("start"); Start s; s.shown(NOW); s.step(NOW.addSecs(15)); if (!answer(e, QByteArray(), status) || s.check() != shown_as) return -1;
        s.step(NOW.addSecs(15 + 30 * MINUTE - 1)); if (asked.size() != 1) return -2;
        s.step(NOW.addSecs(15 + 30 * MINUTE)); const int n = asked.size() - 1; answer(e, QByteArray(), status); QDateTime t = NOW.addSecs(HOUR); return n + 100 * s.run(t, 3 * DAY);
    };
    for (Net::Error e : { Net::NoConnection, Net::TimedOut, Net::NoMemory }) CHECK(retried(e, 0, Updates::NoConnection) == 1);
    CHECK(retried(Net::NotSecure, 0, Updates::NotSecure) == 1);
    for (int status : { 404, 429, 500, 503 }) CHECK(retried(Net::BadStatus, status, Updates::NoConnection) == 1);
    for (int status : { 204, 400, 401, 403, 407, 499 }) CHECK(retried(Net::BadStatus, status, Updates::NotReadable) == 0);
    for (Net::Error e : { Net::Redirected, Net::WrongSize, Net::BadAddress }) CHECK(retried(e, 0, Updates::NotReadable) == 0);
    /* then again at the usual time, counted from the last attempt */
    begin("daily"); { QDateTime t = NOW; Start s; s.shown(t); CHECK(s.run(t, 40 * MINUTE, Net::NoConnection) == 2 && !s.run(t, 23 * HOUR, Net::NoConnection) && s.run(t, HOUR, Net::NoConnection) == 1); }
    /* one that works then is the last one; not if it is turned off; not after a check that the user wanted */
    begin("start"); { QDateTime t = NOW; Start s; s.shown(t); CHECK(s.run(t, MINUTE, Net::NoConnection) == 1 && s.run(t, HOUR, Net::None, news()) == 1 && s.check() == Updates::Checked && !s.run(t, DAY)); }
    begin("start"); { QDateTime t = NOW; Start s; s.shown(t); CHECK(s.run(t, MINUTE, Net::NoConnection) == 1); s.setOften(Updates::Off); CHECK(!s.run(t, DAY)); s.setOften(Updates::AtStart); CHECK(!s.run(t, DAY)); }
    begin("start"); { QDateTime t = NOW; Start s; s.shown(t); CHECK(s.run(t, MINUTE, Net::NoConnection) == 1 && s.checkNow(t) && answer(Net::NoConnection) && !s.run(t, DAY)); }
    begin("start"); no_thread = true; { Start s; CHECK(!s.checkNow(NOW) && s.check() == Updates::NoConnection); no_thread = false; CHECK(s.checkNow(NOW)); }
    /* after the end nothing goes out */
    begin("start"); { QDateTime t = NOW; Start s; s.shown(t); s.stop(); CHECK(!s.run(t, DAY) && !s.checkNow(t)); }
}

/* ---- 7. what is known ---- */

static void known()
{
    const auto names = [](const QVector<UpdateEntry> &l) { QStringList n; for (const UpdateEntry &e : l) n << e.viewer + ' ' + e.patch; return n.join(", "); };
    const auto look = [](Start &s, const QByteArray &body, const QDateTime &now = NOW) { return s.checkNow(now) && answer(Net::None, body) ? s.check() : Updates::NotChecked; };
    const QByteArray both = entry("1.5.3.2", "1.5.0") + ',' + entry("1.6.0.0", "1.0.0");
    fresh();
    { Start s; CHECK(!s.available() && !s.informed() && s.news().isEmpty() && !s.infoDate().isValid()); const int v = s.version();
      CHECK(look(s, news()) == Updates::Checked && s.version() != v && s.informed() && s.available() && names(s.news()) == "1.5.3.2 1.5.0" && ini("date") == WHEN && s.infoDate() == update_date(WHEN));
      s.told(); CHECK(s.news().isEmpty() && s.available() && names(s.offers().entries) == "1.5.3.2 1.5.0"); }
    /* told once, but known in the next start, also before it has looked */
    { Start s; CHECK(s.available() && !s.informed() && s.lastCheck() == NOW && s.infoDate() == update_date(WHEN) && s.check() == Updates::NotChecked); CHECK(look(s, news()) == Updates::Checked && s.news().isEmpty());
      CHECK(look(s, news(both)) == Updates::Checked && names(s.news()) == "1.6.0.0 1.0.0"); s.told(); CHECK(s.news().isEmpty()); }
    { Start s("1.5.0"); CHECK(s.available()); }                 /* the one for the later app is still there */
    fresh(); { Start s; look(s, news()); s.told(); } { Start s("1.5.0"); CHECK(!s.available()); } { Start s("1.10.0"); CHECK(!s.available()); } { Start s("1.4.9"); CHECK(s.available()); }
    { put("told", "nonsense"); Start s; CHECK(!s.available()); put("told", "1.5.3.1-9.0.0"); CHECK(!s.available()); }
    /* one that was withdrawn is forgotten, and told again if it comes back */
    fresh(); { Start s; look(s, news(both)); s.told(); CHECK(look(s, news(entry("1.5.3.2", "1.4.0") + ',' + entry("1.6.0.0", "1.0.0"), "2026-12-30T19:00:00Z")) == Updates::Checked && ini("told") == "1.6.0.0-1.0.0"); look(s, news(QByteArray(), "2026-12-30T20:00:00Z")); CHECK(!s.available() && s.informed() && !s.offers().listed); }
    { Start s; CHECK(!s.available()); look(s, news(both, "2026-12-30T21:00:00Z")); CHECK(s.news().size() == 2); }

    /* older than what was here before, also in an earlier start */
    { Start s; CHECK(look(s, news()) == Updates::OldInfo && !s.informed() && ini("date") == "2026-12-30T21:00:00Z"); }
    put("date", "2027-06-01T00:00:00Z"); { Start s; CHECK(look(s, news()) == Updates::Checked && ini("date") == WHEN); }
    put("date", "nonsense"); { Start s; CHECK(look(s, news()) == Updates::Checked && ini("date") == WHEN); }

    /* What cannot be used changes nothing, but if it may have been changed by somebody nothing is offered any more. */
    fresh(); { Start s; look(s, news()); s.told(); const QByteArray good = news(); QByteArray bad = good; bad[bad.size() - 3] = ' ';
      CHECK(look(s, key().file(text(entry("1.5.3.2", "1.6")))) == Updates::NotReadable && s.offers().entries.size() == 1);
      CHECK(look(s, key().file(text(QByteArray(), WHEN, "2"))) == Updates::NewFormat && s.offers().entries.size() == 1);
      CHECK(s.checkNow(NOW) && answer(Net::NoConnection) && s.offers().entries.size() == 1 && ini("told") == "1.5.3.2-1.5.0");
      bad = good; bad[bad.size() - 2] = ' '; CHECK(look(s, bad) == Updates::NotVerified && s.offers().entries.isEmpty() && !s.informed() && s.news().isEmpty() && ini("date") == WHEN); }
}

/* ---- 8. the package ---- */

static int writes; static DWORD write_error; static int write_short; static QString write_path; static bool write_closed;
static BOOL WINAPI fakeWrite(HANDLE f, LPCVOID d, DWORD n, LPDWORD done, LPOVERLAPPED o)
{
    writes++;
    if (!write_path.isEmpty()) {                                /* nobody else gets it now, and it has its mark already */
        const HANDLE h = CreateFileW(LPCWSTR(nativePath(write_path).utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        write_closed = h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION && GetFileAttributesW(LPCWSTR(nativePath(write_path + ":Zone.Identifier").utf16())) != INVALID_FILE_ATTRIBUTES; if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    if (write_error) { WriteFile(f, d, n / 2, done, o); SetLastError(write_error); return FALSE; }
    return WriteFile(f, d, n - DWORD(write_short), done, o);
}
/* Also of a stream, and with a long path. */
static QByteArray content(const QString &path)
{
    const HANDLE f = CreateFileW(LPCWSTR(nativePath(path).utf16()), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); if (f == INVALID_HANDLE_VALUE) return "none";
    QByteArray b(200000, 0); DWORD n = 0; ReadFile(f, b.data(), DWORD(b.size()), &n, nullptr); CloseHandle(f); return b.left(int(n));
}
static void touch(const QString &path, const QByteArray &data) { QDir().mkpath(QFileInfo(path).path()); QFile f(path); CHECK(f.open(QIODevice::WriteOnly) && f.write(data) == data.size()); }
static QStringList tree(const QString &dir) { QStringList l; QDirIterator i(dir, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories); while (i.hasNext()) l << QDir(dir).relativeFilePath(i.next()); l.sort(); return l; }

static void package(const QString &root)
{
    static const QString NAME = "XiaomiCameraViewerPatch-1.5.0-viewer-1.5.3.2", ZIP = NAME + ".zip";
    const QByteArray data = "PK" + QByteArray(100000, 'z') + '\0' + "end"; int number = 0;
    UpdateEntry e; e.viewer = "1.5.3.2"; e.patch = "1.5.0"; e.size = data.size(); e.sha256 = update_sha256(data); e.module = QByteArray(32, 'm');
    const auto place = [&] { const QString d = root + "/down " + QString::number(++number) + QString::fromUtf8(" \xC4\xB0\xE6\x96\xB0"); QDir().mkpath(d); return d; };
    const auto get = [&](Start &s, const QString &dir, Net::Error error = Net::None, const QByteArray *body = nullptr, int status = 0) { return s.begin(e, dir) && s.download().state == Updates::Loading && answer(error, error ? QByteArray() : body ? *body : data, status) ? s.download().state : Updates::NothingSaved; };
    Updates::writeFile = fakeWrite; fresh();

    { const QString d = place(), file = d + '/' + NAME + '/' + ZIP; Start s; int v = s.version(); write_path = file;
      CHECK(s.download().state == Updates::NothingSaved && s.begin(e, QDir::toNativeSeparators(d)) && s.version() != v && !s.begin(e, d) && asked.size() == 1);
      const Net::Request r = asked.value(0); CHECK(r.address == "https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/download/viewer-1.5.3.2-v1.5.0/" + ZIP && r.size == data.size() && r.seconds == 300 && r.redirects == QStringList({ "github.com", "*.githubusercontent.com" }));
      v = s.version(); call->progress(5000); CHECK(s.download().bytes == 5000 && s.version() != v && tree(d).isEmpty());        /* nothing is on the disk until all of it is right */
      v = s.version(); CHECK(answer(Net::None, data) && s.version() != v && s.download().state == Updates::Saved && s.download().file == file && s.download().entry.module == e.module);
      CHECK(content(file) == data && tree(d) == QStringList({ NAME, NAME + '/' + ZIP }) && content(file + ":Zone.Identifier") == "[ZoneTransfer]\r\nZoneId=3\r\n" && writes == 1); CHECK(write_closed); write_path.clear();
      /* it is there already: not written again */
      CHECK(get(s, d) == Updates::Saved && s.download().file == file && writes == 1 && tree(d).size() == 2);
      /* another file with this name stays as it is */
      QByteArray other = data; other[9] = 'y'; touch(file, other); CHECK(get(s, d) == Updates::Saved && s.download().file == d + '/' + NAME + " (2)/" + ZIP && content(file) == other && content(s.download().file) == data);
      touch(s.download().file, data + "more"); touch(d + '/' + NAME + " (3)", "a file"); CHECK(get(s, d) == Updates::Saved && s.download().file == d + '/' + NAME + " (4)/" + ZIP && content(d + '/' + NAME + " (3)") == "a file"); }
    { const QString d = place(); touch(d + '/' + NAME + "/mine.txt", "x"); Start s; CHECK(get(s, d) == Updates::Saved && s.download().file == d + '/' + NAME + '/' + ZIP && content(d + '/' + NAME + "/mine.txt") == "x"); }
    { const QString d = place() + "/not/yet"; Start s; CHECK(get(s, d) == Updates::Saved && content(d + '/' + NAME + '/' + ZIP) == data); }
    { const QString d = place() + '/' + QString(120, 'l') + '/' + QString(120, 'm'); Start s; CHECK(get(s, d) == Updates::Saved && s.download().file.size() > 300); CHECK(content(s.download().file) == data); }
    /* a link in the place of the file is not followed; only where this account may make one */
    { const QString d = place(), file = d + '/' + NAME + '/' + ZIP, target = d + "/target.txt"; QDir().mkpath(d + '/' + NAME);
      if (CreateSymbolicLinkW(LPCWSTR(QDir::toNativeSeparators(file).utf16()), LPCWSTR(QDir::toNativeSeparators(target).utf16()), 2)) { Start s; CHECK(get(s, d) == Updates::Saved && s.download().file.contains("(2)") && !QFile::exists(target)); } }

    /* not what was signed: nothing at all comes to the disk */
    { const QString d = place(); Start s; writes = 0; QByteArray b = data; b[50] = char(b[50] ^ 1);
      CHECK(get(s, d, Net::None, &b) == Updates::SaveNotExpected); b = data + 'x'; CHECK(get(s, d, Net::None, &b) == Updates::SaveNotExpected); b = data.left(data.size() - 1); CHECK(get(s, d, Net::None, &b) == Updates::SaveNotExpected); b.clear(); CHECK(get(s, d, Net::None, &b) == Updates::SaveNotExpected);
      CHECK(get(s, d, Net::WrongSize) == Updates::SaveNotExpected && get(s, d, Net::Redirected) == Updates::SaveNotExpected && get(s, d, Net::NotSecure) == Updates::SaveNotSecure);
      for (Net::Error n : { Net::NoConnection, Net::TimedOut, Net::NoMemory, Net::BadAddress }) CHECK(get(s, d, n) == Updates::SaveNoConnection);
      CHECK(get(s, d, Net::BadStatus, nullptr, 404) == Updates::SaveNoConnection && tree(d).isEmpty() && !writes && s.download().file.isEmpty()); }

    /* errors of the drive: nothing is left, and what was there stays */
    { const QString d = place(); Start s; const auto with = [&](DWORD error, int less) { write_error = error; write_short = less; const Updates::Save r = get(s, d); write_error = 0; write_short = 0; return r; };
      for (DWORD w : { DWORD(ERROR_DISK_FULL), DWORD(ERROR_HANDLE_DISK_FULL), DWORD(ERROR_DISK_QUOTA_EXCEEDED) }) CHECK(with(w, 0) == Updates::SaveNoSpace && tree(d).isEmpty());
      CHECK(with(0, 1) == Updates::SaveNoSpace && tree(d).isEmpty() && with(ERROR_WRITE_FAULT, 0) == Updates::SaveNotWritten && s.download().file == d && tree(d).isEmpty());
      touch(d + '/' + NAME + "/mine.txt", "x"); CHECK(with(ERROR_DISK_FULL, 0) == Updates::SaveNoSpace && tree(d) == QStringList({ NAME, NAME + "/mine.txt" })); }
    { const QString d = place(); touch(d + "/file", "x"); Start s; CHECK(get(s, d + "/file") == Updates::SaveNotWritten && s.download().file == d + "/file" && tree(d) == QStringList("file")); }

    /* cancelled */
    { const QString d = place(); Start s; s.cancel(); CHECK(s.download().state == Updates::NothingSaved && s.begin(e, d)); s.cancel(); CHECK(cancelled && !s.begin(e, d) && answer(Net::Cancelled) && s.download().state == Updates::SaveCancelled && tree(d).isEmpty()); CHECK(get(s, d) == Updates::Saved); s.cancel(); CHECK(s.download().state == Updates::Saved); }
    /* one request at a time: it waits for a check, whatever comes of that */
    for (Net::Error n : { Net::None, Net::NoConnection }) { const QString d = place(); asked.clear(); Start s; CHECK(s.checkNow(NOW) && s.begin(e, d) && asked.size() == 1 && s.download().state == Updates::Loading); CHECK(answer(n, news()) && asked.size() == 2 && asked[1].size == data.size() && answer(Net::None, data) && s.download().state == Updates::Saved); }
    { const QString d = place(); asked.clear(); Start s; CHECK(s.checkNow(NOW) && s.begin(e, d)); s.cancel(); CHECK(!cancelled && s.download().state == Updates::SaveCancelled && answer(Net::None, news()) && s.check() == Updates::Checked && asked.size() == 1); }
    { const QString d = place(); asked.clear(); put("asked", "1"); Start s; QDateTime t = NOW; s.shown(t); CHECK(s.begin(e, d) && !s.checkNow(t)); for (int i = 0; i < 100; i++) s.step(t = t.addSecs(60)); CHECK(asked.size() == 1 && answer(Net::None, data)); s.step(t); CHECK(asked.size() == 2 && s.check() == Updates::Checking && s.download().state == Updates::Saved); }
    { const QString d = place(); Start s; CHECK(s.begin(e, d)); s.stop(); CHECK(!answer(Net::None, data) && tree(d).isEmpty()); }
    { no_thread = true; Start s; CHECK(s.begin(e, root) && s.download().state == Updates::SaveNoConnection); no_thread = false; }
    CHECK(Updates::ownDownloads());                             /* the tests run with the account of the desktop */
}

/* ---- 9. updated user agreement text ---- */

static void termsLoading()
{
    fresh();
    const QByteArray localEn = text_data(GetModuleHandleW(nullptr), L"TERMS_EN"), localTr = text_data(GetModuleHandleW(nullptr), L"TERMS_TR"), localZh = text_data(GetModuleHandleW(nullptr), L"TERMS_ZH");
    CHECK(!localEn.isEmpty() && !localTr.isEmpty() && !localZh.isEmpty() && !text_data(GetModuleHandleW(nullptr), L"LICENSE").isEmpty());
    CHECK(!localEn.contains('\r') && !localTr.contains('\r') && !localZh.contains('\r'));

    UpdateEntry e; e.viewer = "1.5.3.2"; e.patch = "1.5.0"; e.size = 1000; e.sha256 = QByteArray(32, '\xAA'); e.module = QByteArray(32, '\xBB');
    { Start s; const Updates::Terms t = s.terms(e, "en", localEn); CHECK(t.state == Updates::TermsLocal && t.text == QString::fromUtf8(localEn) && !s.loadTerms(e, "en", localEn) && asked.isEmpty()); }

    /* Same hash as embedded: stays local, no request. */
    e.terms["en"] = update_sha256(localEn); e.terms["tr"] = update_sha256(localTr); e.terms["zh"] = update_sha256(localZh);
    { Start s; const Updates::Terms t = s.terms(e, "tr", localTr); CHECK(t.state == Updates::TermsLocal && t.text == QString::fromUtf8(localTr) && !s.loadTerms(e, "tr", localTr) && asked.isEmpty()); }

    /* Different hash: fetched on the same single-request queue (64 KB, no redirects) and verified by SHA-256. */
    const QByteArray newTr = "Yeni sozlesme v2\n", newEn = "New agreement v2\n";
    e.terms["tr"] = update_sha256(newTr); e.terms["en"] = update_sha256(newEn);
    {
        Start s;
        CHECK(s.terms(e, "tr", localTr).state == Updates::TermsNeeded);
        const int v0 = s.version();
        CHECK(s.loadTerms(e, "tr", localTr) && s.version() != v0 && s.terms(e, "tr", localTr).state == Updates::TermsLoading && asked.size() == 1);
        const Net::Request r = asked.last();
        CHECK(r.address == "https://raw.githubusercontent.com/mtosun07/XiaomiCameraViewerPatch/viewer-1.5.3.2-v1.5.0/viewer-1.5.3.2/TERMS.tr.md" && r.limit == INFO_LIMIT && !r.size && r.seconds == 30 && r.redirects.isEmpty());
        /* Wrong bytes rejected; stays failed until retried. */
        CHECK(answer(Net::None, "tampered") && s.terms(e, "tr", localTr).state == Updates::TermsFailed);
        /* Network error / oversized / redirected rejected. */
        for (Net::Error err : { Net::NoConnection, Net::NotSecure, Net::WrongSize, Net::Redirected }) {
            CHECK(s.loadTerms(e, "tr", localTr) && answer(err) && s.terms(e, "tr", localTr).state == Updates::TermsFailed);
        }
        /* Valid bytes accepted and cached. */
        CHECK(s.loadTerms(e, "tr", localTr) && answer(Net::None, newTr));
        const Updates::Terms t = s.terms(e, "tr", localTr);
        CHECK(t.state == Updates::TermsReady && t.text == QString::fromUtf8(newTr) && !s.loadTerms(e, "tr", localTr));
    }

    /* Queueing with checkNow and switching language mid-request. */
    {
        asked.clear(); Start s;
        CHECK(s.checkNow(NOW) && asked.size() == 1);
        CHECK(s.loadTerms(e, "tr", localTr) && asked.size() == 1 && s.terms(e, "tr", localTr).state == Updates::TermsLoading);
        CHECK(answer(Net::None, news()) && asked.size() == 2 && asked[1].address.endsWith("/TERMS.tr.md"));
        /* Switching language cancels the old terms fetch and starts the new one once cancelled. */
        CHECK(s.loadTerms(e, "en", localEn) && cancelled && s.terms(e, "en", localEn).state == Updates::TermsLoading);
        CHECK(answer(Net::Cancelled) && asked.size() == 3 && asked[2].address.endsWith("/TERMS.md"));
        CHECK(answer(Net::None, newEn) && s.terms(e, "en", localEn).state == Updates::TermsReady && s.terms(e, "tr", localTr).state == Updates::TermsNeeded);
    }

    /* Unknown language or stop() fails cleanly with no request. */
    { Start s; CHECK(s.terms(e, "de", localEn).state == Updates::TermsFailed && !s.loadTerms(e, "de", localEn)); s.stop(); CHECK(s.loadTerms(e, "tr", localTr) && s.terms(e, "tr", localTr).state == Updates::TermsFailed); }
}

/* ---- 10. a new module in the place of the one that is running ---- */

static int replaces; static DWORD replace_error; static int replace_fails; static bool replace_half, replace_damages, write_damages;
static DWORD holds = ~0u; static HANDLE held = INVALID_HANDLE_VALUE;       /* another program opens the new one at once, and shares this */
static int unreadable;                                          /* so many times nobody can open a file to compare it */
static HANDLE WINAPI fakeOpen(LPCWSTR p, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES x, DWORD d, DWORD f, HANDLE t) { if (unreadable && held != INVALID_HANDLE_VALUE) { unreadable--; SetLastError(ERROR_SHARING_VIOLATION); return INVALID_HANDLE_VALUE; } return CreateFileW(p, a, s, x, d, f, t); }
static void letGo() { if (held != INVALID_HANDLE_VALUE) CloseHandle(held); held = INVALID_HANDLE_VALUE; }
static BOOL WINAPI fakeReplace(LPCWSTR a, LPCWSTR b, LPCWSTR c, DWORD f, LPVOID x, LPVOID y)
{
    replaces++;
    if (replace_half) { MoveFileExW(a, c, 0); SetLastError(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2); return FALSE; }     /* as Windows can leave it */
    if (replace_fails) { replace_fails--; SetLastError(replace_error); return FALSE; }
    const BOOL ok = ReplaceFileW(a, b, c, f, x, y);
    if (replace_damages) { const HANDLE h = CreateFileW(a, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr); DWORD n; WriteFile(h, "damaged", 7, &n, nullptr); CloseHandle(h); }
    if (ok && holds != ~0u) held = CreateFileW(a, GENERIC_READ, holds, nullptr, OPEN_EXISTING, 0, nullptr);
    return ok;
}
static BOOL WINAPI shortWrite(HANDLE f, LPCVOID d, DWORD n, LPDWORD done, LPOVERLAPPED o) { if (write_damages) { const QByteArray other(int(n), 0); return WriteFile(f, other.constData(), n, done, o); } if (write_error) { WriteFile(f, d, n / 2, done, o); SetLastError(write_error); return FALSE; } return WriteFile(f, d, n - DWORD(write_short), done, o); }

/* A folder like that of the app, with a module that is loaded from it. */
struct Folder {
    QString dir; InstallPlace place; QByteArray old, exe = "MZ the patched EXE"; HMODULE loaded;
    explicit Folder(const QString &d) : dir(d)
    {
        QDir().mkpath(d); WCHAR system[MAX_PATH]; GetSystemDirectoryW(system, MAX_PATH);
        place = { d + "/Xiaomi Camera Viewer.exe", d + "/libmiss.rec" }; old = content(QDir::fromNativeSeparators(QString::fromWCharArray(system)) + "/version.dll"); touch(place.module, old); touch(place.exe, exe);
        loaded = LoadLibraryW(LPCWSTR(QDir::toNativeSeparators(place.module).utf16())); CHECK(loaded && old.size() > 1000);
    }
    ~Folder() { if (loaded) FreeLibrary(loaded); }
    void restart() { FreeLibrary(loaded); loaded = nullptr; }
    QByteArray now() const { return content(place.module); }
    QStringList files() const { QStringList l = tree(dir); l.removeOne("Xiaomi Camera Viewer.exe"); return l; }
};

static void place(const QString &root)
{
    static const QStringList BOTH = { "libmiss.rec", "libmiss.rec.old" }, ONE("libmiss.rec");
    const QByteArray data = "MZ" + QByteArray(5000, 'n'), later = "MZ" + QByteArray(6000, 'l'); int number = 0;
    const auto dir = [&] { return root + "/app " + QString::number(++number); };
    install_replace = fakeReplace; install_write = shortWrite; install_open = fakeOpen; static const std::wstring own = L"Local\\update-test-" + std::to_wstring(GetCurrentProcessId()); install_lock = own.c_str();
    /* while the old one is loaded; and once more, before and after the next start */
    { Folder f(dir()); CHECK(install_module(f.place, data) == InstallDone && f.now() == data && f.files() == BOTH && content(f.place.module + ".old") == f.old);
      CHECK(install_module(f.place, later) == InstallWaits && f.now() == data && f.files() == BOTH); f.restart(); CHECK(install_module(f.place, later) == InstallDone && f.now() == later && content(f.place.module + ".old") == data && f.files() == BOTH); }
    { Folder f(dir()); touch(f.place.module + ".new", "half of one"); CHECK(install_module(f.place, data) == InstallDone && f.now() == data && f.files() == BOTH); }
    /* open for a moment, and for longer */
    { Folder f(dir()); for (DWORD e : { DWORD(ERROR_SHARING_VIOLATION), DWORD(ERROR_UNABLE_TO_REMOVE_REPLACED) }) { replaces = 0; replace_error = e; replace_fails = 100; CHECK(install_module(f.place, data) == InstallFailed && replaces == 5 && f.now() == f.old && f.files() == ONE); }
      replaces = 0; replace_fails = 4; CHECK(install_module(f.place, data) == InstallDone && replaces == 5 && f.now() == data); replace_fails = 0; }
    /* Windows stops after it has renamed the old one: that comes back */
    { Folder f(dir()); replace_half = true; replaces = 0; CHECK(install_module(f.place, data) == InstallFailed && replaces == 1 && f.now() == f.old && f.files() == ONE); replace_half = false; }
    /* another content than the one that was written, before and after it is in place */
    { Folder f(dir()); write_damages = true; replaces = 0; CHECK(install_module(f.place, data) == InstallFailed && !replaces && f.now() == f.old && f.files() == ONE); write_damages = false; replace_damages = true; CHECK(install_module(f.place, data) == InstallFailed && f.now() == f.old && f.files() == ONE); replace_damages = false; }
    const auto signedFor = [&](const Folder &f) { return "{\"viewer\": \"1.5.3.2\", \"patch\": \"1.5.0\", \"size\": 999, \"sha256\": \"" + SHA + "\", \"module\": \"" + update_sha256(data).toHex().toUpper() + "\", \"direct\": {\"from\": \"1.4.0\", \"size\": " + QByteArray::number(data.size()) + ", \"exe\": \"" + update_sha256(f.exe).toHex().toUpper() + "\"}}"; };
    /* it is in place, but nobody can look at it: it was right before it got its name. The old one is not said to be there, and the new one is watched */
    { Folder f(dir()); holds = 0; CHECK(install_module(f.place, data) == InstallUnseen); CHECK(held != INVALID_HANDLE_VALUE); letGo(); CHECK(f.now() == data && f.files() == BOTH); }
    { Folder f(dir()); fresh(); Start s; s.setPlace(f.place); const QByteArray e = signedFor(f);      CHECK(s.checkNow(NOW) && answer(Net::None, news(e)) && s.install(s.offers().entries.value(0), NOW) && answer(Net::None, news(e)) && answer(Net::None, data)); CHECK(s.download().state == Updates::Installed && s.installed() == "1.5.0"); s.step(NOW); letGo(); s.step(NOW); CHECK(s.installed() == "1.5.0" && f.now() == data);
      QFile::remove(f.place.module); s.step(NOW); CHECK(f.now() == f.old && s.download().state == Updates::NotInstalled); }
    /* only for a moment, and then it has another content: seen in time, as long as it can be deleted. If not, the window has to say so, and it is tried again */
    { Folder f(dir()); replace_damages = true; holds = FILE_SHARE_READ | FILE_SHARE_DELETE; unreadable = 4; CHECK(install_module(f.place, data) == InstallFailed && !unreadable); letGo(); CHECK(f.now() == f.old && f.files() == ONE);
      holds = FILE_SHARE_READ; unreadable = 4; CHECK(install_module(f.place, data) == InstallDamaged && !unreadable && install_keep(f.place, true) == InstallDamaged && f.files() == BOTH); letGo(); CHECK(install_keep(f.place, true) == InstallFailed && f.now() == f.old && f.files() == ONE); }
    { Folder f(dir()); fresh(); Start s; s.setPlace(f.place); const QByteArray e = signedFor(f); CHECK(s.checkNow(NOW) && answer(Net::None, news(e)) && s.install(s.offers().entries.value(0), NOW) && answer(Net::None, news(e)) && answer(Net::None, data));
      CHECK(s.broken() && s.installed().isEmpty() && ini("installed").isEmpty()); s.step(NOW); s.step(NOW); CHECK(s.broken() && f.files() == BOTH);
      /* another try would only fail, and the window would no longer say what to do */
      asked.clear(); const UpdateEntry again = s.offers().entries.value(0); CHECK(again.patch == "1.5.0" && !s.canInstall(again) && !s.install(again, NOW) && asked.isEmpty()); if (call) { answer(Net::None, news(e)); answer(Net::None, data); } CHECK(s.broken());
      letGo(); s.step(NOW); CHECK(!s.broken() && s.download().state == Updates::NotInstalled && f.now() == f.old && f.files() == ONE); }
    /* it cannot be opened for longer, and has another content then: seen as soon as it can be opened, also if it cannot be deleted even then */
    for (const bool stays : { false, true }) { Folder f(dir()); fresh(); Start s; s.setPlace(f.place); const QByteArray e = signedFor(f); holds = 0; CHECK(s.checkNow(NOW) && answer(Net::None, news(e)) && s.install(s.offers().entries.value(0), NOW) && answer(Net::None, news(e)) && answer(Net::None, data)); s.step(NOW); CHECK(s.installed() == "1.5.0" && !s.broken());
      CHECK(s.begin(s.offers().entries.value(0), f.dir + "/other")); s.cancel(); answer(Net::Cancelled); letGo(); if (stays) held = CreateFileW(LPCWSTR(QDir::toNativeSeparators(f.place.module).utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
      s.step(NOW); CHECK(s.broken() == stays && s.installed().isEmpty() && ini("installed").isEmpty()); letGo(); s.step(NOW); CHECK(!s.broken() && s.download().state == Updates::NotInstalled && f.now() == f.old && f.files() == ONE); }
    replace_damages = false;
    holds = ~0u;
    /* hardly any memory is left once the module has been read from the network */
    { Folder f(dir()); const QByteArray large = "MZ" + QByteArray(12 << 20, 'g'); InstallResult r = InstallFailed; try { const LowMemory low(4 << 20); r = install_module(f.place, large); } catch (const std::bad_alloc &) {} CHECK(r == InstallDone && same_file(f.place.module, large) && f.files() == BOTH); }
    /* the drive */
    { Folder f(dir()); for (DWORD e : { DWORD(ERROR_DISK_FULL), DWORD(ERROR_WRITE_FAULT) }) { write_error = e; CHECK(install_module(f.place, data) == (e == ERROR_DISK_FULL ? InstallNoSpace : InstallFailed) && f.now() == f.old && f.files() == ONE); }
      write_error = 0; write_short = 1; CHECK(install_module(f.place, data) == InstallNoSpace && f.files() == ONE); write_short = 0; CHECK(install_module(f.place, QByteArray()) == InstallFailed && f.now() == f.old); }
    /* two at the same time */
    { Folder f(dir()); const HANDLE m = CreateMutexW(nullptr, FALSE, install_lock); HANDLE has = CreateEventW(nullptr, TRUE, FALSE, nullptr), go = CreateEventW(nullptr, TRUE, FALSE, nullptr); struct W { HANDLE m, has, go; } w = { m, has, go };
      const HANDLE t = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { W *x = static_cast<W *>(p); WaitForSingleObject(x->m, INFINITE); SetEvent(x->has); WaitForSingleObject(x->go, INFINITE); ReleaseMutex(x->m); return 0; }, &w, 0, nullptr); WaitForSingleObject(has, INFINITE);
      CHECK(install_module(f.place, data) == InstallFailed && f.now() == f.old && f.files() == ONE); SetEvent(go); WaitForSingleObject(t, INFINITE); CloseHandle(t); CloseHandle(m); CHECK(install_module(f.place, data) == InstallDone); CloseHandle(has); CloseHandle(go); }
    /* taken away afterwards */
    { Folder f(dir()); CHECK(install_module(f.place, data) == InstallDone && install_keep(f.place) == InstallDone && f.now() == data); QFile::remove(f.place.module); CHECK(install_keep(f.place) == InstallFailed && f.now() == f.old && f.files() == ONE); f.restart(); QFile::remove(f.place.module); CHECK(install_keep(f.place) == InstallBroken); }
    /* other places */
    { Folder f(dir()); InstallPlace p = f.place; CHECK(install_place_good(p)); p.module = f.dir + "/other.rec"; touch(p.module, "x"); CHECK(!install_place_good(p) && install_module(p, data) == InstallFailed); p = f.place; p.exe = f.dir + "/sub/a.exe"; CHECK(!install_place_good(p)); CHECK(!install_place_good(InstallPlace())); p = f.place; p.module = f.dir + "/sub/libmiss.rec"; p.exe = f.dir + "/sub/a.exe"; CHECK(!install_place_good(p));
      const QString link = f.dir + "/link"; if (CreateSymbolicLinkW(LPCWSTR(QDir::toNativeSeparators(link).utf16()), LPCWSTR(QDir::toNativeSeparators(f.dir).utf16()), 3)) CHECK(!install_place_good({ link + "/Xiaomi Camera Viewer.exe", link + "/libmiss.rec" })); }

    /* ---- wanted by the user ---- */
    const auto entries = [&](const Folder &f, const QByteArray &patch = "1.5.0", const QByteArray &from = "1.4.0", const QByteArray &viewer = "1.5.3.2") {
        return "{\"viewer\": \"" + viewer + "\", \"patch\": \"" + patch + "\", \"size\": 999, \"sha256\": \"" + SHA + "\", \"module\": \"" + update_sha256(data).toHex().toUpper() + "\", \"direct\": {\"from\": \"" + from + "\", \"size\": " + QByteArray::number(data.size()) + ", \"exe\": \"" + update_sha256(f.exe).toHex().toUpper() + "\"}}"; };
    const auto look = [&](Start &s, const QByteArray &e, const QByteArray &date = WHEN) { return s.checkNow(NOW) && answer(Net::None, news(e, date)) && s.check() == Updates::Checked && !s.offers().entries.isEmpty(); };
    const auto first = [](const Start &s) { return s.offers().entries.value(0); };
    { Folder f(dir()); fresh(); Start s; CHECK(look(s, entries(f)) && !s.canInstall(first(s)) && !s.install(first(s), NOW)); s.setPlace(f.place); CHECK(s.canInstall(first(s))); asked.clear();
      /* the information again, then the module; nothing on the disk before it is right */
      CHECK(s.install(first(s), NOW) && s.download().install && s.download().state == Updates::Loading && !s.install(first(s), NOW) && !s.begin(first(s), f.dir) && asked.size() == 1 && asked[0].address.endsWith("/updates.txt") && s.check() == Updates::Checking);
      CHECK(answer(Net::None, news(entries(f))) && asked.size() == 2 && asked[1].address == "https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/download/viewer-1.5.3.2-v1.5.0/libmiss.rec" && asked[1].size == data.size() && !asked[1].redirects.isEmpty() && f.files() == ONE);
      call->progress(100); CHECK(s.download().bytes == 100 && s.download().size == data.size());
      CHECK(answer(Net::None, data) && s.download().state == Updates::Installed && s.installed() == "1.5.0" && ini("installed") == "1.5.0" && f.now() == data && f.files() == BOTH);
      /* until the next start: not offered again, and no other one is put in place */
      CHECK(s.offers().entries.isEmpty() && !s.available() && s.installedBefore().isEmpty()); s.installedTold(); CHECK(ini("installed") == "1.5.0"); CHECK(look(s, entries(f, "1.6.0"), "2026-12-30T19:00:00Z") && !s.canInstall(first(s)) && !s.install(first(s), NOW)); }
    { Start s("1.5.0"); CHECK(s.installedBefore() == "1.5.0"); s.installedTold(); CHECK(s.installedBefore().isEmpty() && !settings().contains("update/installed")); }
    put("installed", "1.5.0"); { Start s("1.4.0"); CHECK(s.installedBefore().isEmpty()); }
    /* who can have it */
    { Folder f(dir()); const auto can = [&](const char *patch, const QByteArray &e) { fresh(); Start s(patch); s.setPlace(f.place); return look(s, e) && s.canInstall(first(s)); };
      CHECK(can("1.4.0", entries(f)) && can("1.4.9", entries(f)) && !can("1.3.9", entries(f)) && !can("1.4.0", entries(f, "1.10.0", "1.9.0")) && can("1.9.0", entries(f, "1.10.0", "1.9.0")) && !can("1.9.0", entries(f, "1.11.0", "1.10.0")) && !can("1.4.0", entries(f, "1.5.0", "1.4.0", "1.6.0.0")) && !can("1.4.0", entry("1.5.3.2", "1.5.0")));
      /* a large EXE and hardly any memory: the window asks for this again and again */
      { const QByteArray kept = f.exe; f.exe = "MZ" + QByteArray(12 << 20, 'e'); touch(f.place.exe, f.exe); fresh(); Start s; s.setPlace(f.place); CHECK(look(s, entries(f))); const UpdateEntry u = first(s); bool yes = false; try { const LowMemory low(4 << 20); yes = s.canInstall(u); } catch (const std::bad_alloc &) {} CHECK(yes); f.exe = kept; touch(f.place.exe, kept); }
      touch(f.place.exe, "MZ another EXE"); QByteArray e = entries(f); CHECK(!can("1.4.0", e)); QFile::remove(f.place.exe); CHECK(!can("1.4.0", e)); }
    /* what the second reading says */
    { Folder f(dir()); const auto second = [&](Net::Error e, const QByteArray &body) { fresh(); Start s; s.setPlace(f.place); if (!look(s, entries(f)) || !s.install(first(s), NOW)) return Updates::NothingSaved; answer(e, body); if (call) answer(Net::None, data); return s.download().state; };
      CHECK(second(Net::None, news(QByteArray(), "2026-12-30T19:00:00Z")) == Updates::NotOffered && second(Net::None, news(entries(f, "1.6.0"), "2026-12-30T19:00:00Z")) == Updates::NotOffered && second(Net::None, news(entries(f).replace(update_sha256(data).toHex().toUpper(), MODULE))) == Updates::NotOffered);
      CHECK(second(Net::None, news(entries(f, "1.5.0", "1.4.1"))) == Updates::NotOffered && second(Net::None, news(entry("1.5.3.2", "1.5.0"))) == Updates::NotOffered);
      CHECK(second(Net::None, "not signed") == Updates::NotConfirmed && second(Net::None, news(entries(f), "2026-12-30T17:00:00Z")) == Updates::NotConfirmed && second(Net::NoConnection, QByteArray()) == Updates::SaveNoConnection && second(Net::NotSecure, QByteArray()) == Updates::SaveNotSecure && f.files() == ONE && f.now() == f.old);
      CHECK(second(Net::None, news(entries(f), "2026-12-30T19:00:00Z")) == Updates::Installed); }
    /* another module than the signed one, no connection, cancelled in both parts, no space, not possible */
    { Folder f(dir()); const auto got = [&](Net::Error e, const QByteArray &body) { fresh(); Start s; s.setPlace(f.place); CHECK(look(s, entries(f)) && s.install(first(s), NOW) && answer(Net::None, news(entries(f)))); answer(e, body); return s.download().state; }; QByteArray bad = data; bad[70] = 'x';
      CHECK(got(Net::None, bad) == Updates::SaveNotExpected && got(Net::None, data + 'x') == Updates::SaveNotExpected && got(Net::None, QByteArray()) == Updates::SaveNotExpected && got(Net::WrongSize, QByteArray()) == Updates::SaveNotExpected && got(Net::NoConnection, QByteArray()) == Updates::SaveNoConnection && got(Net::Cancelled, QByteArray()) == Updates::SaveCancelled && f.files() == ONE && f.now() == f.old && ini("installed").isEmpty());
      write_error = ERROR_DISK_FULL; CHECK(got(Net::None, data) == Updates::SaveNoSpace); write_error = 0; replace_fails = 100; CHECK(got(Net::None, data) == Updates::NotInstalled && ini("installed").isEmpty() && f.now() == f.old); replace_fails = 0;
      { fresh(); Start s; s.setPlace(f.place); CHECK(look(s, entries(f)) && s.install(first(s), NOW)); s.cancel(); CHECK(s.download().state == Updates::SaveCancelled); asked.clear(); CHECK(answer(Net::None, news(entries(f))) && asked.isEmpty() && f.files() == ONE); }
      CHECK(got(Net::None, data) == Updates::Installed && got(Net::None, data) == Updates::InstallAfterStart && f.now() == data); }      /* the second one: the app runs twice */
    /* a check is on its way already: its answer counts */
    { Folder f(dir()); fresh(); Start s; s.setPlace(f.place); CHECK(look(s, entries(f)) && s.checkNow(NOW) && s.install(first(s), NOW)); asked.clear(); CHECK(answer(Net::None, news(entries(f))) && asked.size() == 1 && asked[0].address.endsWith("/libmiss.rec") && answer(Net::None, data) && s.download().state == Updates::Installed); }
    /* taken away while the app runs, or at its end */
    { Folder f(dir()); fresh(); Start s; s.setPlace(f.place); CHECK(look(s, entries(f)) && s.install(first(s), NOW) && answer(Net::None, news(entries(f))) && answer(Net::None, data)); s.step(NOW); CHECK(s.installed() == "1.5.0"); QFile::remove(f.place.module); const int v = s.version(); s.step(NOW);
      CHECK(f.now() == f.old && s.installed().isEmpty() && ini("installed").isEmpty() && s.download().state == Updates::NotInstalled && !s.broken() && s.version() != v && s.available()); }
    { Folder f(dir()); fresh(); { Start s; s.setPlace(f.place); CHECK(look(s, entries(f)) && s.install(first(s), NOW) && answer(Net::None, news(entries(f))) && answer(Net::None, data)); QFile::remove(f.place.module); } CHECK(f.now() == f.old && ini("installed").isEmpty()); }
    { Folder f(dir()); fresh(); Start s; s.setPlace(f.place); CHECK(look(s, entries(f)) && s.install(first(s), NOW) && answer(Net::None, news(entries(f)))); f.restart(); CHECK(answer(Net::None, data)); QFile::remove(f.place.module); QFile::remove(f.place.module + ".old"); s.step(NOW); CHECK(s.broken() && s.installed().isEmpty()); touch(f.place.module, data); s.step(NOW); CHECK(!s.broken()); }
    install_replace = ReplaceFileW; install_write = WriteFile; install_open = CreateFileW; fresh();
}

/* Every account of Windows can put a file where the settings for all accounts would be. Nothing is taken from there. */
static void ownSettings(const QString &common)
{
    touch(common + "/XiaomiCameraViewerPatch/settings.ini", "[update]\ncheck=off\nasked=1\n");
    CHECK(QSettings(QSettings::IniFormat, QSettings::SystemScope, "XiaomiCameraViewerPatch", "settings").value("update/check") == "off");      /* it is the right place */
    QDateTime now = NOW; Start s; s.shown(now); CHECK(s.often() == Updates::AtStart && s.noticeNeeded() && !s.run(now, HOUR)); CHECK(settings().allKeys().isEmpty());
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config"); QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, dir + "/common");
    QCoreApplication app(argc, argv);
    ownSettings(dir + "/common");
    signature();
    fields();
    direct();
    comparisons();
    source();
    random();
    notice();
    schedule();
    known();
    package(dir);
    termsLoading();
    place(dir);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
