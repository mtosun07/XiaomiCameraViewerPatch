#include "frame.h"
#include "library.h"
#include <QAbstractButton>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QTimer>

static QPointer<QWidget> g_window;

/* One of them is visible: this one, or restore_btn_ in a maximized window. In full screen the whole title bar is hidden. */
static QAbstractButton *maxButton() { return g_window ? g_window->findChild<QAbstractButton *>("max_btn_") : nullptr; }

/* ---- the last place ---- */

static QVector<FrameScreen> currentScreens()
{
    QVector<FrameScreen> out;
    for (const QScreen *s : QGuiApplication::screens()) out << FrameScreen{ s->geometry(), s->availableGeometry() };
    return out;
}

/* Enough of the title bar can be reached with the mouse. A monitor may be gone since then. */
static bool reachableIn(const QRect &window, const QVector<FrameScreen> &screens)
{
    for (const FrameScreen &s : screens) {
        const QRect title = QRect(window.topLeft(), QSize(window.width(), 40)) & s.work;
        if (title.width() >= 100 && title.height() >= 20) return true;
    }
    return false;
}

static int screenIndex(const QPoint &p, const QVector<FrameScreen> &screens)
{
    for (int i = 0; i < screens.size(); i++) if (screens[i].bounds.contains(p)) return i;
    return -1;
}

/* When a maximized window is moved to another monitor, or maximized before the normal place was saved, the stored
 * rectangle must sit on the same monitor so the next start maximizes there instead of jumping back. */
QRect frame_maximized_place(const QRect &saved, const QRect &window, const QVector<FrameScreen> &screens)
{
    int cur = screenIndex(window.center(), screens);
    if (cur < 0) cur = screenIndex(window.topLeft(), screens);
    if (cur < 0) return saved;
    if (saved.isValid() && reachableIn(saved, screens) && screenIndex(saved.topLeft(), screens) == cur) return saved;
    const QRect &a = screens[cur].work;
    const QSize size = saved.isValid() ? saved.size().boundedTo(a.size()) : QSize(qMin(1280, a.width()), qMin(720, a.height()));
    return QRect(a.x() + (a.width() - size.width()) / 2, a.y() + (a.height() - size.height()) / 2, size.width(), size.height());
}

class Place : public QObject {
public:
    explicit Place(QWidget *window) : QObject(window)
    {
        m_save.setSingleShot(true);
        m_save.setInterval(500);
        connect(&m_save, &QTimer::timeout, this, [this] { save(); });
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
            if (m_save.isActive()) { m_save.stop(); save(); }
            settings().sync();
        });
        QTimer::singleShot(0, this, [this] { restore(); });     /* the app has placed it by then */
    }

protected:
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() == QEvent::Move || e->type() == QEvent::Resize || e->type() == QEvent::WindowStateChange) {
            noteNormal();
            m_save.start();
        } else if (e->type() == QEvent::Close) {
            m_save.stop();
            save();
            settings().sync();
        }
        return false;
    }

private:
    void noteNormal()
    {
        const QWidget *window = static_cast<QWidget *>(parent());
        const QAbstractButton *max = maxButton(), *restore = window->findChild<QAbstractButton *>("restore_btn_");
        if (!max || !restore || window->isMinimized() || !max->isVisible() || restore->isVisible()) return;
        const QRect g = window->geometry();
        const QVector<FrameScreen> screens = currentScreens();
        const int i = screenIndex(g.center(), screens);
        if (i >= 0 && g.width() >= screens[i].work.width() && g.height() >= screens[i].work.height()) return;
        m_normal = g;
    }
    void restore()
    {
        QWidget *window = static_cast<QWidget *>(parent());
        const QRect r = settings().value("window/place").toRect();
        QAbstractButton *max = maxButton();
        if (r.isValid() && reachableIn(r, currentScreens()) && max && max->isVisible()) {
            m_normal = r;
            window->setGeometry(r);
            if (settings().value("window/maximized").toBool()) max->click();        /* on the screen of its corner */
        } else noteNormal();
        window->installEventFilter(this);
    }
    void save()
    {
        const QWidget *window = static_cast<QWidget *>(parent());
        const QAbstractButton *max = maxButton(), *restore = window->findChild<QAbstractButton *>("restore_btn_");
        if (!max || !restore || window->isMinimized() || max->isVisible() == restore->isVisible()) return;     /* minimized, closed or in full screen */
        const bool maximized = restore->isVisible();
        settings().setValue("window/maximized", maximized);
        if (!maximized) {
            m_normal = window->geometry();
            settings().setValue("window/place", m_normal);
            return;
        }
        const QRect was = m_normal.isValid() ? m_normal : settings().value("window/place").toRect();
        const QRect r = frame_maximized_place(was, window->geometry(), currentScreens());
        if (r.isValid()) {
            m_normal = r;
            settings().setValue("window/place", r);
        }
    }
    QTimer m_save;
    QRect m_normal;
};

void frame_watch(QWidget *window)
{
    if (g_window == window) return;
    g_window = window;
    new Place(window);
}

/* ---- the edges ---- */

/* The app shows at every edge that the window can be resized there. But at the top the title bar takes the mouse and
 * moves the window, and at the bottom right it is the magnifier. The other edges are left to the app. */
static const int EDGE = 6;

bool frame_event(QObject *o, QEvent *e)
{
    static int edges;                                           /* Qt::Edge; 0: nothing is going on */
    static QRect start;
    static QPoint from;
    if (e->type() != QEvent::MouseButtonPress && e->type() != QEvent::MouseMove && e->type() != QEvent::MouseButtonRelease) return false;
    if (!g_window || !o->isWidgetType()) { if (!g_window) edges = 0; return false; }
    const QMouseEvent *m = static_cast<QMouseEvent *>(e);
    if (e->type() == QEvent::MouseButtonPress) {
        edges = 0;
        const QAbstractButton *max = maxButton();
        if (m->button() != Qt::LeftButton || static_cast<QWidget *>(o)->window() != g_window || !max || !max->isVisible()) return false;
        if (qobject_cast<QAbstractButton *>(o) && o->parent() == max->parent()) return false;       /* close, for example */
        const QPoint p = g_window->mapFromGlobal(m->globalPos());
        const bool left = p.x() < EDGE, right = p.x() >= g_window->width() - EDGE, top = p.y() < EDGE, bottom = p.y() >= g_window->height() - EDGE;
        if (!top && !(right && bottom)) return false;
        edges = (left ? Qt::LeftEdge : 0) | (right ? Qt::RightEdge : 0) | (top ? Qt::TopEdge : 0) | (bottom ? Qt::BottomEdge : 0);
        start = g_window->geometry();
        from = m->globalPos();
        return true;
    }
    if (!edges) return false;
    if (e->type() == QEvent::MouseButtonRelease || !(m->buttons() & Qt::LeftButton)) { edges = 0; return true; }
    const QPoint by = m->globalPos() - from;
    const QSize least = g_window->minimumSize().expandedTo(QSize(1, 1));
    QRect r = start;
    if (edges & Qt::LeftEdge) r.setLeft(qMin(start.left() + by.x(), start.right() + 1 - least.width()));
    if (edges & Qt::RightEdge) r.setRight(qMax(start.right() + by.x(), start.left() - 1 + least.width()));
    if (edges & Qt::TopEdge) r.setTop(qMin(start.top() + by.y(), start.bottom() + 1 - least.height()));
    if (edges & Qt::BottomEdge) r.setBottom(qMax(start.bottom() + by.y(), start.top() - 1 + least.height()));
    g_window->setGeometry(r);
    return true;
}
