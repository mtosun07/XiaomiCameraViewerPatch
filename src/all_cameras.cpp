#include "all_cameras.h"
#include "text.h"
#include "view.h"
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

AllCameras::AllCameras(Connector *connector, QObject *parent) : QObject(parent), m_connector(connector)
{
    m_timer.setInterval(500);
    m_hide.setInterval(NOTICE_MS);
    m_hide.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] { step(QDateTime::currentDateTime()); });
    connect(&m_hide, &QTimer::timeout, this, [this] { if (m_notice) m_notice->hide(); });
}

/* ---- connecting and stopping ---- */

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

/* What still runs for other cameras goes on, and all of it is counted together. The last wish for a camera is the one that counts. */
void AllCameras::begin(const QStringList &ids, bool play, const QDateTime &now)
{
    if (!busy()) for (int i = m_items.size() - 1; i >= 0; i--) {
        if (m_items[i].watch.isValid()) m_items[i].outcome = Nothing;       /* not counted any more */
        else m_items.remove(i);
    }
    for (const QString &id : ids) {
        const QByteArray did = id.toUtf8();
        Item item{ did, play, Pending, false, QDateTime(), QDateTime(), 0 };
        for (int i = m_items.size() - 1; i >= 0; i--) if (m_items[i].did == did) {
            if (!play) item.watch = m_items[i].watch;           /* stopped a second time */
            m_items.remove(i);
        }
        m_items << item;
    }
    step(now);
}

void AllCameras::connectAll(const QStringList &ids, const QDateTime &now) { begin(ids, true, now); }
void AllCameras::stopAll(const QStringList &ids, const QDateTime &now) { begin(ids, false, now); }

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

void AllCameras::stepPlay(const QDateTime &now)
{
    int opening = 0;
    QVector<int> ready;
    for (int n = 0; n < m_items.size(); n++) {
        Item &i = m_items[n];
        if (!i.play || i.outcome != Pending) continue;
        QWidget *cell = cell_find(i.did);
        if (!cell || !cell_button(cell, "play_btn_")) { i.outcome = NoAnswer; continue; }
        const int state = cell_state(cell);
        switch (state) {
        case CellPlaying:     m_connector->started(i.did, now); i.outcome = Connected; continue;
        case CellOffline:     i.outcome = Offline; continue;
        case CellSleeping:    i.outcome = Asleep; continue;
        case CellPinWanted:   i.outcome = NeedsPin; continue;
        case CellUnattended:  i.outcome = Paused; continue;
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
        i.pressed = true;
        i.since = now;
        m_connector->started(i.did, now);
        opening++;
        cell_button(cell_find(i.did), "play_btn_")->click();
    }
}

void AllCameras::step(const QDateTime &now)
{
    const bool was = busy();
    bool watching = false, news = false;
    for (Item &i : m_items) {
        const Outcome before = i.outcome;
        if (!i.play && i.outcome == Pending) stepStop(i, now);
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
    int count[Nothing + 1] = {}, play = 0, stop = 0, playing = 0, stopping = 0;
    for (const Item &i : m_items) {
        if (i.outcome == Nothing) continue;
        count[i.outcome]++;
        (i.play ? play : stop)++;
        if (i.outcome == Pending) (i.play ? playing : stopping)++;
    }
    if (playing) return T("Connecting: %1 of %2").arg(play - playing).arg(play);
    if (stopping) return T("Stopping: %1 of %2").arg(stop - stopping).arg(stop);
    QStringList l;
    const auto add = [&](Outcome o, const QString &s) { if (count[o]) l << s.arg(count[o]); };
    add(Connected, T("%1 connected"));
    add(Stopped, T("%1 stopped"));
    add(Offline, T("%1 offline"));
    add(Asleep, T("%1 asleep"));
    add(NeedsPin, T("%1 waiting for the PIN code"));
    add(Paused, T("%1 paused by the app"));
    add(Unsupported, T("%1 not supported by the app"));
    add(NoAnswer, T("%1 did not connect"));
    add(NotStopped, T("%1 could not be stopped"));
    return l.isEmpty() ? T("No camera was connected") : l.join(", ");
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
    m_button->setFocusPolicy(Qt::NoFocus);
    m_button->installEventFilter(this);
    connect(m_button.data(), &QToolButton::clicked, this, [this] { menu(); });
    line->insertWidget(line->indexOf(views), m_button);
    QEvent e(QEvent::LanguageChange);
    eventFilter(m_button, &e);
}

bool AllCameras::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_button && e->type() == QEvent::LanguageChange) {
        m_button->setText(T("All cameras") + ' ' + QChar(0x25BE));
        m_button->setToolTip(T("For the cameras of the selected room"));
        if (m_notice) m_notice->hide();
    }
    return false;
}

void AllCameras::menu()
{
    const QStringList ids = view_room();
    QMenu m(m_button->window());
    m.setObjectName("all_cameras_menu");
    m.setStyleSheet(MENU_STYLE);
    QAction *play = m.addAction(T("Connect all")), *stop = m.addAction(T("Stop all"));
    play->setEnabled(!ids.isEmpty());
    stop->setEnabled(!ids.isEmpty());
    const QAction *chosen = m.exec(m_button->mapToGlobal(QPoint(0, m_button->height())));
    if (chosen == play) connectAll(ids, QDateTime::currentDateTime());
    else if (chosen == stop) askStop(ids);
}

void AllCameras::askStop(const QStringList &ids)
{
    if (const int n = recording(ids)) {
        QMessageBox ask(QMessageBox::Question, T("Stop all"), T("Cameras that are recording: %1. Their recordings end when all are stopped.").arg(n), QMessageBox::NoButton, m_button->window());
        ask.setObjectName("ask_stop");
        ask.setStyleSheet("QMessageBox{background:#ffffff}QLabel{color:#323232;background:transparent}");
        const QPushButton *yes = ask.addButton(T("Stop all"), QMessageBox::AcceptRole);
        ask.setDefaultButton(ask.addButton(T("Cancel"), QMessageBox::RejectRole));
        ask.exec();
        if (ask.clickedButton() != yes) return;
    }
    stopAll(ids, QDateTime::currentDateTime());
}

/* Below the button. A window of its own, because the video may be drawn over any other. */
void AllCameras::tell()
{
    if (!m_button || !m_button->isVisible() || m_button->window()->isMinimized()) { if (m_notice) m_notice->hide(); return; }
    if (!m_notice) {
        m_notice = new QLabel(m_button->window(), Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        m_notice->setObjectName("all_cameras_notice");
        m_notice->setAttribute(Qt::WA_ShowWithoutActivating);
        m_notice->setTextFormat(Qt::PlainText);
        m_notice->setStyleSheet("QLabel{color:#ffffff;background:#323232;border:1px solid #00bc9c;padding:8px 12px;font-size:12px}");
    }
    const QWidget *window = m_button->window();
    m_notice->setText(text());
    m_notice->setWordWrap(false);
    QSize size = m_notice->sizeHint();
    if (size.width() > window->width()) {
        m_notice->setWordWrap(true);
        size = QSize(window->width(), m_notice->heightForWidth(window->width()));
    }
    m_notice->resize(size);
    const QPoint below = m_button->mapToGlobal(QPoint(0, m_button->height() + 6));
    m_notice->move(qMax(window->mapToGlobal(QPoint(0, 0)).x(), qMin(below.x(), window->mapToGlobal(QPoint(window->width(), 0)).x() - m_notice->width())), below.y());
    m_notice->show();
    if (busy()) m_hide.stop(); else m_hide.start();
}
