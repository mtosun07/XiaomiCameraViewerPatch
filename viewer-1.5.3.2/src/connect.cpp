#include "connect.h"
#include <QApplication>
#include <QHideEvent>
#include <QShowEvent>

static const int OPEN_SECONDS = 90;                             /* the app itself tries several times */
static const int LIST_SECONDS = 180;                            /* the same once its video is there: the app asks for the list about every 90 seconds */
static const int LATE_SECONDS = 90;                             /* a camera that was given up can still connect: Stop Play is lost while the app waits for the cloud */
static const int CHECK_SECONDS = 25;                            /* when nothing is downloaded: enough for autoStep() to look at the list */
static const int LINGER_SECONDS = 60;                           /* time for a new list, and for a next download */
static const int RETRY_SECONDS = 10 * 60;                       /* between two automatic openings of a camera */
static const int QUEUE_SECONDS = 5 * 60;                        /* the same while clips of it wait, and it did connect last time */
static const int TOUCH_SECONDS = 10;                            /* a connection that ends this soon after a click was stopped by the user */
static const int RENEW_SECONDS = 30 * 60;                       /* between two new connections, because the video stops for a moment */
static const int OFFLINE_SECONDS = 2 * 60;                      /* the same for one that was offline or asleep */

/* ---- the camera cells of the app ---- */

/* Every camera of the account has a cell, a QLabel of the class MiCameraWidget, even when
 * another room is shown. At +24h is its content, whose state is at +2Ch, and at +28h the
 * camera: model +28h, ID +2Ch, name +38h (QString). */
template <class T> static const T &at(const void *p, int offset) { return *reinterpret_cast<const T *>(static_cast<const char *>(p) + offset); }
static const void *camera(const QWidget *cell) { return at<const void *>(cell, 0x28); }
static bool isCell(const QObject *o) { return o->inherits("MiCameraWidget"); }

bool cell_id_of(const QWidget *w) { return isCell(w) && camera(w); }
QString cell_id(const QWidget *cell) { return at<QString>(camera(cell), 0x2C); }
QString cell_model(const QWidget *cell) { return at<QString>(camera(cell), 0x28); }

QWidget *cell_find(const QByteArray &did)
{
    for (QWidget *w : QApplication::allWidgets())
        if (isCell(w) && camera(w) && at<QString>(camera(w), 0x2C).toUtf8() == did) return w;
    return nullptr;
}

int cell_state(const QWidget *cell)
{
    const void *content = at<const void *>(cell, 0x24);
    return content ? at<int>(content, 0x2C) : 0;
}

static QVector<dl_camera> knownCameras()
{
    QVector<dl_camera> v;
    for (QWidget *w : QApplication::allWidgets()) {
        if (!isCell(w) || !camera(w)) continue;
        dl_camera c = {};
        qstrncpy(c.did, at<QString>(camera(w), 0x2C).toUtf8(), sizeof c.did);
        qstrncpy(c.model, at<QString>(camera(w), 0x28).toUtf8(), sizeof c.model);
        const QString name = at<QString>(camera(w), 0x38).left(DL_NAME_LEN - 1);
        c.name[name.toWCharArray(c.name)] = 0;
        if (c.did[0]) v << c;
    }
    return v;
}

/* The app fills a cell when it is shown for the first time. */
QAbstractButton *cell_button(QWidget *cell, const char *name)
{
    QAbstractButton *b = cell->findChild<QAbstractButton *>(name);
    if (b) return b;
    QShowEvent show;
    QCoreApplication::sendEvent(cell, &show);
    if (!cell->isVisible()) { QHideEvent hide; QCoreApplication::sendEvent(cell, &hide); }
    return cell->findChild<QAbstractButton *>(name);
}

/* ---- opening and closing ---- */

bool Connector::fail(Item &i, Reason r)
{
    i.state = Failed;
    i.reason = i.failed = r;
    i.ours = i.renewing = false;
    m_version++;
    return false;
}

bool Connector::open(const QByteArray &did, const QDateTime &now, bool stay)
{
    Item &i = m_items[did];
    i.left = false;
    if (stay) i.ours = false;
    if (i.state == Opening) return true;
    i.tried = i.since = now;
    i.ours = !stay;
    return press(did, now);
}

bool Connector::checkNow(const QByteArray &did, const QDateTime &now)
{
    return open(did, now, m_items.value(did).owed);
}

bool Connector::isBusy(const QByteArray &did) const
{
    if (!dl_paused()) for (const dl_job &j : m_library->jobs()) if (did == j.did && (j.state == DL_QUEUED || j.state == DL_ACTIVE)) return true;
    const dl_job &p = m_library->previewJob();
    return p.id && did == p.did && (p.state == DL_QUEUED || p.state == DL_ACTIVE);
}

int Connector::pauseSeconds(const Item &i, bool waiting)
{
    return i.reason == Offline || i.reason == Asleep ? OFFLINE_SECONDS
           : i.owed || (waiting && i.state == Idle) ? QUEUE_SECONDS : RETRY_SECONDS;
}

QDateTime Connector::nextCheck(const QByteArray &did, const QDateTime &now) const
{
    const QWidget *cell = cell_find(did);
    if (!cell) return QDateTime();
    const int shown = cell_state(cell);
    if (shown == CellPlaying || shown == CellAuthing || shown == CellConnecting || shown == CellWaiting) return QDateTime();
    const Item i = m_items.value(did);
    if (i.state == Opening) return QDateTime();
    for (const dl_camera &c : m_library->cameras())
        if (did == c.did && c.connected && !(i.renewing && c.stuck)) return QDateTime();
    const bool waiting = isBusy(did) && !i.left;
    if (!waiting && !i.owed && !m_library->autoDue(did, now)) return QDateTime();
    if (!i.tried.isValid()) return now;
    const QDateTime when = i.tried.addSecs(pauseSeconds(i, waiting));
    return when > now ? when : now;
}

/* Presses Play, or waits for the moment when that is possible: step() calls it again until then. */
bool Connector::press(const QByteArray &did, const QDateTime &now)
{
    Item &i = m_items[did];
    QWidget *cell = cell_find(did);
    QAbstractButton *play = cell ? cell_button(cell, "play_btn_") : nullptr;
    if (!play) return fail(i, NoAnswer);
    switch (cell_state(cell)) {
    case CellOffline:  return fail(i, Offline);
    case CellSleeping: return fail(i, Asleep);
    case CellPinWanted: return fail(i, NeedsPin);
    case CellStopped:
    case CellPlayFailed: i.pressed = true; i.since = now; break;
    case 0:
    case CellReading:
    case CellStopping: i.pressed = false; play = nullptr; break;    /* the app does not take a Play now */
    default:           i.pressed = true; i.ours = false; play = nullptr;    /* already on its way, by the user */
    }
    if (i.state != Opening) m_version++;
    i.state = Opening;
    i.reason = NoReason;
    if (play) play->click();
    return true;
}

QHash<QByteArray, Connector::Reason> Connector::blocked() const
{
    QHash<QByteArray, Reason> h;
    for (auto i = m_items.cbegin(); i != m_items.cend(); ++i) {
        if (i->failed != NeedsPin && i->failed != NoAnswer) continue;
        const QWidget *cell = cell_find(i.key());
        if (!cell) continue;                                    /* the user has logged out, for example */
        const int state = cell_state(cell);
        if (state != CellOffline && state != CellSleeping) h.insert(i.key(), i->failed);     /* the app can notice that later */
    }
    return h;
}

void Connector::close(const QByteArray &did)
{
    QWidget *cell = cell_find(did);
    QAbstractButton *stop = cell ? cell->findChild<QAbstractButton *>("stop_play_btn_") : nullptr;
    if (stop) stop->click();
}

/* The camera did not answer a request for a recording. The answer can still come, and would be taken for that of the next one, but
 * not after the connection has ended. So the camera is stopped, and played again by step(). */
void Connector::renew(const QByteArray &did, const QWidget *cell, const QDateTime &now)
{
    Item &i = m_items[did];
    const auto lately = [&now](const QDateTime &t) { return t.isValid() && t.secsTo(now) <= TOUCH_SECONDS; };
    if (i.renewed.isValid() && i.renewed.secsTo(now) < RENEW_SECONDS) return;
    if (!cell || cell_state(cell) != CellPlaying || lately(i.touched) || lately(i.tried)) return;      /* the user is doing something with it */
    const QAbstractButton *end = cell->findChild<QAbstractButton *>("record_btn_off_"), *stop = cell->findChild<QAbstractButton *>("stop_play_btn_");
    if ((end && !end->isHidden()) || !stop || !stop->isEnabled()) return;       /* it records: that comes first */
    i.renewed = i.since = i.tried = now;
    i.renewing = true;
    i.owed = !i.ours;
    i.pressed = false;
    i.state = Opening;
    i.reason = NoReason;
    m_version++;
    close(did);
}

void Connector::started(const QByteArray &did, const QDateTime &now)
{
    Item &i = m_items[did];
    i.ours = i.left = i.owed = false;
    i.tried = now;
    if (i.state == Failed) { i.state = Idle; i.reason = NoReason; m_version++; }
}

void Connector::stopped(const QByteArray &did, const QDateTime &now)
{
    Item &i = m_items[did];
    i.ours = i.renewing = i.owed = false;
    i.left = true;
    i.touched = i.tried = now;                                  /* the connection ends a little later, see step() */
    if (i.state == Opening) { i.state = Idle; i.reason = NoReason; }
    m_version++;
}

void Connector::touched(QWidget *w, const QDateTime &now)
{
    while (w && !isCell(w)) w = w->parentWidget();
    if (!w || !camera(w)) return;
    Item &i = m_items[at<QString>(camera(w), 0x2C).toUtf8()];
    i.ours = i.owed = false;
    i.touched = now;
    if (i.state == Opening) i.left = true;                      /* unless it does connect */
}

void Connector::step(const QDateTime &now)
{
    m_library->setKnown(knownCameras());
    m_library->resumeQueue();
    m_library->refreshJobs();
    QSet<QByteArray> busy;                                      /* nothing is while the disk is full */
    if (!dl_paused()) for (const dl_job &j : m_library->jobs()) if (j.state == DL_QUEUED || j.state == DL_ACTIVE) busy << j.did;
    const dl_job &p = m_library->previewJob();
    if (p.id && (p.state == DL_QUEUED || p.state == DL_ACTIVE)) busy << p.did;

    for (const dl_camera &c : m_library->cameras()) {
        const QByteArray did = c.did;
        Item &seen = m_items[did];
        const bool there = c.connected && !(seen.renewing && c.stuck);      /* not the connection that is being ended */
        if (there) { seen.on = true; seen.left = seen.renewing = seen.owed = false; seen.failed = NoReason; }
        else if (seen.on) {
            seen.on = false;
            if (seen.touched.isValid() && seen.touched.secsTo(now) <= TOUCH_SECONDS) { seen.left = true; seen.tried = now; m_version++; }
        }
        const QWidget *cell = cell_find(did);
        const int shown = cell ? cell_state(cell) : 0;
        if (seen.cell != shown) { seen.cell = shown; m_version++; }     /* the window shows it */
        const Item last = seen;
        const bool waiting = busy.contains(did) && !last.left;
        if (!there && (waiting || last.owed || m_library->autoDue(did, now))) {
            const int pause = pauseSeconds(last, waiting);
            if (!last.tried.isValid() || last.tried.secsTo(now) >= pause) open(did, now, last.owed);
        }
        if (!there && last.state == Opening && !last.pressed) press(did, now);
        Item &i = m_items[did];
        if (there && i.state != Idle) { i.state = Idle; i.reason = NoReason; i.since = now; i.worked = busy.contains(did); m_version++; }
        else if (i.state == Opening && i.since.secsTo(now) >= (shown == CellPlaying ? LIST_SECONDS : OPEN_SECONDS)) {
            const bool ours = i.ours && i.pressed;
            fail(i, NoAnswer);
            if (ours) { close(did); i.ours = true; }
        } else if (i.state == Failed && i.ours) {
            QWidget *cell = cell_find(did);
            const int state = cell ? cell_state(cell) : 0;
            if (i.since.secsTo(now) >= OPEN_SECONDS + LATE_SECONDS) i.ours = false;
            else if (state == CellConnecting || state == CellWaiting || state == CellPlaying) close(did);
        } else if (i.state == Idle && i.ours) {
            if (!there) i.ours = false;                         /* stopped by the user or by the app */
            else if (busy.contains(did)) { i.since = now; i.worked = true; }
            else if (i.since.secsTo(now) >= (i.worked ? LINGER_SECONDS : CHECK_SECONDS)) { i.ours = false; i.tried = now; m_version++; close(did); }
        }
        if (there && c.stuck && busy.contains(did)) renew(did, cell, now);
    }
}
