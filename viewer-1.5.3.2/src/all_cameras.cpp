#include "all_cameras.h"
#include "owned.h"
#include "icons.h"
#include "text.h"
#include "titlebar.h"
#include "view.h"
#include <QApplication>
#include <QBoxLayout>
#include <QEvent>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>

static const int AT_ONCE = 2;                                   /* cameras on their way; each one asks the cloud and shakes hands */
static const int OPEN_SECONDS = 90;                             /* the app itself tries several times */
static const int STOP_SECONDS = 75;                             /* the app waits up to 10 s for the cloud and 60 s for the camera before it looks at the request */
static const int WATCH_SECONDS = 90;                            /* the same, and the time until the video plays */
static const int WATCH_PRESSES = 6;
static const int RECORD_SECONDS = 60;                           /* for the first pictures of a camera that plays */
static const int RESUME_SECONDS = 20;                           /* the app waits up to 10 s for the cloud */
static const int NOTICE_MS = 8000;

/* Play and Stop Play change the state of the cell before click() returns. The app begins again by itself after an
 * error, without a stop in between: PlayFailed means that it has given up.
 * Stop Play is lost while the camera's thread waits for an answer of the cloud. The cell shows CellStopped then, but
 * the thread goes on, and the camera connects. That is so in the first two states, and perhaps at the beginning of
 * CellConnecting. So a camera is watched for a while after it was stopped. */
static bool onItsWay(int state) { return state == CellReading || state == CellAuthing || state == CellConnecting || state == CellWaiting; }

static bool asksCloud(int state) { return state == CellReading || state == CellAuthing; }

static bool isRecording(QWidget *cell)
{
    const QAbstractButton *off = cell->findChild<QAbstractButton *>("record_btn_off_");
    return off && !off->isHidden();                             /* also in a cell that is not on the page */
}

/* The button of the app only shows a message while this frame, "Buffering", is visible. isVisible() is what the app asks,
 * too: in a cell that is not on the page the frame is never hidden again, but the app records there all the same. */
static bool isBuffering(QWidget *cell)
{
    const QWidget *frame = cell->findChild<QWidget *>("status_info_frame");
    return frame && frame->isVisible();
}

AllCameras::AllCameras(Connector *connector, QObject *parent) : QObject(parent), m_connector(connector)
{
    m_timer.setInterval(500);
    m_hide.setInterval(NOTICE_MS);
    m_hide.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] { step(QDateTime::currentDateTime()); });
    connect(&m_hide, &QTimer::timeout, this, [this] { if (m_notice) m_notice->hide(); });
}

/* ---- connecting, recording and stopping ---- */

int AllCameras::recording(const QStringList &ids)
{
    int n = 0;
    for (const QString &id : ids) if (QWidget *cell = cell_find(id.toUtf8())) n += isRecording(cell);
    return n;
}

bool AllCameras::busy() const
{
    for (const Item &i : m_items) if (i.outcome == Pending) return true;
    return false;
}

/* What still runs for other cameras goes on, and all of it is counted together. The last wish for a camera is the one that counts,
 * unless the one before includes it: a recording needs the connection, and a stop ends the recording. */
void AllCameras::begin(const QStringList &ids, Wish wish, const QDateTime &now)
{
    m_wish = wish;
    if (!busy()) for (int i = m_items.size() - 1; i >= 0; i--) {
        if (m_items[i].watch.isValid()) m_items[i].outcome = Nothing;       /* not counted any more */
        else m_items.remove(i);
    }
    for (const QString &id : ids) {
        const QByteArray did = id.toUtf8();
        Item item{ did, wish, Pending, false, false, QDateTime(), QDateTime(), QDateTime(), 0 };
        for (int i = m_items.size() - 1; i >= 0; i--) if (m_items[i].did == did) {
            const Item &old = m_items[i];
            if (old.outcome == Pending && ((wish == Play && old.wish == Record) || (wish == End && old.wish == Stop))) item = old;
            else if (connects(item)) item.resumed = old.outcome == Pending && old.resumed;
            else item.watch = wish == Stop && old.outcome == Pending && old.resumed ? now.addSecs(WATCH_SECONDS) : old.watch;     /* it can still begin to play, or it was stopped before */
            m_items.remove(i);
        }
        m_items << item;
    }
    step(now);
}

void AllCameras::connectAll(const QStringList &ids, const QDateTime &now) { begin(ids, Play, now); }
void AllCameras::stopAll(const QStringList &ids, const QDateTime &now) { begin(ids, Stop, now); }
void AllCameras::recordAll(const QStringList &ids, const QDateTime &now) { begin(ids, Record, now); }
void AllCameras::endAll(const QStringList &ids, const QDateTime &now) { begin(ids, End, now); }

void AllCameras::stepStop(Item &i, const QDateTime &now)
{
    QWidget *cell = cell_find(i.did);
    const int state = cell ? cell_state(cell) : 0;
    const bool recording = cell && isRecording(cell);
    if (!recording && !onItsWay(state) && state != CellPlaying && state != CellStopping) {
        i.outcome = i.since.isValid() ? Stopped : Nothing;
        if (i.since.isValid()) {
            m_connector->stopped(i.did, now);
            i.watch = now.addSecs(WATCH_SECONDS);
        }
        return;
    }
    if (!i.since.isValid()) i.since = now;
    else if (i.since.secsTo(now) >= STOP_SECONDS) { i.outcome = NotStopped; i.watch = now.addSecs(WATCH_SECONDS); return; }
    m_connector->stopped(i.did, now);
    /* Stop Play is off during a recording. It is pressed the next time, so that the camera's thread closes the file first. */
    if (recording) {
        if (!i.pressed) { i.pressed = true; cell_button(cell, "record_btn_off_")->click(); }
    } else if (!asksCloud(state) && state != CellStopping) {
        if (QAbstractButton *stop = cell_button(cell, "stop_play_btn_")) stop->click();
    }
}

void AllCameras::stepEnd(Item &i)
{
    QWidget *cell = cell_find(i.did);
    if (!cell || !isRecording(cell)) { i.outcome = Nothing; return; }
    cell_button(cell, "record_btn_off_")->click();
    i.outcome = isRecording(cell) ? NotStopped : Ended;
}

void AllCameras::stepWatch(Item &i, const QDateTime &now)
{
    QWidget *cell = cell_find(i.did);
    /* The last one: the user wants it connected in the window with the recordings. */
    if (!cell || now >= i.watch || m_connector->state(i.did) == Connector::Opening) { i.watch = QDateTime(); return; }
    const int state = cell_state(cell);
    if (!onItsWay(state) && state != CellPlaying && state != CellStopping) return;
    m_connector->stopped(i.did, now);
    if (asksCloud(state) || state == CellStopping) return;
    if (i.again++ == WATCH_PRESSES) { i.outcome = NotStopped; i.watch = QDateTime(); return; }
    if (QAbstractButton *stop = cell_button(cell, "stop_play_btn_")) stop->click();
}

void AllCameras::touched(QWidget *w)
{
    while (w && !cell_id_of(w)) w = w->parentWidget();
    if (w) for (Item &i : m_items) if (i.did == cell_id(w).toUtf8()) i.watch = QDateTime();
}

/* The app counts its recordings in the handler of the button, and does not look whether the camera plays or records already. */
void AllCameras::stepRecord(Item &i, QWidget *cell, const QDateTime &now)
{
    if (isRecording(cell)) { i.outcome = Recording; return; }
    if (!i.plays.isValid()) i.plays = now;
    QAbstractButton *on = cell_button(cell, "record_btn_on_");
    if (on && on->isEnabled() && !isBuffering(cell)) {
        on->click();
        i.outcome = isRecording(cell) ? Recording : NotRecorded;
    } else if (i.plays.secsTo(now) >= RECORD_SECONDS) i.outcome = NotRecorded;
}

/* "Continue" sends the camera the command to turn on and waits for the answer in an event loop, so step() and begin() can run
 * before click() returns. That is why it is not pressed from there, and for one camera after the other. */
void AllCameras::resume(QAbstractButton *button)
{
    m_resuming = true;
    const QPointer<QAbstractButton> b = button;
    QMetaObject::invokeMethod(this, [this, b] { if (b) b->click(); m_resuming = false; }, Qt::QueuedConnection);
}

void AllCameras::stepPlay(const QDateTime &now)
{
    int opening = 0;
    QVector<int> ready;
    for (int n = 0; n < m_items.size(); n++) {
        Item &i = m_items[n];
        if (!connects(i) || i.outcome != Pending) continue;
        QWidget *cell = cell_find(i.did);
        if (!cell || !cell_button(cell, "play_btn_")) { i.outcome = NoAnswer; continue; }
        const int state = cell_state(cell);
        switch (state) {
        case CellPlaying:
            m_connector->started(i.did, now);
            if (i.wish == Record) stepRecord(i, cell, now); else i.outcome = Connected;
            continue;
        case CellOffline:     i.outcome = Offline; continue;
        case CellSleeping:    i.outcome = Asleep; continue;
        case CellPinWanted:   i.outcome = NeedsPin; continue;
        case CellUnattended:                                    /* it is stopped or plays after "Continue" */
            if (!i.resumed && cell_button(cell, "continue_btn")) ready << n;
            else if (!i.resumed || i.since.secsTo(now) >= RESUME_SECONDS) i.outcome = Paused;
            else opening++;
            continue;
        case CellUnsupported: i.outcome = Unsupported; continue;
        case CellStopped:
        case CellPlayFailed:
            if (i.pressed) i.outcome = NoAnswer; else ready << n;
            continue;
        }
        if (!i.since.isValid()) i.since = now;
        if (i.since.secsTo(now) >= OPEN_SECONDS) { i.outcome = NoAnswer; continue; }
        if (onItsWay(state)) { m_connector->started(i.did, now); opening++; }       /* perhaps opened for a download a moment ago */
    }
    for (int n : ready) {
        if (opening >= AT_ONCE) break;
        Item &i = m_items[n];
        QWidget *cell = cell_find(i.did);
        const bool paused = cell_state(cell) == CellUnattended;
        if (paused && m_resuming) continue;
        (paused ? i.resumed : i.pressed) = true;
        i.since = now;
        m_connector->started(i.did, now);
        opening++;
        if (paused) resume(cell_button(cell, "continue_btn"));
        else cell_button(cell, "play_btn_")->click();
    }
}

void AllCameras::step(const QDateTime &now)
{
    const bool was = busy();
    bool watching = false, news = false;
    for (Item &i : m_items) {
        const Outcome before = i.outcome;
        if (i.wish == Stop && i.outcome == Pending) stepStop(i, now);
        else if (i.wish == End && i.outcome == Pending) stepEnd(i);
        else if (i.watch.isValid()) stepWatch(i, now);
        watching |= i.watch.isValid();
        news |= i.outcome != before;
    }
    stepPlay(now);
    if (!busy() && !watching) m_timer.stop();
    else if (!m_timer.isActive()) m_timer.start();
    if (was || news) tell();                                    /* watching alone says nothing */
}

QString AllCameras::text() const
{
    int count[Nothing + 1] = {}, all[End + 1] = {}, pending[End + 1] = {};
    for (const Item &i : m_items) {
        if (i.outcome == Nothing) continue;
        count[i.outcome]++;
        all[i.wish]++;
        if (i.outcome == Pending) pending[i.wish]++;
    }
    const auto progress = [&](Wish w, const QString &s) { return s.arg(all[w] - pending[w]).arg(all[w]); };
    if (pending[Record]) return progress(Record, T("Starting to record: %1 of %2"));
    if (pending[Play]) return progress(Play, T("Connecting: %1 of %2"));
    if (pending[Stop]) return progress(Stop, T("Closing: %1 of %2"));
    QStringList l;
    const auto add = [&](Outcome o, const QString &s) { if (count[o]) l << s.arg(count[o]); };
    add(Connected, T("%1 connected"));
    add(Recording, T("%1 recording"));
    add(Stopped, T("%1 closed"));
    add(Ended, T("%1 no longer recording"));
    add(Offline, T("%1 offline"));
    add(Asleep, T("%1 asleep"));
    add(NeedsPin, T("%1 waiting for the PIN code"));
    add(Paused, T("%1 paused by the app"));
    add(Unsupported, T("%1 not supported by the app"));
    add(NoAnswer, T("%1 did not connect"));
    add(NotRecorded, T("%1 did not start to record"));
    add(NotStopped, T("%1 could not be stopped"));
    if (!l.isEmpty()) return l.join(", ");
    return m_wish == End ? T("No camera was recording") : T("No camera was connected");
}

/* ---- the button ---- */

void AllCameras::addButton(QWidget *views)
{
    QBoxLayout *line = views->parentWidget() ? qobject_cast<QBoxLayout *>(views->parentWidget()->layout()) : nullptr;
    if (m_button || !line || line->indexOf(views) < 0) return;
    m_button = new QToolButton(views->parentWidget());
    m_button->setObjectName("all_cameras_button");
    m_button->setStyleSheet("QToolButton{color:#ffffff;background:transparent;border:1px solid #00bc9c;border-radius:4px;padding:0 10px;font-size:12px}QToolButton:hover{background:#00bc9c}");
    m_button->setFixedHeight(26);
    m_button->setIconSize(QSize(16, 16));
    m_button->setIcon(picture_icon(CameraPicture, m_button->devicePixelRatioF()));
    m_button->setFocusPolicy(Qt::NoFocus);
    m_button->installEventFilter(this);
    connect(m_button.data(), &QToolButton::clicked, this, [this] { menu(); }, Qt::QueuedConnection);        /* not inside the event of a button that may be gone when the menu is closed */
    line->insertWidget(line->indexOf(views), m_button);
    m_count = new QLabel(views->parentWidget());
    m_count->setObjectName("recording_count");
    m_count->setTextFormat(Qt::PlainText);
    m_count->setStyleSheet("QLabel{color:#ff5252;background:transparent;font-size:12px}");
    m_count->hide();
    line->insertWidget(line->indexOf(m_button), m_count);
    QEvent e(QEvent::LanguageChange);
    eventFilter(m_button, &e);
}

bool AllCameras::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_button && e->type() == QEvent::LanguageChange) {
        titlebar_button(m_button, T("All cameras"), QChar(0x25BE));
        m_button->setToolTip(T("For the cameras of the selected room"));
        if (m_notice) m_notice->hide();
        showRecording();
    }
    return false;
}

void AllCameras::showRecording()
{
    if (!m_count) return;
    int n = 0;
    for (QWidget *w : QApplication::allWidgets()) n += cell_id_of(w) && isRecording(w);
    if (n) {
        m_count->setText(QString(QChar(0x25CF)) + ' ' + QString::number(n));
        m_count->setToolTip(T("Cameras that are recording, in all rooms: %1").arg(n));
    }
    m_count->setVisible(n);
}

void AllCameras::menu()
{
    if (!m_button || QApplication::activePopupWidget()) return;        /* gone meanwhile, or clicked twice */
    const QStringList ids = view_room();
    const Owned<QMenu> m(new QMenu(m_button->window()));
    m->setObjectName("all_cameras_menu");
    m->setStyleSheet(MENU_STYLE);
    const QAction *play = m->addAction(T("Open all cameras")), *stop = m->addAction(T("Close all cameras"));
    const QAction *record = m->addAction(T("Record all")), *end = m->addAction(T("Stop recording"));
    for (QAction *a : m->actions()) a->setEnabled(!ids.isEmpty());
    const QAction *set = nullptr;
    if (openSettings) { m->addSeparator(); set = m->addAction(T("Camera settings")); }      /* of all cameras, whatever room is selected */
    const QAction *chosen = m->exec(m_button->mapToGlobal(QPoint(0, m_button->height())));
    if (!m || !chosen) return;
    if (chosen == play) connectAll(ids, QDateTime::currentDateTime());
    else if (chosen == stop) askStop(ids);
    else if (chosen == record) recordAll(ids, QDateTime::currentDateTime());
    else if (chosen == end) endAll(ids, QDateTime::currentDateTime());
    else if (chosen == set) openSettings();
}

void AllCameras::askStop(const QStringList &ids)
{
    if (const int n = recording(ids)) {
        const Owned<QMessageBox> ask(new QMessageBox(QMessageBox::Question, T("Close all cameras"), T("Cameras that are recording: %1. Their recordings end when all cameras are closed.").arg(n), QMessageBox::NoButton, m_button->window()));
        ask->setObjectName("ask_stop");
        ask->setStyleSheet("QMessageBox{background:#ffffff}QLabel{color:#323232;background:transparent}");
        const QPushButton *yes = ask->addButton(T("Close all cameras"), QMessageBox::AcceptRole);
        ask->setDefaultButton(ask->addButton(T("Cancel"), QMessageBox::RejectRole));
        ask->exec();
        if (!ask || ask->clickedButton() != yes) return;
    }
    stopAll(ids, QDateTime::currentDateTime());
}

/* Below the button. A window of its own, because the video may be drawn over any other. */
bool AllCameras::show(const QString &text)
{
    if (!m_button || !m_button->isVisible() || m_button->window()->isMinimized()) { if (m_notice) m_notice->hide(); return false; }
    if (!m_notice) {
        m_notice = new QLabel(m_button->window(), Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        m_notice->setObjectName("all_cameras_notice");
        m_notice->setAttribute(Qt::WA_ShowWithoutActivating);
        m_notice->setTextFormat(Qt::PlainText);
        m_notice->setStyleSheet("QLabel{color:#ffffff;background:#323232;border:1px solid #00bc9c;padding:8px 12px;font-size:12px}");
    }
    const QWidget *window = m_button->window();
    m_notice->setText(text);
    m_notice->setWordWrap(false);
    QSize size = m_notice->sizeHint();
    if (size.width() > window->width()) {
        m_notice->setWordWrap(true);
        size = QSize(window->width(), m_notice->heightForWidth(window->width()));
    }
    m_notice->resize(size);
    const QPoint below = m_button->mapToGlobal(QPoint(0, m_button->height() + 6));
    m_notice->move(qMax(window->mapToGlobal(QPoint(0, 0)).x(), qMin(below.x(), window->mapToGlobal(QPoint(window->width(), 0)).x() - m_notice->width())), below.y());
    titlebar_notice(m_notice);
    return true;
}

void AllCameras::tell()
{
    show(text());
    if (busy()) m_hide.stop(); else m_hide.start();
}

bool AllCameras::say(const QString &text)
{
    if (busy() || m_hide.isActive() || !show(text)) return false;       /* what came of the last command is read first */
    m_hide.start();
    return true;
}
