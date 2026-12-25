#include "camera_settings.h"
#include "connect.h"
#include "library.h"
#include <QFile>
#include <QJsonArray>
#include <algorithm>

static const int CHECK_SECONDS[] = { 2, 3, 5 };                 /* after a change was accepted, until the camera is asked for it; the next ones if it still has another value */
static const int ARRIVE_SECONDS = 2 + 3 + 5;                    /* so long after a request the camera may still take the value */
static const int RETRY_SECONDS[] = { 30, 5 * 60, 30 * 60 };     /* after each failed try; then the change has failed */
static const int OFFLINE_SECONDS = 5 * 60;                      /* the cloud says so, but the app does not: until the next request */
static const int LOOKS = int(sizeof CHECK_SECONDS / sizeof *CHECK_SECONDS);
static const int RETRIES = int(sizeof RETRY_SECONDS / sizeof *RETRY_SECONDS);
static const int CODE_OFFLINE = -704042011;                     /* of the cloud */
static const int LATE_SECONDS = 10;                             /* a change made with the Mi Home app can still arrive after a comparison was broken off */
static const int UNDO_SECONDS = 60;                             /* for the user to say that the camera is still as it should be */

QDateTime (*CameraSettings::clock)() = [] { return QDateTime::currentDateTime(); };

/* ---- settings.ini ---- */

/* camera/<ID>/known/<name>: the value; read/<name>: when it was read; wanted/<name>: a change that waits; tries/<name>:
 * "<tries> <problem> <code>" if it did not work. All of it is checked against the definition of the model.
 * known/<property> and read/<property>: the same for a setting that is not simply one of models.json. It is what the camera has
 * sent, so that no correction can make it wrong. A change of such a setting is never stored.
 * before/<property>: "<held or sent> <value before the first trial> <value that was tried>", as the camera calls them.
 * understood/<model>: the user knows that nobody has compared its settings. */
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
        s.beginGroup("camera/" + c + "/before");
        const bool tried = !s.childKeys().isEmpty();
        s.endGroup();
        if ((wanted || tried) && plain(c.toLatin1())) m_items.insert(c.toLatin1(), Item());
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
    /* A trial of an earlier start. Nothing is written because of it unless the user asks for that. */
    for (const Setting &s : m_models.original(i.model)->settings) {
        const QStringList l = settings().value(key(did, "before", s.id())).toString().split(' ');
        Attempt a;
        if (l.size() != 3 || (l[0] != "held" && l[0] != "sent") || s.readOnly) continue;
        a.before = s.fromRawText(l[1]);
        a.tried = s.fromRawText(l[2]);
        if (a.before.isUndefined()) continue;
        a.sent = l[0] == "sent";
        a.unsure = !a.sent;
        a.state = Trial::Unfinished;
        i.attempts.insert(s.id(), a);
        if (a.unsure && a.tried == a.before) {                  /* of a comparison, in which the user has perhaps just changed something */
            i.unread = true;
            i.late = i.ask = clock().addSecs(LATE_SECONDS);
        }
        if (a.sent && !i.told) { m_unfinished << did; i.told = true; }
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

QMap<QString, QJsonValue> CameraSettings::snapshot(const QByteArray &did)
{
    const Item *i = item(did);
    return i ? i->last : QMap<QString, QJsonValue>();
}

CameraSettings::Change CameraSettings::change(const QByteArray &did, const QString &name)
{
    Change c;
    const Item *i = item(did);
    if (i && i->run.number) {
        const Setting *s = m_models.model(i->model)->property(i->run.property);
        if (s->name == name) { c.value = s->fromCamera(i->run.value); c.state = Sending; return c; }
    }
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
    w.value = s && s->writable() ? s->checked(value) : QVariant();
    if (!w.value.isValid()) return false;
    if (s->standing == Setting::Untested) return tryOut(did, *i, *s, w.value);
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

void CameraSettings::redefine(const QString &model, const Model &before)
{
    m_revisions[model]++;
    m_version++;
    const Model &now = *m_models.model(model);
    QStringList names;                                          /* before and now: a name can go to another property */
    for (const Setting &s : now.settings) { const Setting &was = *before.property(s.id()); if (!s.same(was)) names << s.name << was.name << s.id(); }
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
        if (i.run.number && !i.run.back && i.run.step != Run::Look && !now.property(i.run.property)->same(*before.property(i.run.property))) {
            m_dropped << Dropped{ did, now.property(i.run.property)->name };        /* it was chosen with the old meaning */
            const QString property = i.run.property;
            end(did, i, Trial::Failed, NoProblem, 0);
            if (i.attempts[property].before.isUndefined()) i.attempts.remove(property);
        }
        if (reach(did) == Online && !m_reads.contains(did)) m_reads << did;
    }
    next();
}

/* ---- the requests ---- */

static bool over(const QDateTime &t) { return !t.isValid() || t <= CameraSettings::clock(); }

void CameraSettings::step()
{
    for (const QByteArray &did : m_items.keys()) {
        Item *i = item(did);
        if (!i) continue;
        if (i->run.number || i->restore.number || !i->attempts.isEmpty()) watch(did, *i, reach(did));
        if (i->late.isValid() && over(i->late) && !i->comparing && !i->run.number && !i->restore.number && reach(did) == Online) { i->late = QDateTime(); read(did); }
        if (i->unread && over(i->ask) && !i->comparing && !i->run.number && !i->restore.number && reach(did) == Online) {
            i->ask = clock().addSecs(RETRY_SECONDS[qMin(i->asked++, RETRIES - 1)]);
            read(did);
        }
        if (i->wishes.isEmpty() && i->checks.isEmpty()) continue;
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

/* One request at a time: what the user has changed, then what became of it, then the rest. */
void CameraSettings::next()
{
    if (m_sent != Nothing || m_off || m_cloud.busy()) return;
    m_run = 0;
    m_restore = 0;
    for (const QByteArray &did : m_items.keys()) {
        Item *i = item(did);
        if (!i || (i->wishes.isEmpty() && i->checks.isEmpty() && !i->run.number && !i->restore.number) || !model(did) || reach(did) != Online) continue;
        if (i->restore.number && sendRestore(did, *i)) return;
        if (i->run.number && sendTry(did, *i)) return;
        if ((!i->run.number && !i->comparing && !i->restore.number && sendWrite(did, *i)) || sendCheck(did, *i)) return;       /* the other changes wait for the end of the trial or comparison */
    }
    for (int n = 0; n < m_reads.size(); ) {
        const QByteArray did = m_reads[n];
        const Reach r = reach(did);
        if (r == Unclear) { n++; continue; }
        m_reads.removeAt(n);
        m_version++;
        const Model *m = model(did);
        if (r != Online || !m) continue;
        readAll(did, 0);
        return;
    }
}

static QList<int> services(const Model &m)
{
    QList<int> l;
    for (const Setting &s : m.settings) if (!l.contains(s.siid)) l << s.siid;
    std::sort(l.begin(), l.end());
    return l;
}

void CameraSettings::readAll(const QByteArray &did, int run, int restore)
{
    m_run = run;
    m_restore = restore;
    m_some = false;
    m_results.clear();
    m_services = m_items[did].split ? services(*model(did)) : QList<int>{ 0 };
    readPart(did);
}

void CameraSettings::readPart(const QByteArray &did)
{
    m_service = m_services.takeFirst();
    QMap<QString, QVariant> names;
    for (const Setting &s : model(did)->settings) if (!m_service || s.siid == m_service) names.insert(s.name, QVariant());
    request(All, did, names);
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
    m_values = values;
    send(did, params, kind);
}

void CameraSettings::send(const QByteArray &did, const QJsonArray &params, Kind kind)
{
    m_sent = kind;
    m_did = did;
    m_model = *model(did);
    m_name = cell_model(cell_find(did));
    m_revision = m_revisions.value(m_name);
    m_version++;
    m_cloud.send(kind == Write || kind == Try || kind == RestoreWrite ? Cloud::Set : Cloud::Get, QJsonObject{ { "params", params } }, [this](const Cloud::Answer &a) { answered(a); });
}

void CameraSettings::answered(const Cloud::Answer &a)
{
    const Kind kind = m_sent;
    m_sent = Nothing;
    m_version++;
    if (!a.sent) { m_off = true; return; }
    if (!model(m_did) || !m_items.contains(m_did)) { next(); return; }      /* the user has logged out, for example; a change is sent again later */
    Item &i = m_items[m_did];
    const bool ours = m_run && i.run.number == m_run;           /* else that trial is over */
    const bool restoring = m_restore && i.restore.number == m_restore;
    if (ours && kind == Try) i.run.due = clock().addSecs(CHECK_SECONDS[0]);
    if (restoring && kind == RestoreWrite) i.restore.due = clock().addSecs(CHECK_SECONDS[0]);
    if (m_revision != m_revisions.value(m_name) || m_name != cell_model(cell_find(m_did))) {
        /* The meaning of a setting was changed meanwhile, and redefine() has the camera read again. A trial goes on: it looks at what
         * the camera has, or asks once more for what it wanted to read. */
        next();
        return;
    }
    const Model *m = &m_model;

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
    else if (kind == Try) {
        const Result r = results.value(m_values.firstKey());
        if (ours) { i.run.problem = problem ? problem : !r.there ? NoAnswer : r.code ? Refused : NoProblem; i.run.code = problem ? code : r.code; }
    } else if (kind == RestoreWrite) {
        if (restoring) {
            if (problem) { i.restore.problem = problem; i.restore.code = code; }
            else for (const QString &name : m_values.keys()) {
                const Result r = results.value(name);
                if (!r.there) { if (!i.restore.problem) i.restore.problem = NoAnswer; }
                else if (r.code) { i.restore.problem = Refused; i.restore.code = r.code; break; }
            }
        }
    } else {
        if (kind == All && reach(m_did) == Online) {
            /* One property that the camera does not know can make it refuse the whole request. Only models that nobody has tested have such. */
            bool untested = false;
            for (const Setting &s : m->settings) untested = untested || s.untested;
            if (problem == Refused && code != CODE_OFFLINE && !m_service && untested) { i.split = true; m_services = services(*m); readPart(m_did); return; }
            if (!problem) m_some = true;
            else if (problem == Refused && m_service) for (const QString &name : m_values.keys()) { Result r; r.there = true; r.code = code; results.insert(name, r); }
            for (QMap<QString, Result>::const_iterator r = results.constBegin(); r != results.constEnd(); ++r) m_results.insert(r.key(), *r);
            if (!m_services.isEmpty()) { readPart(m_did); return; }
            results = m_results;
            if (m_service && !m_some) i.split = false;          /* it is not because of one of them */
            if (m_some) { problem = NoProblem; code = 0; }
        }
        /* For a camera that is offline the cloud sends some of the last values that it knows, as if they were new. */
        const bool offline = reach(m_did) != Online;
        if (kind == All) i.last.clear();
        if (!offline) for (QMap<QString, Result>::const_iterator r = results.constBegin(); r != results.constEnd(); ++r) {
            const Setting &s = *m->find(r.key());
            if (r->code && !s.plain()) i.known[s.name].code = r->code;
            if (r->code) continue;
            i.last.insert(s.id(), r->value);
            Known k;
            k.raw = r->value;
            k.value = s.fromCamera(r->value);
            k.read = clock();
            if (k.value.isValid() || !s.plain()) know(m_did, i, s, k);
        }
        if (kind == Some && !offline) readAgain(*m, i, results, problem, code);     /* else the checks stay */
        if (kind == All) {
            i.readCount++;
            i.readOk = !offline && !problem;
            if (!offline) {
                const bool unread = i.unread && !i.comparing;
                if (unread) i.unread = false;
                if (!i.comparing) for (const QString &id : i.attempts.keys()) {
                    Attempt &x = i.attempts[id];
                    const Result r = results.value(m->property(id)->name);
                    if (x.sent || x.before.isUndefined() || i.run.property == id || !r.there || r.code || (i.restore.number && i.restore.values.contains(id))) { i.unread = i.unread || (unread && x.unsure); continue; }
                    /* The app has sent nothing: it ended before that, or a comparison was broken off. */
                    if (r.value != x.before) {
                        if (unread && x.unsure && !i.told) { m_unfinished << m_did; i.told = true; }
                        x.unsure = false;
                    } else if (!i.late.isValid()) drop(m_did, i, id);       /* also if the user has set it back with the Mi Home app */
                    else i.unread = i.unread || unread;
                }
                if (ours) looked(m_did, i, results, problem, code);
                if (restoring) restoredLook(m_did, i, results, problem, code);
            }
        }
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
        if (p != Refused) i.arriving[name] = clock().addSecs(ARRIVE_SECONDS);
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
            i.arriving.remove(name);
            forget(m_did, name);
        } else if (!p && ++w.looks < LOOKS) i.checks[name] = clock().addSecs(CHECK_SECONDS[w.looks]);
        else {
            failed(w, p ? p : NotTaken, c);
            store(m_did, name, w);
        }
    }
}

/* ---- trials ---- */

bool CameraSettings::understood(const QString &model) { return settings().value("understood/" + model).toBool(); }

void CameraSettings::understand(const QString &model)
{
    settings().setValue("understood/" + model, true);
    m_version++;
}

bool CameraSettings::tryOut(const QByteArray &did, Item &i, const Setting &s, const QVariant &value)
{
    const Known k = i.known.value(s.name);
    if (!available() || reach(did) != Online || trying(did) || (s.untested && !understood(i.model)) || k.code || !s.lists(k.raw) || s.toCamera(value) == k.raw) return false;
    begin(i, s.id(), s.toCamera(value), false);
    next();
    return true;
}

void CameraSettings::begin(Item &i, const QString &property, const QJsonValue &value, bool back)
{
    Attempt &a = i.attempts[property];
    a.state = Trial::Running;
    a.back = back;
    a.problem = NoProblem;
    a.code = 0;
    a.until = a.watched = QDateTime();
    if (!back) { a.also.clear(); a.off = a.recording = false; }
    i.run = Run();
    i.run.number = ++m_number;
    i.run.property = property;
    i.run.value = value;
    i.run.back = back;
    i.run.step = back ? Run::Send : Run::First;
    m_version++;
}

CameraSettings::Trial CameraSettings::trial(const QByteArray &did, const QString &name)
{
    Trial t;
    const Item *i = item(did);
    const Model *m = i ? m_models.model(i->model) : nullptr;
    const Setting *s = m ? m->find(name) : nullptr;
    if (!s || !i->attempts.contains(s->id())) return t;
    const Attempt a = i->attempts.value(s->id());
    if (a.unsure) return t;
    t.state = a.state;
    t.back = a.back;
    t.before = a.before;
    t.tried = a.tried;
    t.problem = a.problem;
    t.code = a.code;
    for (const QString &id : a.also) if (const Setting *x = m->property(id)) t.also << x->name;
    t.off = a.off;
    t.recording = a.recording;
    if (a.until.isValid()) t.seconds = int(qMax(qint64(0), clock().secsTo(a.until)));
    return t;
}

bool CameraSettings::trying(const QByteArray &did)
{
    const Item *i = item(did);
    if (!i) return false;
    for (const Attempt &a : i->attempts) if (a.until.isValid()) return true;
    return i->run.number != 0 || i->comparing || i->restore.number != 0;
}

bool CameraSettings::tried(const QByteArray &did)
{
    const Item *i = item(did);
    if (i) for (const Attempt &a : i->attempts) if (!a.before.isUndefined() && !a.unsure) return true;
    return false;
}

/* Neither the corrections nor the meaning of the value play a part here: it is the number that the camera had. */
bool CameraSettings::goBack(const QByteArray &did, const QString &name)
{
    Item *i = item(did);
    const Model *m = model(did);
    const Setting *s = i && m ? m->find(name) : nullptr;
    if (!s || !available() || reach(did) != Online || i->run.number || i->comparing || i->restore.number) return false;
    const Attempt a = i->attempts.value(s->id());
    if (a.before.isUndefined() || !m_models.original(i->model)->property(s->id())->lists(a.before)) return false;
    begin(*i, s->id(), a.before, true);
    next();
    return true;
}

bool CameraSettings::keep(const QByteArray &did, const QString &name)
{
    Item *i = item(did);
    const Model *m = i ? m_models.model(i->model) : nullptr;
    const Setting *s = m ? m->find(name) : nullptr;
    if (!s || !i->attempts.contains(s->id()) || i->run.property == s->id()) return false;
    drop(did, *i, s->id());
    return true;
}

bool CameraSettings::risky(const QByteArray &did, const QString &name)
{
    const Model *m = model(did);
    const Setting *s = m ? m->find(name) : nullptr;
    if (!s || s->standing != Setting::Untested) return false;
    const auto is = [](const Setting &x, const char *n) { return x.name == QLatin1String(n) || x.origin == QLatin1String(n); };      /* a correction can be wrong, too */
    if (is(*s, "power") || is(*s, "card_recording")) return true;
    if (!is(*s, "motion_detection") && !is(*s, "motion_from") && !is(*s, "motion_to")) return false;
    const Setting *card = m->find("card_recording");
    const QVariant mode = card && !card->obscure() ? known(did, card->name).value : QVariant();
    return !mode.isValid() || mode == "motion";                 /* else the card gets everything, or nothing, in any case */
}

QVector<QByteArray> CameraSettings::takeUnfinished()
{
    const QVector<QByteArray> v = m_unfinished;
    m_unfinished.clear();
    return v;
}

bool CameraSettings::settling(const QByteArray &did) const
{
    if (m_sent == Write && m_did == did) return true;
    const auto i = m_items.constFind(did);
    if (i != m_items.constEnd()) for (const QDateTime &t : i->arriving) if (t > clock() && t <= clock().addSecs(2 * ARRIVE_SECONDS)) return true;     /* a later time is one from before the clock was set back */
    return false;
}

bool CameraSettings::beginCompare(const QByteArray &did, const QString &property)
{
    Item *i = item(did);
    const Model *orig = i ? m_models.original(i->model) : nullptr;
    const Model *cur = i ? m_models.model(i->model) : nullptr;
    if (!i || !orig || !cur || !available() || reach(did) != Online || i->run.number || i->comparing || i->restore.number || settling(did)) return false;
    const Setting *target = orig->property(property);
    if (!target || target->readOnly || (target->name.startsWith("card_") && target->name != "card_recording")) return false;
    const QMap<QString, QJsonValue> snap = snapshot(did);
    if (!snap.contains(property) || !target->lists(snap[property])) return false;

    /* Store the initial raw value of every writable property that does not already have a before line. */
    QStringList added;
    bool ok = true;
    for (const Setting &s : orig->settings) {
        const QString id = s.id();
        if (s.readOnly || !snap.contains(id) || !s.lists(snap[id])) continue;
        if (i->attempts.contains(id) && !i->attempts[id].before.isUndefined()) continue;        /* keep any earlier before */
        Attempt a;
        a.before = a.tried = snap[id];
        a.sent = false;
        a.unsure = true;
        a.state = Trial::Unfinished;
        added << id;
        if (!note(did, id, a)) { ok = false; break; }
        i->attempts.insert(id, a);
    }
    if (!ok) {
        for (const QString &id : added) drop(did, *i, id);
        return false;
    }
    /* Stop any running auto-undo countdown on this camera while the user compares with Mi Home. */
    for (Attempt &a : i->attempts) { a.until = QDateTime(); a.watched = QDateTime(); }
    i->comparing = true;
    i->compareAdded = added.toSet();
    i->restore = RestoreRun();
    m_version++;
    return true;
}

/* Unless everything was set back, the user can have changed something that was not read yet. Then the old values stay on the disk
 * until the camera was asked again, at once and once more a little later. */
void CameraSettings::endCompare(const QByteArray &did, bool settled)
{
    Item *i = item(did);
    if (!i || !i->comparing) return;
    i->comparing = false;
    const QMap<QString, QJsonValue> snap = snapshot(did);
    for (const QString &id : i->compareAdded) {
        if (!i->attempts.contains(id)) continue;
        Attempt &a = i->attempts[id];
        if (!a.unsure || !snap.contains(id) || (i->restore.number && i->restore.values.contains(id))) continue;
        if (snap[id] != a.before) a.unsure = false;
        else if (settled) drop(did, *i, id);
    }
    i->compareAdded.clear();
    settings().sync();
    m_version++;
    if (!settled) { i->late = clock().addSecs(LATE_SECONDS); read(did); }
    next();
}

bool CameraSettings::restore(const QByteArray &did, const QMap<QString, QJsonValue> &values)
{
    Item *i = item(did);
    const Model *orig = i ? m_models.original(i->model) : nullptr;
    if (!i || !orig || !available() || reach(did) != Online || i->run.number || i->restore.number || values.isEmpty()) return false;
    for (QMap<QString, QJsonValue>::const_iterator v = values.constBegin(); v != values.constEnd(); ++v) {
        const Setting *s = orig->property(v.key());
        if (!s || s->readOnly || !s->lists(*v)) return false;
    }
    i->restore = RestoreRun();
    i->restore.number = ++m_number;
    i->restore.values = values;
    i->restore.step = RestoreRun::Send;
    i->restore.state = Restore::Running;
    m_version++;
    next();
    return true;
}

CameraSettings::Restore CameraSettings::restoreState(const QByteArray &did)
{
    Restore r;
    const Item *i = item(did);
    if (!i) return r;
    r.state = i->restore.state;
    r.problem = i->restore.problem;
    r.code = i->restore.code;
    return r;
}

void CameraSettings::noteUnlisted(const QByteArray &did, const QString &property, const QJsonValue &value)
{
    Item *i = item(did);
    if (!i || value.isUndefined()) return;
    i->unlisted.insert(property, value);
    m_version++;
}

QJsonValue CameraSettings::unlisted(const QByteArray &did, const QString &property) const
{
    return m_items.value(did).unlisted.value(property, QJsonValue::Undefined);
}

bool CameraSettings::sendRestore(const QByteArray &did, Item &i)
{
    if (!over(i.restore.due)) return false;
    if (i.restore.step != RestoreRun::Send) { readAll(did, 0, i.restore.number); return true; }
    const Model *orig = m_models.original(i.model);
    const Model *cur = m_models.model(i.model);
    QJsonArray params;
    m_values.clear();
    for (QMap<QString, QJsonValue>::const_iterator v = i.restore.values.constBegin(); v != i.restore.values.constEnd(); ++v) {
        const Setting *s = orig->property(v.key());
        const Setting *c = cur->property(v.key());
        if (!s || !c || s->readOnly || !s->lists(*v)) { i.restore.state = Restore::Failed; i.restore.number = 0; i.restore.problem = NotRead; m_version++; return false; }
        params << QJsonObject{ { "did", QString::fromLatin1(did) }, { "siid", s->siid }, { "piid", s->piid }, { "value", *v } };
        m_values.insert(c->name, QVariant());
    }
    i.restore.step = RestoreRun::Look;
    m_restore = i.restore.number;
    send(did, params, RestoreWrite);
    return true;
}

void CameraSettings::restoredLook(const QByteArray &did, Item &i, const QMap<QString, Result> &results, Problem problem, int code)
{
    QMap<QString, QJsonValue> now;
    for (QMap<QString, Result>::const_iterator x = results.constBegin(); x != results.constEnd(); ++x)
        if (!x->code) now.insert(m_model.find(x.key())->id(), x->value);
    bool allBack = !problem;
    for (QMap<QString, QJsonValue>::const_iterator v = i.restore.values.constBegin(); v != i.restore.values.constEnd(); ++v) {
        if (!now.contains(v.key()) || now[v.key()] != *v) allBack = false;
    }
    if (allBack) {
        for (const QString &id : i.restore.values.keys()) {
            if (i.attempts.contains(id) && i.attempts[id].unsure && i.attempts[id].before == i.restore.values[id]) {      /* also if the comparison is over by now */
                drop(did, i, id);
                i.compareAdded.remove(id);
            }
        }
        i.restore.state = Restore::Done;
        i.restore.number = 0;
        m_version++;
        return;
    }
    if (++i.restore.looks < LOOKS) { i.restore.due = clock().addSecs(CHECK_SECONDS[i.restore.looks]); return; }
    i.restore.state = Restore::Failed;
    i.restore.number = 0;
    if (!i.restore.problem) { i.restore.problem = problem ? problem : NotTaken; i.restore.code = problem ? code : 0; }
    m_version++;
}

/* Whether the line is on the disk is seen in the file itself: QSettings goes on without it if the file cannot be written. */
bool CameraSettings::note(const QByteArray &did, const QString &property, const Attempt &a)
{
    const QString line = QString("%1 %2 %3").arg(a.sent ? "sent" : "held", Setting::rawText(a.before), Setting::rawText(a.tried));
    settings().setValue(key(did, "before", property), line);
    settings().sync();
    QFile f(settings().fileName());
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray text = '\n' + f.readAll().replace("\r\n", "\n") + '\n';
    return text.contains('\n' + did + "\\before\\" + property.toLatin1() + '=' + line.toLatin1() + '\n');
}

void CameraSettings::drop(const QByteArray &did, Item &i, const QString &property)
{
    i.attempts.remove(property);
    settings().remove(key(did, "before", property));
    m_version++;
}

void CameraSettings::end(const QByteArray &did, Item &i, Trial::State state, Problem problem, int code)
{
    const QString property = i.run.property;
    const QJsonValue had = i.run.start.value(property, QJsonValue::Undefined);
    const bool written = i.run.step == Run::Look;
    Attempt &a = i.attempts[property];
    if (state == Trial::Failed && !i.run.now.isUndefined() && i.run.now == a.before) a.until = QDateTime();     /* there is nothing to go back from */
    i.run = Run();
    m_version++;
    a.state = state;
    a.problem = problem;
    a.code = code;
    if (state == Trial::Unfinished) { a.until = QDateTime(); if (!m_unfinished.contains(did)) m_unfinished << did; }
    else if (!a.back && written) a.watched = clock().addSecs(UNDO_SECONDS);
    if (a.sent || a.back || (!a.before.isUndefined() && had != a.before)) return;
    /* Nothing was sent, and the camera has the old value. Only the reason is left to be shown. */
    a.before = QJsonValue(QJsonValue::Undefined);
    a.until = a.watched = QDateTime();
    a.state = Trial::Failed;
    settings().remove(key(did, "before", property));
}

/* The next request of the trial, if it is time for it. */
bool CameraSettings::sendTry(const QByteArray &did, Item &i)
{
    if (!over(i.run.due)) return false;
    if (i.run.step != Run::Send) { readAll(did, i.run.number); return true; }
    const Setting &s = *m_models.original(i.model)->property(i.run.property);
    Attempt &a = i.attempts[i.run.property];
    const bool before = a.sent;
    if (s.readOnly || !s.lists(i.run.value)) { end(did, i, Trial::Failed, NotRead, 0); return false; }
    a.sent = true;                                              /* the camera may get it even if the app ends now */
    if (!i.run.back && !note(did, s.id(), a)) { a.sent = before; end(did, i, Trial::Failed, NotStored, 0); return false; }
    i.run.step = Run::Look;                                     /* there is no second time */
    if (!i.run.back) {
        const Setting &now = *m_models.model(i.model)->property(s.id());
        if (s.name == "power" || now.name == "power") a.until = clock().addSecs(UNDO_SECONDS);
    }
    m_values = QMap<QString, QVariant>{ { m_models.model(i.model)->property(s.id())->name, QVariant() } };
    m_run = i.run.number;
    send(did, QJsonArray{ QJsonObject{ { "did", QString::fromLatin1(did) }, { "siid", s.siid }, { "piid", s.piid }, { "value", i.run.value } } }, Try);
    return true;
}

static bool asleep(const QByteArray &did) { const QWidget *c = cell_find(did); return c && cell_state(c) == CellSleeping; }

/* All settings were read for the trial. */
void CameraSettings::looked(const QByteArray &did, Item &i, const QMap<QString, Result> &results, Problem problem, int code)
{
    Run &r = i.run;
    Attempt &a = i.attempts[r.property];
    QMap<QString, QJsonValue> now;
    for (QMap<QString, Result>::const_iterator x = results.constBegin(); x != results.constEnd(); ++x) if (!x->code) now.insert(m_model.find(x.key())->id(), x->value);
    const Setting &own = *m_model.property(r.property);
    const QJsonValue value = now.value(r.property, QJsonValue::Undefined);
    if (r.step == Run::First) {
        if (!own.lists(value)) { const Result x = results.value(own.name); end(did, i, Trial::Failed, NotRead, problem ? code : x.code); return; }
        r.start = now;
        for (const Setting &s : m_model.settings) if (i.wishes.contains(s.name) || i.checks.contains(s.name)) r.ours << s.id();
        if (a.before.isUndefined()) { a.before = value; a.sent = false; }       /* the one before the first trial stays */
        a.unsure = false;
        a.tried = r.value;
        a.slept = asleep(did);
        r.step = Run::Send;
        note(did, r.property, a);                               /* sendTry() looks whether that is possible */
        return;
    }
    if (!problem) {
        r.now = value;
        for (const Setting &s : m_model.settings) {
            const QString id = s.id();
            if (r.back || id == r.property || r.ours.contains(id) || i.wishes.contains(s.name) || !now.contains(id) || !r.start.contains(id) || now[id] == r.start[id]) continue;
            if (s.readOnly && s.type == Setting::Number) continue;      /* the space on the card changes all the time */
            if (!a.also.contains(id)) a.also << id;
            if (s.name == "card_recording" || s.origin == "card_recording") a.recording = true;
            if ((s.name == "power" || s.origin == "power") && !s.fromCamera(now[id]).toBool()) a.off = true;
        }
    }
    if (r.back && !r.now.isUndefined() && r.now == a.before) { const QString property = r.property; i.run = Run(); drop(did, i, property); return; }
    if (++r.looks < LOOKS) { r.due = clock().addSecs(CHECK_SECONDS[r.looks]); return; }
    const bool taken = !r.now.isUndefined() && r.now == r.value;
    if (taken) end(did, i, Trial::Done, NoProblem, 0);
    else end(did, i, Trial::Failed, r.problem ? r.problem : r.now.isUndefined() ? NoAnswer : NotTaken, r.code);
}

/* What happens to the camera while a trial is under way and for a while after it. */
void CameraSettings::watch(const QByteArray &did, Item &i, Reach r)
{
    const bool away = r == Offline || r == Gone;
    if (i.run.number && away) {
        const bool written = i.run.step == Run::Look;
        if (written && !i.run.back && r == Offline) i.attempts[i.run.property].off = true;
        end(did, i, written || i.run.back ? Trial::Unfinished : Trial::Failed, Unreachable, 0);
    }
    if (i.restore.number && away) {
        i.restore.state = Restore::Failed;
        i.restore.number = 0;
        i.restore.problem = Unreachable;
        i.restore.code = 0;
        m_version++;
    }
    for (const QString &property : i.attempts.keys()) {
        Attempt &a = i.attempts[property];
        const bool watched = a.watched.isValid() && !over(a.watched);
        if (away) {
            if (!a.until.isValid() && !watched) continue;
            a.off = a.off || r == Offline;                      /* and nothing can be written now */
            a.until = a.watched = QDateTime();
            a.state = Trial::Unfinished;
            if (!m_unfinished.contains(did)) m_unfinished << did;
            m_version++;
            continue;
        }
        const bool running = i.run.property == property;
        if ((watched || (running && i.run.step == Run::Look && !i.run.back)) && !a.slept && !a.off && asleep(did)) { a.off = true; m_version++; }
        if (a.off && !a.back && (watched || running) && !a.until.isValid()) { a.until = clock().addSecs(UNDO_SECONDS); m_version++; }
        if (!a.until.isValid() || !over(a.until) || i.run.number || r != Online) continue;
        /* Once. If that fails, it is up to the user. */
        begin(i, property, a.before, true);
    }
}
