#include "camera_settings.h"
#include "connect.h"
#include "library.h"
#include <QJsonArray>

static const int CHECK_SECONDS[] = { 2, 3, 5 };                 /* after a change was accepted, until the camera is asked for it; the next ones if it still has another value */
static const int RETRY_SECONDS[] = { 30, 5 * 60, 30 * 60 };     /* after each failed try; then the change has failed */
static const int OFFLINE_SECONDS = 5 * 60;                      /* the cloud says so, but the app does not: until the next request */
static const int LOOKS = int(sizeof CHECK_SECONDS / sizeof *CHECK_SECONDS);
static const int RETRIES = int(sizeof RETRY_SECONDS / sizeof *RETRY_SECONDS);
static const int CODE_OFFLINE = -704042011;                     /* of the cloud */

QDateTime (*CameraSettings::clock)() = [] { return QDateTime::currentDateTime(); };

/* ---- settings.ini ---- */

/* camera/<ID>/known/<name>: the value; read/<name>: when it was read; wanted/<name>: a change that waits; tries/<name>:
 * "<tries> <problem> <code>" if it did not work. All of it is checked against the definition of the model.
 * known/<property> and read/<property>: the same for a setting that is not simply one of models.json. It is what the camera has
 * sent, so that no correction can make it wrong. A change of such a setting is never stored. */
static QString key(const QByteArray &did, const char *what, const QString &name = QString())
{
    const QString group = QString("camera/%1/%2").arg(QString::fromLatin1(did), QLatin1String(what));
    return name.isEmpty() ? group : group + '/' + name;
}

/* The ID goes into requests, which must be ASCII, and into settings.ini. */
static bool plain(const QByteArray &did)
{
    if (did.isEmpty() || did.size() > 64) return false;
    for (const char c : did) if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && c != '.' && c != '-' && c != '_') return false;
    return true;
}

CameraSettings::CameraSettings(const QJsonObject &models, QObject *parent, const QJsonObject &untested) : QObject(parent), m_models(models_read(models, untested)), m_cloud(nullptr)
{
    QSettings &s = settings();
    s.beginGroup("camera");
    const QStringList cameras = s.childGroups();
    s.endGroup();
    for (const QString &c : cameras) {                          /* those with a change that waits; the others when they are asked for */
        s.beginGroup("camera/" + c + "/wanted");
        const bool wanted = !s.childKeys().isEmpty();
        s.endGroup();
        if (wanted && plain(c.toLatin1())) m_items.insert(c.toLatin1(), Item());
    }
}

CameraSettings::Item *CameraSettings::item(const QByteArray &did)
{
    if (m_items.contains(did) && m_items[did].loaded) return &m_items[did];
    const Model *m = model(did);
    if (!m) return nullptr;
    Item &i = m_items[did];
    i.loaded = true;
    i.model = cell_model(cell_find(did));
    for (const Setting &s : m->settings) {
        Known k;
        if (!s.plain()) {
            k.raw = s.fromRawText(settings().value(key(did, "known", s.id())).toString());
            k.value = s.fromCamera(k.raw);
            const qint64 read = settings().value(key(did, "read", s.id())).toLongLong();
            k.read = QDateTime::fromSecsSinceEpoch(read);
            if (!k.raw.isUndefined() && read > 0) i.known.insert(s.name, k);
            for (const QString &name : { s.name, s.origin }) if (settings().contains(key(did, "wanted", name))) forget(did, name);
            continue;
        }
        k.value = s.fromText(settings().value(key(did, "known", s.name)).toString());
        const qint64 read = settings().value(key(did, "read", s.name)).toLongLong();
        k.read = QDateTime::fromSecsSinceEpoch(read);
        k.raw = s.toCamera(k.value);
        if (k.value.isValid() && read > 0) i.known.insert(s.name, k);
        Wish w;
        w.value = s.readOnly ? QVariant() : s.fromText(settings().value(key(did, "wanted", s.name)).toString());
        if (!w.value.isValid()) continue;
        const QStringList tries = settings().value(key(did, "tries", s.name)).toString().split(' ');
        if (tries.size() == 3 && tries[0].toInt() > 0 && tries[1].toInt() >= Refused && tries[1].toInt() <= NotTaken) {
            w.tries = tries[0].toInt();
            w.problem = Problem(tries[1].toInt());
            w.code = tries[2].toInt();
            w.failed = w.tries > RETRIES;
        }
        i.wishes.insert(s.name, w);
    }
    return &i;
}

void CameraSettings::store(const QByteArray &did, const QString &name, const Wish &w)
{
    const Model *m = model(did);
    const Setting *s = m ? m->find(name) : nullptr;
    if (s && !s->plain()) return;
    settings().setValue(key(did, "wanted", name), Setting::toText(w.value));
    if (w.tries) settings().setValue(key(did, "tries", name), QString("%1 %2 %3").arg(w.tries).arg(int(w.problem)).arg(w.code));
    else settings().remove(key(did, "tries", name));
}

void CameraSettings::forget(const QByteArray &did, const QString &name)
{
    settings().remove(key(did, "wanted", name));
    settings().remove(key(did, "tries", name));
}

void CameraSettings::know(const QByteArray &did, Item &i, const Setting &s, const Known &k)
{
    const QString name = s.plain() ? s.name : s.id();
    i.known.insert(s.name, k);
    if (!s.lists(k.raw)) { settings().remove(key(did, "known", name)); settings().remove(key(did, "read", name)); return; }
    settings().setValue(key(did, "known", name), s.plain() ? Setting::toText(k.value) : Setting::rawText(k.raw));
    settings().setValue(key(did, "read", name), k.read.toSecsSinceEpoch());
}

/* ---- for the window ---- */

const Model *CameraSettings::model(const QByteArray &did) const
{
    const QWidget *cell = plain(did) ? cell_find(did) : nullptr;
    return cell ? m_models.model(cell_model(cell)) : nullptr;
}

/* A camera that is asleep, or whose video has failed, still takes settings. */
CameraSettings::Reach CameraSettings::reach(const QByteArray &did)
{
    QWidget *cell = cell_find(did);
    if (!cell) return Gone;
    if (!cell_state(cell)) cell_button(cell, "play_btn_");      /* never shown: the app begins to look for its state then */
    const int state = cell_state(cell);
    return state == CellOffline ? Offline : !state || state == CellReading ? Unclear : Online;
}

CameraSettings::Known CameraSettings::known(const QByteArray &did, const QString &name)
{
    const Item *i = item(did);
    return i ? i->known.value(name) : Known();
}

CameraSettings::Change CameraSettings::change(const QByteArray &did, const QString &name)
{
    Change c;
    const Item *i = item(did);
    if (!i || !i->wishes.contains(name)) return c;
    const Wish w = i->wishes.value(name);
    c.value = w.value;
    c.problem = w.problem;
    c.code = w.code;
    const bool sending = m_sent == Write && m_did == did && m_values.value(name) == w.value;
    c.state = w.failed ? Failed : w.accepted || sending ? Sending : Waiting;
    return c;
}

bool CameraSettings::read(const QByteArray &did)
{
    if (!item(did) || !available()) return false;
    const Reach r = reach(did);
    if (r != Online && r != Unclear) return false;
    if (!reading(did)) { m_reads << did; m_version++; }
    next();
    return true;
}

bool CameraSettings::want(const QByteArray &did, const QString &name, const QVariant &value)
{
    Item *i = item(did);
    const Model *m = model(did);
    if (!i || !m) return false;                                 /* a camera that is gone is still known here */
    const Setting *s = m->find(name);
    Wish w;
    w.value = s && s->writable() && s->standing != Setting::Untested ? s->checked(value) : QVariant();
    if (!w.value.isValid()) return false;
    i->wishes.insert(name, w);
    store(did, name, w);
    m_version++;
    next();
    return true;
}

void CameraSettings::cancel(const QByteArray &did, const QString &name)
{
    Item *i = item(did);
    if (!i || !i->wishes.remove(name)) return;
    forget(did, name);
    m_version++;
}

void CameraSettings::cancel(const QByteArray &did)
{
    settings().remove(key(did, "wanted"));
    settings().remove(key(did, "tries"));
    if (m_items.contains(did)) m_items[did].wishes.clear();
    m_version++;
}

QVector<CameraSettings::Applied> CameraSettings::takeApplied()
{
    const QVector<Applied> v = m_applied;
    m_applied.clear();
    return v;
}

QVector<CameraSettings::Dropped> CameraSettings::takeDropped()
{
    const QVector<Dropped> v = m_dropped;
    m_dropped.clear();
    return v;
}

/* ---- corrections ---- */

bool CameraSettings::correct(const QString &model, const QString &property, const Correction &c)
{
    const Model *m = m_models.model(model);
    if (!m) return false;
    const Model before = *m;
    if (!m_models.set(model, property, c)) return false;
    redefine(model, before);
    return true;
}

bool CameraSettings::keepCorrection(const QString &model, const QString &property)
{
    const Model *m = m_models.model(model);
    if (!m) return false;
    const Model before = *m;
    if (!m_models.keep(model, property)) return false;
    redefine(model, before);
    return true;
}

bool CameraSettings::uncorrect(const QString &model, const QString &property)
{
    const Model *m = m_models.model(model);
    if (!m) return false;
    const Model before = *m;
    if (!(property.isEmpty() ? m_models.remove(model) : m_models.remove(model, property))) return false;
    redefine(model, before);
    return true;
}

static bool alike(const Setting &x, const Setting &y)
{
    return x.name == y.name && x.choices == y.choices && x.inverted == y.inverted && x.standing == y.standing && x.lock == y.lock;
}

void CameraSettings::redefine(const QString &model, const Model &before)
{
    m_revisions[model]++;
    m_version++;
    const Model &now = *m_models.model(model);
    QStringList names;                                          /* before and now: a name can go to another property */
    for (const Setting &s : now.settings) { const Setting &was = *before.property(s.id()); if (!alike(s, was)) names << s.name << was.name << s.id(); }
    for (const QByteArray &did : m_items.keys()) {
        Item &i = m_items[did];
        if (!i.loaded || i.model != model) continue;            /* the others are checked against the new definition when they are read */
        for (const QString &name : names) {
            if (i.wishes.remove(name)) m_dropped << Dropped{ did, name };
            forget(did, name);
            i.known.remove(name);
            i.checks.remove(name);
            settings().remove(key(did, "known", name));
            settings().remove(key(did, "read", name));
        }
        if (reach(did) == Online && !m_reads.contains(did)) m_reads << did;
    }
    next();
}

/* ---- the requests ---- */

void CameraSettings::step()
{
    for (const QByteArray &did : m_items.keys()) {
        Item *i = item(did);
        if (!i || (i->wishes.isEmpty() && i->checks.isEmpty())) continue;
        const Reach r = reach(did);
        if (r == Offline) i->offline = true;
        else if (r == Online && i->offline) {                   /* it is back: what waited for it need not wait any longer */
            i->offline = false;
            for (Wish &w : i->wishes) w.due = QDateTime();
            for (QDateTime &t : i->checks) t = QDateTime();
        }
    }
    next();
}

/* A number that is not one is no success. */
static int codeOf(const QJsonObject &o) { return o.contains("code") ? o.value("code").toInt(-1) : 0; }

static bool over(const QDateTime &t) { return !t.isValid() || t <= CameraSettings::clock(); }

/* One request at a time: what the user has changed, then what became of it, then the rest. */
void CameraSettings::next()
{
    if (m_sent != Nothing || m_off || m_cloud.busy()) return;
    for (const QByteArray &did : m_items.keys()) {
        const Item *i = item(did);
        if (!i || (i->wishes.isEmpty() && i->checks.isEmpty()) || !model(did) || reach(did) != Online) continue;
        if (sendWrite(did, *i) || sendCheck(did, *i)) return;
    }
    for (int n = 0; n < m_reads.size(); ) {
        const QByteArray did = m_reads[n];
        const Reach r = reach(did);
        if (r == Unclear) { n++; continue; }
        m_reads.removeAt(n);
        m_version++;
        const Model *m = model(did);
        if (r != Online || !m) continue;
        QMap<QString, QVariant> all;
        for (const Setting &s : m->settings) all.insert(s.name, QVariant());
        request(All, did, all);
        return;
    }
}

bool CameraSettings::sendWrite(const QByteArray &did, const Item &i)
{
    QMap<QString, QVariant> values;
    for (QMap<QString, Wish>::const_iterator w = i.wishes.constBegin(); w != i.wishes.constEnd(); ++w)
        if (!w->failed && !w->accepted && over(w->due)) values.insert(w.key(), w->value);
    if (values.isEmpty()) return false;
    request(Write, did, values);
    return true;
}

bool CameraSettings::sendCheck(const QByteArray &did, const Item &i)
{
    QMap<QString, QVariant> names;
    for (QMap<QString, QDateTime>::const_iterator c = i.checks.constBegin(); c != i.checks.constEnd(); ++c) if (over(*c)) names.insert(c.key(), QVariant());
    if (names.isEmpty()) return false;
    request(Some, did, names);
    return true;
}

/* The properties and their numbers come from the definition of the model, here and nowhere else. */
void CameraSettings::request(Kind kind, const QByteArray &did, const QMap<QString, QVariant> &values)
{
    QJsonArray params;
    for (const Setting &s : model(did)->settings) {
        if (!values.contains(s.name)) continue;
        QJsonObject o{ { "did", QString::fromLatin1(did) }, { "siid", s.siid }, { "piid", s.piid } };
        if (kind == Write) {
            const QJsonValue v = s.toCamera(values.value(s.name));
            if (s.readOnly || v.isUndefined()) continue;
            o.insert("value", v);
        }
        params << o;
    }
    m_sent = kind;
    m_did = did;
    m_model = *model(did);
    m_name = cell_model(cell_find(did));
    m_revision = m_revisions.value(m_name);
    m_values = values;
    m_version++;
    m_cloud.send(kind == Write ? Cloud::Set : Cloud::Get, QJsonObject{ { "params", params } }, [this](const Cloud::Answer &a) { answered(a); });
}

void CameraSettings::answered(const Cloud::Answer &a)
{
    const Kind kind = m_sent;
    m_sent = Nothing;
    m_version++;
    if (!a.sent) { m_off = true; return; }
    if (!model(m_did) || !m_items.contains(m_did)) { next(); return; }      /* the user has logged out, for example; a change is sent again later */
    if (m_revision != m_revisions.value(m_name) || m_name != cell_model(cell_find(m_did))) {
        /* The meaning of a setting was changed meanwhile, and redefine() has the camera read again. */
        next();
        return;
    }
    const Model *m = &m_model;
    Item &i = m_items[m_did];

    Problem problem = NoProblem;
    int code = codeOf(a.body);
    if (!a.answered) { problem = NoAnswer; code = 0; }
    else if (code) problem = Refused;
    else if (!a.body.value("result").isArray()) problem = NoAnswer;
    QMap<QString, Result> results;
    if (!problem) for (const QJsonValue &v : a.body.value("result").toArray()) {
        const QJsonObject o = v.toObject();
        if (o.value("did").toString() != QString::fromLatin1(m_did)) continue;
        for (const Setting &s : m->settings) {
            if (s.siid != o.value("siid").toInt() || s.piid != o.value("piid").toInt() || !m_values.contains(s.name)) continue;
            Result r;
            r.there = true;
            r.code = codeOf(o);
            r.value = o.value("value");
            results.insert(s.name, r);
        }
    }

    if (kind == Write) written(i, results, problem, code);
    else {
        /* For a camera that is offline the cloud sends some of the last values that it knows, as if they were new. */
        const bool offline = reach(m_did) != Online;
        if (!offline) for (QMap<QString, Result>::const_iterator r = results.constBegin(); r != results.constEnd(); ++r) {
            const Setting &s = *m->find(r.key());
            if (r->code && !s.plain()) i.known[s.name].code = r->code;
            if (r->code) continue;
            Known k;
            k.raw = r->value;
            k.value = s.fromCamera(r->value);
            k.read = clock();
            if (k.value.isValid() || !s.plain()) know(m_did, i, s, k);
        }
        if (kind == Some && !offline) readAgain(*m, i, results, problem, code);     /* else the checks stay */
    }
    next();
}

void CameraSettings::failed(Wish &w, Problem problem, int code)
{
    w.accepted = false;
    w.problem = problem;
    w.code = code;
    w.tries++;
    w.failed = w.tries > RETRIES;
    if (!w.failed) w.due = clock().addSecs(RETRY_SECONDS[w.tries - 1]);
}

void CameraSettings::written(Item &i, const QMap<QString, Result> &results, Problem problem, int code)
{
    for (const QString &name : m_values.keys()) {
        const Result r = results.value(name);
        const Problem p = problem ? problem : !r.there ? NoAnswer : r.code ? Refused : NoProblem;
        const int c = problem ? code : r.code;
        const bool ours = i.wishes.contains(name) && i.wishes[name].value == m_values.value(name);     /* it was neither cancelled nor changed meanwhile */
        if (!p || !ours) i.checks[name] = clock().addSecs(CHECK_SECONDS[0]);       /* the camera may have the value now */
        if (!ours) continue;
        Wish &w = i.wishes[name];
        if (!p) { w.accepted = true; w.looks = 0; }
        else if (p == Refused && c == CODE_OFFLINE) w.due = clock().addSecs(OFFLINE_SECONDS);
        else { failed(w, p, c); store(m_did, name, w); }
    }
}

void CameraSettings::readAgain(const Model &m, Item &i, const QMap<QString, Result> &results, Problem problem, int code)
{
    for (const QString &name : m_values.keys()) {
        const Result r = results.value(name);
        const Problem p = problem ? problem : !r.there ? NoAnswer : r.code ? Refused : NoProblem;
        const int c = problem ? code : r.code;
        if (p == Refused && c == CODE_OFFLINE) { i.checks[name] = clock().addSecs(OFFLINE_SECONDS); continue; }
        i.checks.remove(name);
        if (!i.wishes.contains(name) || !i.wishes[name].accepted) continue;
        Wish &w = i.wishes[name];
        if (!p && m.find(name)->fromCamera(r.value) == w.value) {
            m_applied << Applied{ m_did, name, w.value };
            i.wishes.remove(name);
            forget(m_did, name);
        } else if (!p && ++w.looks < LOOKS) i.checks[name] = clock().addSecs(CHECK_SECONDS[w.looks]);
        else {
            failed(w, p ? p : NotTaken, c);
            store(m_did, name, w);
        }
    }
}
