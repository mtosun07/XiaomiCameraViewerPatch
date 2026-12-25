#include "compare.h"
#include <algorithm>
#include <cmath>

static const double LARGEST = 9007199254740992.0;

static bool whole(const QJsonValue &v) { return v.isDouble() && std::fabs(v.toDouble()) <= LARGEST && std::floor(v.toDouble()) == v.toDouble(); }

static bool correctable(const QString &name) { return !name.startsWith("card_") || name == "card_recording"; }

static bool hasChoiceNumber(const Setting &s, qint64 n)
{
    for (const auto &c : s.choices) if (c.second == n) return true;
    return false;
}

static QStringList orderedChoiceWords(const Setting &s)
{
    static const QStringList order = {
        "auto", "auto_colour", "smart_colour", "on", "on_colour", "off", "black_white", "full_colour",
        "always", "motion", "never", "low", "medium", "high"
    };
    QVector<QPair<QString, qint64>> c = s.choices;
    std::stable_sort(c.begin(), c.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) {
        const int ix = order.indexOf(x.first), iy = order.indexOf(y.first);
        if (ix >= 0 || iy >= 0) return (ix < 0 ? 999 : ix) < (iy < 0 ? 999 : iy);
        return x.second < y.second;
    });
    QStringList words;
    for (const auto &x : c) words << x.first;
    return words;
}

bool Compare::isClosing(Setting::Type type, const QVariant &v)
{
    if (type == Setting::Bool) return v.type() == QVariant::Bool && !v.toBool();
    if (type == Setting::Choice) { const QString w = v.toString(); return w == "off" || w == "never"; }
    return false;
}

QString Compare::keyOf(const QVariant &v)
{
    return v.type() == QVariant::Bool ? (v.toBool() ? "true" : "false") : v.toString();
}

bool Compare::stable(const Model &original, const QMap<QString, QJsonValue> &a, const QMap<QString, QJsonValue> &b)
{
    for (const Setting &s : original.settings) {
        if (s.readOnly && s.type == Setting::Number) continue;  /* card space changes all the time */
        const QString id = s.id();
        const bool ha = a.contains(id), hb = b.contains(id);
        if (ha != hb || (ha && a[id] != b[id])) return false;
    }
    return true;
}

QStringList Compare::changedProperties(const Model &original, const QMap<QString, QJsonValue> &a, const QMap<QString, QJsonValue> &b)
{
    QStringList diff;
    for (const Setting &s : original.settings) {
        if (s.readOnly) continue;
        const QString id = s.id();
        if (a.contains(id) && b.contains(id) && a[id] != b[id]) diff << id;
    }
    return diff;
}

Compare::Compare(const Model &original, const Model &current, const QString &property, const QMap<QString, QJsonValue> &start)
    : m_original(original), m_current(current), m_property(property), m_start(start), m_last(start)
{
    const Setting *orig = original.property(property);
    const Setting *cur = current.property(property);
    if (!orig || !cur || orig->readOnly || !correctable(orig->origin)) return;
    if (!start.contains(property) || !orig->lists(start[property])) return;

    m_type = orig->type;
    m_targetName = (cur->lock == Setting::Useless || cur->lock == Setting::Unlisted) ? orig->origin : cur->name;
    const QVariant guessed = cur->obscure() ? QVariant() : cur->fromCamera(start[property]);

    if (m_type == Setting::Bool) {
        m_baseChoices = { QVariant(true), QVariant(false) };
        if (guessed.isValid()) m_queue = { guessed, QVariant(!guessed.toBool()) };
        else m_queue = { QVariant(false), QVariant(true) };     /* closing option first, not last */
        m_valid = true;
    } else if (m_type == Setting::Choice) {
        const Setting &source = (cur->lock == Setting::Free && cur->name != orig->name && !cur->choices.isEmpty()) ? *cur : *orig;
        const QStringList words = orderedChoiceWords(source);
        if (words.isEmpty()) return;
        for (const QString &w : words) m_baseChoices << QVariant(w);

        QStringList rest = words;
        if (guessed.isValid() && rest.contains(guessed.toString())) {
            m_queue << guessed;
            rest.removeAll(guessed.toString());
        }
        /* Closing options ("off", "never") are placed before non-closing options so they are never last. */
        QStringList closing, normal;
        for (const QString &w : rest) (isClosing(Setting::Choice, w) ? closing : normal) << w;
        for (const QString &w : closing) m_queue << QVariant(w);
        for (const QString &w : normal) m_queue << QVariant(w);
        m_valid = !m_queue.isEmpty();
    } else if (m_type == Setting::Number) {
        if (orig->from >= orig->to || !whole(start[property])) return;
        const qint64 now = qint64(start[property].toDouble());
        qint64 target = now;
        const qint64 candidates[] = { 10, 5, 15, 20, orig->from, orig->to, orig->from + 1 };
        for (qint64 v : candidates) {
            if (v >= orig->from && v <= orig->to && v != now) { target = v; break; }
        }
        if (target == now) return;
        m_baseChoices = { QVariant(target) };
        m_queue = { QVariant(target) };
        m_valid = true;
    } else if (m_type == Setting::Time) {
        QSet<QString> used;
        for (const Setting &s : original.settings) {
            if (s.type == Setting::Time && start.contains(s.id())) used << start[s.id()].toString().left(5);
        }
        const char *const candidates[] = { "22:15:00", "10:15:00", "14:30:00", "06:45:00", "18:20:00" };
        QString target;
        for (const char *c : candidates) {
            if (!used.contains(QString::fromLatin1(c).left(5))) { target = QString::fromLatin1(c); break; }
        }
        if (target.isEmpty()) target = "22:15:00";
        m_baseChoices = { QVariant(target) };
        m_queue = { QVariant(target) };
        m_valid = true;
    }
}

Compare::StepState Compare::record(const QMap<QString, QJsonValue> &snapshot)
{
    if (!m_valid || finished()) return Done;
    const QStringList diff = changedProperties(m_original, m_last, snapshot);
    const QVariant asked = m_queue[m_index];

    if (diff.isEmpty()) {
        /* On the very first step of a bool or choice setting, the camera may already be on that option:
         * no change is normal, not proof; ask this option again later after another option has changed the camera. */
        const Setting &s = *m_original.property(m_property);
        const bool worded = m_type == Setting::Bool || (m_type == Setting::Choice && hasChoiceNumber(s, qint64(m_start[m_property].toDouble())));      /* else it cannot be on any of the options */
        const bool firstStep = m_done.isEmpty() && worded;
        if (firstStep && !m_reasked.contains(keyOf(asked))) {
            m_reasked << keyOf(asked);
            /* Insert a closing option before the last non-closing option if one remains, so closing is never last. */
            int pos = m_queue.size();
            if (isClosing(m_type, asked)) {
                for (int i = m_queue.size() - 1; i > m_index + 1; i--) {
                    if (!isClosing(m_type, m_queue[i])) { pos = i; break; }
                }
            }
            m_queue.insert(pos, asked);
            Entry e;
            e.asked = asked;
            e.snapshot = snapshot;
            return advance(e);
        }
        return NoChange;
    }

    Entry e;
    e.asked = asked;
    e.changed = true;
    e.snapshot = snapshot;
    e.changedIds = diff;
    return advance(e);
}

bool Compare::firstUnchanged(const QMap<QString, QJsonValue> &snapshot) const
{
    return m_valid && m_done.isEmpty() && (m_type == Setting::Bool || m_type == Setting::Choice) && changedProperties(m_original, m_last, snapshot).isEmpty();
}

Compare::StepState Compare::acceptNoChange(const QMap<QString, QJsonValue> &snapshot)
{
    if (!m_valid || finished()) return Done;
    Entry e;
    e.asked = m_queue[m_index];
    e.snapshot = snapshot;
    return advance(e);
}

Compare::StepState Compare::markMissing()
{
    if (!m_valid || finished() || !hasMissingOption()) return Done;
    Entry e;
    e.asked = m_queue[m_index];
    e.missing = true;
    e.snapshot = m_last;
    return advance(e);
}

Compare::StepState Compare::advance(const Entry &e)
{
    m_done << e;
    m_last = e.snapshot;
    m_index++;
    if (m_index < m_queue.size()) return Next;
    return finish();
}

QMap<QString, QJsonValue> Compare::changedFromStart() const
{
    QMap<QString, QJsonValue> out;
    for (const Setting &s : m_original.settings) {
        if (s.readOnly) continue;
        const QString id = s.id();
        if (!m_start.contains(id) || !s.lists(m_start[id])) continue;
        bool touched = m_last.contains(id) && m_last[id] != m_start[id];
        for (const Entry &e : m_done) if (e.changedIds.contains(id)) touched = true;
        if (touched) out.insert(id, m_start[id]);
    }
    return out;
}

static bool sameChoices(QVector<QPair<QString, qint64>> a, QVector<QPair<QString, qint64>> b)
{
    const auto byNum = [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return x.second < y.second; };
    std::sort(a.begin(), a.end(), byNum);
    std::sort(b.begin(), b.end(), byNum);
    return a == b;
}

Compare::StepState Compare::finish()
{
    Result r;
    r.property = m_property;

    /* For each distinct asked value, keep its latest observation (re-asked or repeated overrides earlier). */
    QVector<Entry> latest;
    QMap<QString, int> pos;
    bool anyMissing = false;
    QSet<QString> allChanged;
    for (const Entry &e : m_done) {
        for (const QString &id : e.changedIds) allChanged << id;
        const QString k = keyOf(e.asked);
        if (pos.contains(k)) latest[pos[k]] = e;
        else { pos.insert(k, latest.size()); latest << e; }
    }
    QVector<Entry> present;
    for (const Entry &e : latest) {
        if (e.missing) anyMissing = true;
        else present << e;
    }

    r.toRestore = changedFromStart();
    if (present.isEmpty()) {
        r.outcome = Unclear;
        m_result = r;
        return Done;
    }

    /* Nothing changed in any step -> Useless. */
    if (allChanged.isEmpty()) {
        r.outcome = Useless;
        r.correction.kind = Correction::Useless;
        r.correction.compared = false;
        m_result = r;
        return Done;
    }

    /* Pick the candidate property: the target property if it changed, else the single other property that changed. */
    QString candidate;
    if (allChanged.contains(m_property)) {
        candidate = m_property;
        for (const QString &id : allChanged) if (id != m_property) r.alsoChanged << id;
        r.alsoChanged.sort();
    } else if (allChanged.size() == 1) {
        candidate = *allChanged.begin();
    } else {
        r.outcome = Unclear;
        m_result = r;
        return Done;
    }

    const Setting *origTarget = m_original.property(m_property);
    const Setting *candOrig = m_original.property(candidate);
    if (!origTarget || !candOrig) {
        r.outcome = Unclear;
        m_result = r;
        return Done;
    }

    /* Swapping requires the same type, correctable target/partner, and the original name being compared. */
    const bool isSwap = candidate != m_property;
    if (isSwap && (candOrig->type != origTarget->type || !correctable(candOrig->origin) || m_targetName != origTarget->name)) {
        r.outcome = Unclear;
        m_result = r;
        return Done;
    }

    /* Check that every observed value on the candidate is listed by its embedded definition (and for Choice, a choice number). */
    for (const Entry &e : present) {
        const QJsonValue raw = e.snapshot.value(candidate, QJsonValue::Undefined);
        bool listed = false;
        if (m_type == Setting::Bool) listed = raw.isBool();
        else if (m_type == Setting::Choice) listed = whole(raw) && hasChoiceNumber(*candOrig, qint64(raw.toDouble()));
        else listed = candOrig->lists(raw);
        if (!listed) {
            r.outcome = UnlistedValue;
            r.unlisted = raw;
            r.unlistedProperty = candidate;
            m_result = r;
            return Done;
        }
    }

    /* Every present choice must have seen the candidate change, and no two choices may yield the same value. */
    bool allSawChange = true;
    for (const Entry &e : present) {
        if (!e.changedIds.contains(candidate)) allSawChange = false;
    }

    if (m_type == Setting::Bool || m_type == Setting::Choice) {
        QMap<QString, QVariant> seen;                           /* rawText -> first asked value that got it */
        for (const Entry &e : present) {
            const QString rk = Setting::rawText(e.snapshot.value(candidate));
            if (seen.contains(rk)) {
                /* Two different choices gave the same number: repeat those two steps once. */
                if (!m_repeatedPair) {
                    m_repeatedPair = true;
                    if (isClosing(m_type, e.asked)) m_queue << e.asked << seen[rk];     /* a closing option is never the last one */
                    else m_queue << seen[rk] << e.asked;
                    return RepeatPair;
                }
                r.outcome = Unclear;
                m_result = r;
                return Done;
            }
            seen.insert(rk, e.asked);
        }
        /* For Bool, both states must be present. */
        if (m_type == Setting::Bool && present.size() < 2) {
            r.outcome = Unclear;
            m_result = r;
            return Done;
        }
    }

    /* If any step did not observe a change on the candidate (e.g. delayed value with acceptNoChange),
     * we cannot treat the mapping as complete / compared. For Bool/Choice if all values are distinct,
     * still check whether it is completely unverified. */
    if (!allSawChange) {
        r.outcome = Unclear;
        m_result = r;
        return Done;
    }

    /* Two options with the same value are a sign that values come late, and then the last question can miss that two of them
     * were mixed up. After a repetition the result can be used, but it does not count as compared. */

    /* Build the found mapping and check Number/Time match. */
    bool inverted = false;
    QVector<QPair<QString, qint64>> foundChoices;
    if (m_type == Setting::Bool) {
        for (const Entry &e : present) {
            if (e.asked.toBool()) inverted = !e.snapshot.value(candidate).toBool();
        }
    } else if (m_type == Setting::Choice) {
        for (const Entry &e : present) {
            foundChoices << qMakePair(e.asked.toString(), qint64(e.snapshot.value(candidate).toDouble()));
        }
        std::sort(foundChoices.begin(), foundChoices.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return x.second < y.second; });
    } else if (m_type == Setting::Number) {
        const qint64 got = qint64(present[0].snapshot.value(candidate).toDouble());
        if (got != present[0].asked.toLongLong()) {
            r.outcome = Unclear;
            m_result = r;
            return Done;
        }
    } else if (m_type == Setting::Time) {
        const QString got = present[0].snapshot.value(candidate).toString();
        if (got.left(5) != present[0].asked.toString().left(5)) {
            r.outcome = Unclear;
            m_result = r;
            return Done;
        }
    }

    /* For Swap: Corrections::Swap exchanges the original meanings, so the observed mapping on candidate must fit Swap. */
    if (isSwap) {
        bool fitsSwap = true;
        if (m_type == Setting::Bool) fitsSwap = (inverted == origTarget->inverted);
        else if (m_type == Setting::Choice) {
            QSet<qint64> aNums, bNums;
            for (const auto &c : origTarget->choices) aNums << c.second;
            for (const auto &c : candOrig->choices) bNums << c.second;
            fitsSwap = !anyMissing && aNums == bNums && sameChoices(foundChoices, origTarget->choices);
        }
        if (!fitsSwap) {
            r.outcome = Unclear;
            m_result = r;
            return Done;
        }
        r.outcome = Swap;
        r.other = candidate;
        r.correction.kind = Correction::Swap;
        r.correction.with = candidate;
        r.complete = !anyMissing && allSawChange && !m_repeatedPair;
    } else {
        r.correction.kind = Correction::Meaning;
        r.correction.name = m_targetName;
        r.correction.choices = foundChoices;
        r.correction.inverted = inverted;
        r.complete = !anyMissing && allSawChange && !m_repeatedPair && (m_type != Setting::Choice || foundChoices.size() == origTarget->choices.size());
        const bool sameAsOriginal = m_targetName == origTarget->name && inverted == origTarget->inverted && (m_type != Setting::Choice || sameChoices(foundChoices, origTarget->choices));
        r.outcome = sameAsOriginal ? Right : Different;
    }

    /* Compute what Mi Home should show once candidate is restored to its initial raw value. */
    const QJsonValue initRaw = m_start.value(candidate, QJsonValue::Undefined);
    if (m_type == Setting::Bool && initRaw.isBool()) {
        r.expectedAfterRestore = QVariant(initRaw.toBool() != inverted);
    } else if (m_type == Setting::Choice && whole(initRaw)) {
        const qint64 n = qint64(initRaw.toDouble());
        bool mapped = false;
        for (const auto &c : foundChoices) {
            if (c.second == n) { r.expectedAfterRestore = QVariant(c.first); mapped = true; break; }
        }
        if (!mapped) r.initialWasOther = true;
    } else if (m_type == Setting::Number && whole(initRaw)) {
        r.expectedAfterRestore = QVariant(qint64(initRaw.toDouble()));
    } else if (m_type == Setting::Time && initRaw.isString()) {
        r.expectedAfterRestore = QVariant(initRaw.toString());
    }

    m_result = r;
    return Done;
}

QVector<QVariant> Compare::verificationOptions() const
{
    if (m_type == Setting::Bool) return { QVariant(true), QVariant(false) };
    if (m_type == Setting::Choice) return m_baseChoices;
    const QString candidate = m_result.outcome == Swap ? m_result.other : m_property;
    const QJsonValue initRaw = m_start.value(candidate, QJsonValue::Undefined);
    QVector<QVariant> opts;
    if (m_type == Setting::Number && whole(initRaw)) {
        const qint64 a = qint64(initRaw.toDouble()), b = m_baseChoices.isEmpty() ? a : m_baseChoices[0].toLongLong();
        if (a < b) opts << QVariant(a) << QVariant(b);
        else if (b < a) opts << QVariant(b) << QVariant(a);
        else opts << QVariant(a);
    } else if (m_type == Setting::Time && initRaw.isString()) {
        const QString a = initRaw.toString(), b = m_baseChoices.isEmpty() ? a : m_baseChoices[0].toString();
        if (a < b) opts << QVariant(a) << QVariant(b);
        else if (b < a) opts << QVariant(b) << QVariant(a);
        else opts << QVariant(a);
    }
    return opts;
}

bool Compare::verify(const QVariant &shown) const
{
    if (m_result.outcome != Right && m_result.outcome != Different && m_result.outcome != Swap) return false;
    if (m_result.initialWasOther) return !shown.isValid();
    if (!shown.isValid() || !m_result.expectedAfterRestore.isValid()) return false;
    if (m_type == Setting::Time) return shown.toString().left(5) == m_result.expectedAfterRestore.toString().left(5);
    return shown == m_result.expectedAfterRestore;
}

Correction Compare::finalCorrection(bool verified) const
{
    Correction c = m_result.correction;
    const bool ok = m_result.complete && verified;
    if (c.kind == Correction::Swap) {
        /* The target property gets the partner's name and was not compared; the partner gets the target's name and was. */
        c.compared = false;
        c.withCompared = ok;
    } else if (c.kind == Correction::Meaning) {
        c.compared = ok;
    } else {
        c.compared = false;
    }
    return c;
}
