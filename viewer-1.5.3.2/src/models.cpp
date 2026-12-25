#include "models.h"
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <cmath>

static const double LARGEST = 9007199254740992.0;               /* up to here every whole number is exact in JSON */

static bool whole(const QJsonValue &v) { return v.isDouble() && std::fabs(v.toDouble()) <= LARGEST && std::floor(v.toDouble()) == v.toDouble(); }

static bool isTime(const QString &s)
{
    if (s.size() != 8 || s[2] != ':' || s[5] != ':') return false;
    for (int i : { 0, 1, 3, 4, 6, 7 }) if (s[i] < '0' || s[i] > '9') return false;
    return s.left(2) < "24" && s[3] < '6' && s[6] < '6';
}

QVariant Setting::checked(const QVariant &value) const
{
    switch (type) {
    case Bool:
        if (value.type() == QVariant::Bool) return value;
        break;
    case Choice:
        if (value.type() == QVariant::String) for (const QPair<QString, qint64> &c : choices) if (c.first == value.toString()) return value;
        break;
    case Number:
        if ((value.type() == QVariant::Int || value.type() == QVariant::LongLong) && value.toLongLong() >= from && value.toLongLong() <= to) return value.toLongLong();
        break;
    case Time:
        if (value.type() == QVariant::String && isTime(value.toString())) return value;
        break;
    }
    return QVariant();
}

QVariant Setting::fromCamera(const QJsonValue &value) const
{
    if (type == Bool) return value.isBool() ? QVariant(value.toBool() != inverted) : QVariant();
    if (type == Time) return value.isString() ? checked(value.toString()) : QVariant();
    if (!whole(value)) return QVariant();
    const qint64 n = qint64(value.toDouble());
    if (type == Number) return checked(n);
    for (const QPair<QString, qint64> &c : choices) if (c.second == n) return c.first;
    return QVariant();
}

QJsonValue Setting::toCamera(const QVariant &value) const
{
    const QVariant v = checked(value);
    if (!v.isValid()) return QJsonValue(QJsonValue::Undefined);
    if (type == Choice) for (const QPair<QString, qint64> &c : choices) if (c.first == v.toString()) return c.second;
    return type == Bool ? QJsonValue(v.toBool() != inverted) : type == Number ? QJsonValue(v.toLongLong()) : QJsonValue(v.toString());
}

QVariant Setting::fromText(const QString &text) const
{
    if (type == Bool) return text == "true" ? QVariant(true) : text == "false" ? QVariant(false) : QVariant();
    if (type != Number) return checked(text);
    bool ok;
    const qlonglong n = text.toLongLong(&ok);
    return ok ? checked(n) : QVariant();
}

bool Setting::lists(const QJsonValue &raw) const
{
    if (fromCamera(raw).isValid()) return true;
    return type == Choice && whole(raw) && other.contains(qint64(raw.toDouble()));
}

QString Setting::rawText(const QJsonValue &raw)
{
    return raw.isBool() ? raw.toBool() ? "true" : "false" : whole(raw) ? QString::number(qint64(raw.toDouble())) : raw.toString();
}

QJsonValue Setting::fromRawText(const QString &text) const
{
    QJsonValue v = text;
    bool ok = true;
    if (type == Bool) { ok = text == "true" || text == "false"; v = text == "true"; }
    else if (type != Time) v = double(text.toLongLong(&ok));
    return ok && lists(v) ? v : QJsonValue(QJsonValue::Undefined);
}

const Setting *Model::property(const QString &id) const
{
    for (const Setting &s : settings) if (s.id() == id) return &s;
    return nullptr;
}

const Setting *Model::find(const QString &name) const
{
    for (const Setting &s : settings) if (s.name == name) return &s;
    return nullptr;
}

/* ---- the names and the words ---- */

struct Kind { const char *name; Setting::Type type; const char *words; };
static const Kind KINDS[] = {
    { "power", Setting::Bool, "" },
    { "night_vision", Setting::Choice, "auto on off auto_colour on_colour smart_colour black_white full_colour" },
    { "time_stamp", Setting::Bool, "" },
    { "flip", Setting::Choice, "0 90 180 270" },
    { "hdr", Setting::Bool, "" },
    { "hdr", Setting::Choice, "auto on off" },
    { "wdr", Setting::Bool, "" },
    { "low_light_colour", Setting::Bool, "" },
    { "card_recording", Setting::Choice, "always motion never" },
    { "tracking", Setting::Bool, "" },
    { "human_tracking", Setting::Bool, "" },
    { "status_light", Setting::Bool, "" },
    { "motion_detection", Setting::Bool, "" },
    { "motion_interval", Setting::Number, "" },
    { "motion_sensitivity", Setting::Choice, "low medium high" },
    { "motion_from", Setting::Time, "" },
    { "motion_to", Setting::Time, "" },
    { "card_status", Setting::Choice, "normal missing full broken formatting ejected repairing ejecting uninitialized too_small file_error incompatible" },
    { "card_status", Setting::Number, "" },
    { "card_total", Setting::Number, "" },
    { "card_free", Setting::Number, "" },
    { "card_used", Setting::Number, "" },
    { "card_ejected_notice", Setting::Bool, "" },
};

bool setting_can_be(const QString &name, Setting::Type type)
{
    for (const Kind &k : KINDS) if (name == QLatin1String(k.name) && type == k.type) return true;
    return false;
}

QStringList setting_names(Setting::Type type)
{
    QStringList out;
    for (const Kind &k : KINDS) {
        if (k.type != type) continue;
        const QString name = QLatin1String(k.name);
        if (name.startsWith("card_") && name != "card_recording") continue;
        if (!out.contains(name)) out << name;
    }
    return out;
}

QStringList setting_words(const QString &name)
{
    for (const Kind &k : KINDS) if (name == QLatin1String(k.name) && k.type == Setting::Choice) return QString(k.words).split(' ');
    return QStringList();
}

/* ---- the files ---- */

static bool read(Setting *s, const QJsonObject &o)
{
    const QStringList id = o.value("id").toString().split('.');
    bool a = false, b = false;
    if (id.size() == 2) { s->siid = id[0].toInt(&a); s->piid = id[1].toInt(&b); }
    if (!a || !b || s->siid < 1 || s->piid < 1) return false;
    s->readOnly = o.value("read_only").toBool();
    const QString type = o.value("type").toString();
    if (type == "bool") s->type = Setting::Bool;
    else if (type == "time") s->type = Setting::Time;
    else if (type == "number") {
        const QJsonArray range = o.value("range").toArray();
        if (range.size() != 2 || !whole(range[0]) || !whole(range[1])) return false;
        s->type = Setting::Number;
        s->from = qint64(range[0].toDouble());
        s->to = qint64(range[1].toDouble());
        if (s->from > s->to) return false;
    } else if (type == "choice") {
        const QJsonObject values = o.value("values").toObject();
        QSet<qint64> numbers;
        s->type = Setting::Choice;
        for (QJsonObject::const_iterator i = values.begin(); i != values.end(); ++i) {
            if (!whole(i.value())) return false;
            const qint64 n = qint64(i.value().toDouble());
            s->choices << qMakePair(i.key(), n);
            numbers << n;
        }
        if (s->choices.isEmpty() || numbers.size() != s->choices.size()) return false;
        std::sort(s->choices.begin(), s->choices.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return x.second < y.second; });
    } else return false;
    return true;
}

/* What only the second file has. It is made by a program, so nothing in it is taken that is not known here. */
static bool readUntested(Setting *s, const QJsonObject &o)
{
    static const QStringList fields = { "id", "type", "values", "range", "read_only", "doubt", "other" };
    for (const QString &f : o.keys()) if (!fields.contains(f)) return false;
    for (const char *f : { "read_only", "doubt" }) if (o.contains(f) && !o.value(f).isBool()) return false;
    if (!setting_can_be(s->name, s->type)) return false;
    const QStringList words = setting_words(s->name);
    for (const auto &c : s->choices) if (!words.contains(c.first)) return false;
    if (s->name.startsWith("card_") && s->name != "card_recording" && !s->readOnly) return false;     /* the state of the card is nothing to be set */
    if (o.contains("other")) {
        if (s->type != Setting::Choice || !o.value("other").isArray()) return false;
        for (const QJsonValue &v : o.value("other").toArray()) {
            if (!whole(v)) return false;
            const qint64 n = qint64(v.toDouble());
            for (const auto &c : s->choices) if (c.second == n) return false;
            s->other << n;
        }
    }
    s->doubt = o.value("doubt").toBool();
    s->untested = true;
    s->standing = Setting::Untested;
    if (s->compareFirst()) s->lock = Setting::Doubtful;
    return true;
}

static QHash<QString, Model> readFile(const QJsonObject &file, bool untested)
{
    QHash<QString, Model> all;
    for (QJsonObject::const_iterator m = file.begin(); m != file.end(); ++m) {
        const QJsonObject settings = m.value().toObject();
        Model model;
        QSet<QPair<int, int>> ids;
        bool good = !settings.isEmpty();
        for (QJsonObject::const_iterator i = settings.begin(); i != settings.end(); ++i) {
            Setting s;
            s.name = s.origin = i.key();
            good = good && read(&s, i.value().toObject()) && !ids.contains(qMakePair(s.siid, s.piid)) && (!untested || readUntested(&s, i.value().toObject()));
            ids << qMakePair(s.siid, s.piid);
            model.settings << s;
        }
        if (good) all.insert(m.key(), model);
    }
    return all;
}

QHash<QString, Model> models_read(const QJsonObject &file, const QJsonObject &untested)
{
    QHash<QString, Model> all = readFile(file, false);
    const QHash<QString, Model> more = readFile(untested, true);
    for (QHash<QString, Model>::const_iterator m = more.constBegin(); m != more.constEnd(); ++m) {
        const Model tested = all.value(m.key());
        Model both = tested;
        for (const Setting &s : m->settings) {
            bool there = tested.find(s.name) != nullptr;
            for (const Setting &t : tested.settings) there = there || t.id() == s.id();
            if (!there) both.settings << s;
        }
        if (!both.settings.isEmpty()) all.insert(m.key(), both);
    }
    return all;
}
