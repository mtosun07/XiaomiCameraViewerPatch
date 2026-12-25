#include "report.h"
#include "version.h"
#include <QStringList>
#include <algorithm>
#include <cmath>

static const double LARGEST = 9007199254740992.0;

static bool whole(const QJsonValue &v) { return v.isDouble() && std::fabs(v.toDouble()) <= LARGEST && std::floor(v.toDouble()) == v.toDouble(); }

static QString formatChoices(QVector<QPair<QString, qint64>> choices)
{
    std::sort(choices.begin(), choices.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return x.second < y.second; });
    QStringList parts;
    for (const auto &c : choices) parts << QString("%1=%2").arg(c.first).arg(c.second);
    return parts.join(' ');
}

/* Masks an unexpected time string: every digit becomes '9', every letter becomes 'a', at most 32 chars. */
static QString maskTimeForm(const QString &s)
{
    QString out;
    const int n = qMin(s.size(), 32);
    out.reserve(n);
    for (int i = 0; i < n; i++) {
        const QChar ch = s[i];
        if (ch.isDigit()) out += '9';
        else if (ch.isLetter()) out += 'a';
        else if (ch == '|' || ch == '\r' || ch == '\n') out += ' ';
        else out += ch;
    }
    return out;
}

static QString typeName(const QJsonValue &v)
{
    if (v.isString()) return "text";
    if (v.isBool()) return "boolean";
    if (v.isDouble()) return "number";
    if (v.isArray()) return "array";
    if (v.isObject()) return "object";
    return "other";
}

/* Describes an unexpected value without leaking current numbers, sizes, times or free text.
 * Returns empty if the value actually fits the embedded definition (never reports normal values). */
static QString describeUnexpected(const Setting &orig, const QJsonValue &v)
{
    if (v.isUndefined() || v.isNull()) return QString();
    if (orig.type == Setting::Bool) {
        if (v.isBool()) return QString();
        return "another type: " + typeName(v);
    }
    if (orig.type == Setting::Time) {
        if (!v.isString()) return "another type: " + typeName(v);
        if (orig.lists(v)) return QString();
        return "form " + maskTimeForm(v.toString());
    }
    if (orig.type == Setting::Number) {
        if (!v.isDouble()) return "another type: " + typeName(v);
        if (orig.lists(v)) return QString();
        return "out of range";
    }
    /* Choice: a whole number not among the known choice numbers is reported by number only. */
    if (!v.isDouble()) return "another type: " + typeName(v);
    if (!whole(v)) return "out of range";
    const qint64 n = qint64(v.toDouble());
    for (const auto &c : orig.choices) if (c.second == n) return QString();
    return QString("value %1").arg(n);
}

static QString cleanToken(QString s)
{
    s.replace('\r', ' ');
    s.replace('\n', ' ');
    s.replace('|', ' ');
    return s.trimmed();
}

struct Built {
    QStringList rows;
    QStringList notChecked;
};

static Built buildRows(const ReportInput &in)
{
    Built out;
    QVector<Setting> sorted = in.original.settings;
    std::sort(sorted.begin(), sorted.end(), [](const Setting &a, const Setting &b) {
        return a.siid != b.siid ? a.siid < b.siid : a.piid < b.piid;
    });

    for (const Setting &orig : sorted) {
        const QString id = orig.id();
        const Setting *cur = in.current.property(id);
        const QString listed = cleanToken(orig.origin) + (orig.doubt ? ", doubtful" : "");
        bool hadRow = false;

        if (cur && cur->recorded() && cur->lock != Setting::Invalid && cur->lock != Setting::Clash && cur->lock != Setting::Outdated) {
            const QString how = cur->standing == Setting::Compared ? "compared with Mi Home" : "set by hand";
            QString res, vals;
            if (cur->lock == Setting::Useless) {
                res = "does nothing, set by hand";
            } else if (cur->lock == Setting::Unlisted) {
                res = "is another setting (not listed), set by hand";
            } else if (cur->name != orig.origin) {
                res = "is another setting: " + cleanToken(cur->name) + ", " + how;
                if (cur->type == Setting::Choice && cur->choices != orig.choices) vals = formatChoices(cur->choices);
                else if (cur->type == Setting::Bool && cur->inverted) vals = "inverted";
            } else if (!cur->corrected) {
                res = "right, " + how;
                if (cur->type == Setting::Choice) vals = formatChoices(cur->choices);
            } else {
                res = "values are different, " + how;
                if (cur->type == Setting::Bool) vals = cur->inverted ? "inverted (listed: normal)" : "normal (listed: inverted)";
                else if (cur->type == Setting::Choice) vals = formatChoices(cur->choices) + " (listed: " + formatChoices(orig.choices) + ")";
            }
            out.rows << QString("| %1 | %2 | %3 | %4 |").arg(id, listed, res, vals);
            hadRow = true;
        }

        const ReportObservation obs = in.observations.value(id);
        const QString unexp = describeUnexpected(orig, obs.unexpected);
        if (!unexp.isEmpty()) {
            out.rows << QString("| %1 | %2 | unexpected value | %3 |").arg(id, listed, unexp);
            hadRow = true;
        }
        if (obs.writeCode != 0) {
            out.rows << QString("| %1 | %2 | not accepted when written | code %3 |").arg(id, listed).arg(obs.writeCode);
            hadRow = true;
        }
        if (obs.readCode != 0) {
            out.rows << QString("| %1 | %2 | not given when read | code %3 |").arg(id, listed).arg(obs.readCode);
            hadRow = true;
        }

        if (!hadRow && !orig.readOnly) {
            out.notChecked << cleanToken(orig.origin);
        }
    }
    return out;
}

QString report_form_url()
{
    return QStringLiteral("https://github.com/mtosun07/XiaomiCameraViewerPatch/issues/new?template=settings-report.yml");
}

bool report_has_content(const ReportInput &in)
{
    return !in.model.trimmed().isEmpty() && !buildRows(in).rows.isEmpty();
}

QString report_settings(const ReportInput &in)
{
    const Built b = buildRows(in);
    if (in.model.trimmed().isEmpty() || b.rows.isEmpty()) return QString();

    QStringList lines;
    lines << QString("Settings report, XiaomiCameraViewerPatch %1").arg(QLatin1String(PATCH_VERSION));
    lines << QString("Model: %1").arg(cleanToken(in.model));
    lines << QStringLiteral("Firmware: (please add it, the Mi Home app shows it)");
    lines << QString();
    lines << QStringLiteral("| Property | Listed as | Result | Values |");
    lines << QStringLiteral("|---|---|---|---|");
    lines += b.rows;
    if (!b.notChecked.isEmpty()) {
        lines << QString();
        lines << QString("Not checked: %1").arg(b.notChecked.join(", "));
    }
    return lines.join('\n') + '\n';
}
