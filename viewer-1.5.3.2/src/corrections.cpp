#include "corrections.h"
#include "library.h"
#include <QSet>
#include <algorithm>
#include <utility>

typedef QVector<QPair<QString, qint64>> Choices;

/* ---- the lines ---- */

/* "<correction> / <definition at that time> / <how>", for example
 *   card_recording never=0 motion=1 always=2 / untested card_recording always=0 motion=1 never=2 doubt / compared
 *   swap 5.1 / untested time_stamp motion_detection / compared by_hand
 *   none / untested low_light_colour / by_hand
 * "none": it does nothing; "other": it is none of the known settings; "inverted" after a name: on and off are exchanged. A swap
 * stands at the property with the lower number, and its last part is about this one and then about the other one. */
struct Was { bool tested = false; QString meaning; };
struct Record {
    QStringList ids;                                            /* one, or the two of a swap */
    Correction c;
    QVector<Was> was;                                           /* for each of them */
    bool good = false;
};

static QString meaning(const QString &name, Choices choices, bool inverted)
{
    std::sort(choices.begin(), choices.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return x.second < y.second; });
    QString t = name;
    for (const auto &c : choices) t += QString(" %1=%2").arg(c.first).arg(c.second);
    return inverted ? t + " inverted" : t;
}
static QString meaning(const Setting &s) { return meaning(s.name, s.choices, s.inverted); }

static QString definition(const Model &original, const QStringList &ids)
{
    QString t;
    bool untested = false;
    for (const QString &id : ids) {
        const Setting &s = *original.property(id);
        if (t.isEmpty() || s.untested != untested) t += QString(t.isEmpty() ? "" : " ") + (s.untested ? "untested" : "tested");
        untested = s.untested;
        t += ' ' + meaning(s) + (s.doubt ? " doubt" : "");
    }
    return t;
}

static QString text(const Model &original, const QStringList &ids, const Correction &c)
{
    const QString what = c.kind == Correction::Useless ? "none" : c.kind == Correction::Unlisted ? "other" : c.kind == Correction::Swap ? "swap " + ids[1] : meaning(c.name, c.choices, c.inverted);
    const auto how = [](bool compared) { return QString(compared ? "compared" : "by_hand"); };
    return what + " / " + definition(original, ids) + " / " + how(c.compared) + (c.kind == Correction::Swap ? ' ' + how(c.withCompared) : QString());
}

static bool readMeaning(const QStringList &words, Correction *c)
{
    c->name = words[0];
    if (c->name.isEmpty() || c->name.contains('=')) return false;
    for (int i = 1; i < words.size(); i++) {
        if (words[i] == "inverted" && !c->inverted) { c->inverted = true; continue; }
        const QStringList w = words[i].split('=');
        bool ok = false;
        const qint64 n = w.size() == 2 ? w[1].toLongLong(&ok) : 0;
        if (!ok || w[0].isEmpty()) return false;
        c->choices << qMakePair(w[0], n);
    }
    return true;
}

static bool readDefinition(const QStringList &words, QVector<Was> *was)
{
    if (words[0] != "tested" && words[0] != "untested") return false;
    bool tested = false;
    for (const QString &w : words) {
        if (w == "tested" || w == "untested") tested = w == "tested";
        else if (w == "doubt") continue;                        /* says nothing about the meaning */
        else if (!w.contains('=') && w != "inverted") { Was x; x.tested = tested; x.meaning = w; *was << x; }
        else if (was->isEmpty()) return false;
        else was->last().meaning += ' ' + w;
    }
    return !was->isEmpty();
}

static Record parsed(const QString &id, const QString &line)
{
    Record r;
    r.ids << id;
    const QStringList parts = line.split(" / "), words = parts[0].split(' ');
    const QStringList how = parts.last().split(' ');
    if (words[0] == "swap" && words.size() == 2) { r.c.kind = Correction::Swap; r.c.with = words[1]; r.ids << words[1]; }
    else if (parts[0] == "none") r.c.kind = Correction::Useless;
    else if (parts[0] == "other") r.c.kind = Correction::Unlisted;
    else if (!readMeaning(words, &r.c)) return r;
    if (parts.size() != 3 || how.size() != r.ids.size()) return r;
    for (const QString &h : how) if (h != "compared" && h != "by_hand") return r;
    r.c.compared = how[0] == "compared";
    r.c.withCompared = how.last() == "compared" && r.ids.size() == 2;
    r.good = readDefinition(parts[1].split(' '), &r.was) && r.was.size() == r.ids.size();
    return r;
}

/* ---- what they do ---- */

/* The state of the card is read and shown, and nothing else is to be taken for it. */
static bool correctable(const QString &name) { return !name.startsWith("card_") || name == "card_recording"; }

static QSet<qint64> numbers(const Choices &choices) { QSet<qint64> n; for (const auto &c : choices) n << c.second; return n; }

/* The meaning of a setting is replaced; what the camera may get stays. false: this cannot be. */
static bool give(Setting *s, const QString &name, const Choices &choices, bool inverted, bool compared)
{
    if (!correctable(s->origin) || !correctable(name) || !setting_can_be(name, s->type) || (inverted && s->type != Setting::Bool) || choices.isEmpty() != (s->type != Setting::Choice)) return false;
    const QStringList allowed = setting_words(name);
    const QSet<qint64> listed = numbers(s->choices);
    QSet<QString> words;
    for (const auto &c : choices) { if (!allowed.contains(c.first) || !listed.contains(c.second)) return false; words << c.first; }
    if (words.size() != choices.size() || numbers(choices).size() != choices.size()) return false;
    const QString before = meaning(*s);
    for (const auto &c : s->choices) if (!numbers(choices).contains(c.second)) s->other << c.second;
    s->name = name;
    s->choices = choices;
    std::sort(s->choices.begin(), s->choices.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return x.second < y.second; });
    s->inverted = inverted;
    s->corrected = meaning(*s) != before;
    if (compared) { if (s->corrected || s->untested) s->standing = Setting::Compared; }
    else if (s->corrected) s->standing = Setting::Untested;
    s->lock = s->compareFirst() ? Setting::Doubtful : Setting::Free;
    return true;
}

static bool apply(const Record &r, const Model &original, Model *m)
{
    QVector<Setting *> s;
    for (Setting &x : m->settings) if (r.ids.contains(x.id())) s << &x;
    Setting a = *original.property(r.ids[0]);
    if (r.c.kind == Correction::Useless || r.c.kind == Correction::Unlisted) {
        if (!correctable(a.origin)) return false;
        a.lock = r.c.kind == Correction::Useless ? Setting::Useless : Setting::Unlisted;
        a.name = a.id();                                        /* its name is free for another property */
        a.corrected = true;
        *s[0] = a;
        return true;
    }
    if (r.c.kind == Correction::Meaning) {
        if (!give(&a, r.c.name, r.c.choices, r.c.inverted, r.c.compared)) return false;
        *s[0] = a;
        return true;
    }
    Setting b = *original.property(r.ids[1]);
    const Setting first = a, second = b;
    if (qMakePair(a.siid, a.piid) >= qMakePair(b.siid, b.piid) || a.type != b.type) return false;
    /* For choices both must have the same numbers. */
    if (!give(&a, second.name, second.choices, second.inverted, r.c.compared) || !give(&b, first.name, first.choices, first.inverted, r.c.withCompared)) return false;
    for (Setting *x : s) *x = x->id() == a.id() ? a : b;
    return true;
}

/* The definition again, and only to be read. */
static void lock(Model *m, const Model &original, const QStringList &ids, Setting::Lock why)
{
    for (Setting &s : m->settings) if (ids.contains(s.id())) { s = *original.property(s.id()); s.lock = why; }
}

Corrections::Entry Corrections::applied(const Model &original, const Lines &lines, QStringList *news)
{
    Entry e;
    e.original = e.corrected = original;
    QVector<Record> all;
    QMap<QString, int> uses;
    for (Lines::const_iterator l = lines.constBegin(); l != lines.constEnd(); ++l) {
        e.lines.insert(l.key(), *l);
        if (!original.property(l.key())) continue;              /* there is nothing to be corrected */
        all << parsed(l.key(), *l);
        for (const QString &id : all.last().ids.toSet()) uses[id]++;
    }
    for (const Record &r : all) {
        const QString key = r.ids[0];
        QStringList ids;
        bool good = r.good;
        for (const QString &id : r.ids) { if (original.property(id)) ids << id; good = good && uses[id] == 1; }
        e.count++;
        if (!good || r.ids.toSet().size() != r.ids.size()) { lock(&e.corrected, original, ids, Setting::Invalid); continue; }
        if (ids != r.ids) { lock(&e.corrected, original, ids, Setting::Outdated); continue; }       /* the other half of a swap is gone */

        QVector<Was> now;
        for (const QString &id : ids) { Was w; w.tested = !original.property(id)->untested; w.meaning = meaning(*original.property(id)); now << w; }
        bool same = true, means = true;                         /* the definition is that of the time of the correction; it has the same meaning */
        for (int i = 0; i < ids.size(); i++) { means = means && now[i].meaning == r.was[i].meaning; same = same && means && now[i].tested == r.was[i].tested; }
        const bool right = r.c.kind == Correction::Meaning && meaning(r.c.name, r.c.choices, r.c.inverted) == r.was[0].meaning;
        if (!same) {
            const bool fits = r.c.kind == Correction::Meaning ? now[0].meaning == meaning(r.c.name, r.c.choices, r.c.inverted) : r.c.kind == Correction::Swap && now[0].meaning == r.was[1].meaning && now[1].meaning == r.was[0].meaning;
            if (!fits) { lock(&e.corrected, original, ids, Setting::Outdated); continue; }
            /* The definition says now what the user has said. What was compared stays as the note that it is right. */
            e.count--;
            e.lines.remove(key);
            if (!right) for (const QString &id : ids) *news << original.property(id)->name;
            if (right && now[0].tested) continue;
            for (int i = 0; i < ids.size(); i++) {
                if (!(i ? r.c.withCompared : r.c.compared)) continue;
                Setting s = *original.property(ids[i]);
                Record note;
                note.ids << ids[i];
                note.c.name = s.name; note.c.choices = s.choices; note.c.inverted = s.inverted; note.c.compared = true;
                e.lines.insert(ids[i], text(original, note.ids, note.c));
                apply(note, original, &e.corrected);
            }
            continue;
        }
        if (!apply(r, original, &e.corrected)) lock(&e.corrected, original, ids, Setting::Invalid);
        else if (right) e.count--;
    }
    /* Requests are made by name, so two settings with the same one would both be written with one click. Each round gives at least one
     * of them back the name of the definition, and no two of those are the same. Of a swap the other half follows in the next round. */
    for (bool again = true; again; ) {
        again = false;
        QMap<QString, QStringList> names;
        for (const Setting &s : e.corrected.settings) names[s.name] << s.id();
        for (const QStringList &same : names) {
            if (same.size() < 2) continue;
            again = true;
            lock(&e.corrected, original, same, Setting::Clash);
        }
    }
    return e;
}

/* ---- the corrections of all models ---- */

static QString key(const QString &model, const QString &property = QString()) { return "correction/" + model + (property.isEmpty() ? "" : '/' + property); }

Corrections::Corrections(const QHash<QString, Model> &models)
{
    for (QHash<QString, Model>::const_iterator m = models.constBegin(); m != models.constEnd(); ++m) {
        Lines lines;
        settings().beginGroup(key(m.key()));
        for (const QString &k : settings().childKeys()) lines.insert(k, settings().value(k).toString());
        settings().endGroup();
        QStringList news;
        const Entry e = applied(*m, lines, &news);
        m_models.insert(m.key(), e);
        if (e.lines != lines) store(m.key(), e);
        for (const QString &n : news) m_news << News{ m.key(), n };
    }
}

const Model *Corrections::model(const QString &name) const
{
    const QHash<QString, Entry>::const_iterator m = m_models.constFind(name);
    return m == m_models.constEnd() ? nullptr : &m->corrected;
}

const Model *Corrections::original(const QString &name) const
{
    const QHash<QString, Entry>::const_iterator m = m_models.constFind(name);
    return m == m_models.constEnd() ? nullptr : &m->original;
}

int Corrections::count(const QString &model) const { return m_models.value(model).count; }

QVector<Corrections::News> Corrections::takeNews()
{
    const QVector<News> n = m_news;
    m_news.clear();
    return n;
}

void Corrections::store(const QString &model, const Entry &e)
{
    settings().remove(key(model));
    for (Lines::const_iterator l = e.lines.constBegin(); l != e.lines.constEnd(); ++l) settings().setValue(key(model, l.key()), *l);
    m_models.insert(model, e);
}

/* The lines without those that say something about these properties. */
template <class Lines> static Lines without(Lines lines, const QStringList &ids)
{
    for (const QString &k : lines.keys()) for (const QString &id : parsed(k, lines[k]).ids) if (ids.contains(id)) lines.remove(k);
    return lines;
}

bool Corrections::set(const QString &model, const QString &property, const Correction &correction)
{
    const Model *m = original(model);
    if (!m || !m->property(property)) return false;
    Correction c = correction;
    QStringList ids(property);
    if (c.kind == Correction::Swap) {
        const Setting *a = m->property(property), *b = m->property(c.with);
        if (!b || a == b) return false;
        ids << c.with;
        if (qMakePair(b->siid, b->piid) < qMakePair(a->siid, a->piid)) { ids = QStringList{ c.with, property }; c.with = property; std::swap(c.compared, c.withCompared); }
    }
    /* Of a swap the user can say about each half that it is right. The other one keeps its meaning, which it has from the same line. */
    const Setting &now = *this->model(model)->property(property);
    if (c.kind == Correction::Meaning && now.corrected && meaning(c.name, c.choices, c.inverted) == meaning(now)) {
        const Lines &all = m_models[model].lines;
        for (Lines::const_iterator l = all.constBegin(); l != all.constEnd(); ++l) {
            Record r = parsed(l.key(), *l);
            if (r.c.kind != Correction::Swap || !r.ids.contains(property)) continue;
            (r.ids[0] == property ? r.c.compared : r.c.withCompared) = c.compared;
            ids = r.ids;
            c = r.c;
            break;
        }
    }
    Lines lines = without(m_models[model].lines, ids);
    lines.insert(ids[0], text(*m, ids, c));
    QStringList news;
    const Entry e = applied(*m, lines, &news);
    for (const QString &id : ids) { const Setting::Lock l = e.corrected.property(id)->lock; if (l == Setting::Invalid || l == Setting::Clash || l == Setting::Outdated) return false; }
    store(model, e);
    return true;
}

bool Corrections::keep(const QString &model, const QString &property)
{
    const Model *m = this->model(model);
    const Setting *s = m ? m->property(property) : nullptr;
    if (!s || s->lock != Setting::Outdated) return false;
    const Lines lines = m_models[model].lines;
    for (Lines::const_iterator l = lines.constBegin(); l != lines.constEnd(); ++l) { const Record r = parsed(l.key(), *l); if (r.ids.contains(property)) return set(model, l.key(), r.c); }
    return false;
}

bool Corrections::remove(const QString &model, const QString &property)
{
    const Model *m = original(model);
    if (!m) return false;
    QStringList ids(property);
    const Setting *s = this->model(model)->property(property);
    if (s && s->lock == Setting::Clash) for (const Setting &x : this->model(model)->settings) if (x.lock == Setting::Clash) ids << x.id();     /* the line can be that of the other one */
    const Lines lines = m_models[model].lines, left = without(lines, ids);
    if (left == lines) return false;
    QStringList news;
    store(model, applied(*m, left, &news));
    return true;
}

bool Corrections::remove(const QString &model)
{
    if (!m_models.contains(model) || m_models[model].lines.isEmpty()) return false;
    QStringList news;
    store(model, applied(m_models[model].original, Lines(), &news));
    return true;
}
