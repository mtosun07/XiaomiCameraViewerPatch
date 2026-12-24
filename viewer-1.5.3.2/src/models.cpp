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
    if (type == Bool) return value.isBool() ? QVariant(value.toBool()) : QVariant();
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
    return type == Bool ? QJsonValue(v.toBool()) : type == Number ? QJsonValue(v.toLongLong()) : QJsonValue(v.toString());
}

QVariant Setting::fromText(const QString &text) const
{
    if (type == Bool) return text == "true" ? QVariant(true) : text == "false" ? QVariant(false) : QVariant();
    if (type != Number) return checked(text);
    bool ok;
    const qlonglong n = text.toLongLong(&ok);
    return ok ? checked(n) : QVariant();
}

const Setting *Model::find(const QString &name) const
{
    for (const Setting &s : settings) if (s.name == name) return &s;
    return nullptr;
}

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

QHash<QString, Model> models_read(const QJsonObject &file)
{
    QHash<QString, Model> all;
    for (QJsonObject::const_iterator m = file.begin(); m != file.end(); ++m) {
        const QJsonObject settings = m.value().toObject();
        Model model;
        QSet<QPair<int, int>> ids;
        bool good = !settings.isEmpty();
        for (QJsonObject::const_iterator i = settings.begin(); i != settings.end(); ++i) {
            Setting s;
            s.name = i.key();
            good = good && read(&s, i.value().toObject()) && !ids.contains(qMakePair(s.siid, s.piid));
            ids << qMakePair(s.siid, s.piid);
            model.settings << s;
        }
        if (good) all.insert(m.key(), model);
    }
    return all;
}
