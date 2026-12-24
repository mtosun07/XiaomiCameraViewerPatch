#include "frame.h"
#include "library.h"
#include <QAbstractButton>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QTimer>

static QPointer<QWidget> g_window;

/* One of them is visible: this one, or restore_btn_ in a maximized window. In full screen the whole title bar is hidden. */
static QAbstractButton *maxButton() { return g_window ? g_window->findChild<QAbstractButton *>("max_btn_") : nullptr; }

/* ---- the last place ---- */

/* Enough of the title bar can be reached with the mouse. A monitor may be gone since then. */
static bool reachable(const QRect &window)
{
    for (const QScreen *s : QGuiApplication::screens()) {
        const QRect title = QRect(window.topLeft(), QSize(window.width(), 40)) & s->availableGeometry();
        if (title.width() >= 100 && title.height() >= 20) return true;
    }
    return false;
}

class Place : public QObject {
public:
    explicit Place(QWidget *window) : QObject(window)
    {
        m_save.setSingleShot(true);
        m_save.setInterval(500);
        connect(&m_save, &QTimer::timeout, this, [this] { save(); });
        QTimer::singleShot(0, this, [this] { restore(); });     /* the app has placed it by then */
    }

protected:
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() == QEvent::Move || e->type() == QEvent::Resize) m_save.start();
        return false;
    }

private:
    void restore()
    {
        QWidget *window = static_cast<QWidget *>(parent());
        const QRect r = settings().value("window/place").toRect();
        QAbstractButton *max = maxButton();
        if (r.isValid() && reachable(r) && max && max->isVisible()) {
            window->setGeometry(r);
            if (settings().value("window/maximized").toBool()) max->click();        /* on the screen of its corner */
        }
        window->installEventFilter(this);
    }
    void save()
    {
        const QWidget *window = static_cast<QWidget *>(parent());
        const QAbstractButton *max = maxButton(), *restore = window->findChild<QAbstractButton *>("restore_btn_");
        if (!max || !restore || window->isMinimized() || max->isVisible() == restore->isVisible()) return;     /* minimized, closed or in full screen */
        settings().setValue("window/maximized", restore->isVisible());
        if (max->isVisible()) settings().setValue("window/place", window->geometry());     /* otherwise the one from before counts */
    }
    QTimer m_save;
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
