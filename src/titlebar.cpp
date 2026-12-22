#include "titlebar.h"
#include <QAbstractButton>
#include <QApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>

/* The app maximizes on the screen that has the top left corner of the window, although most of the window can be on
 * another one. After a double click that restores the window, it also goes on as if the title was being dragged, so
 * the window follows the slightest move, until its corner is on the next screen. And it does not let a maximized
 * window be dragged. All that is done here with its own buttons, one of which is visible at a time. */
static QAbstractButton *button(const QObject *bar, const char *name) { return bar->findChild<QAbstractButton *>(QLatin1String(name), Qt::FindDirectChildrenOnly); }

/* The corner goes to the screen with the pointer, before the app looks at it. */
static void toScreen(QWidget *window, const QPoint &pointer)
{
    const QScreen *s = QGuiApplication::screenAt(pointer);
    if (!s || QGuiApplication::screenAt(window->pos()) == s) return;
    const QRect a = s->availableGeometry();
    window->move(qBound(a.x(), window->x(), qMax(a.x(), a.x() + a.width() - window->width())), qBound(a.y(), window->y(), qMax(a.y(), a.y() + a.height() - window->height())));
}

/* The window gets its former size below the pointer, and the app goes on with the dragging. */
static void dragOut(QWidget *bar, QAbstractButton *restore, const QPoint &from, const QPoint &pointer)
{
    QWidget *window = bar->parentWidget();
    const double part = double(from.x() - window->x()) / qMax(1, window->width());
    const int below = from.y() - window->y();
    restore->click();
    window->move(pointer.x() - int(part * window->width()), pointer.y() - below);
    QMouseEvent press(QEvent::MouseButtonPress, bar->mapFromGlobal(pointer), window->mapFromGlobal(pointer), pointer, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(bar, &press);
}

bool titlebar_event(QObject *o, QEvent *e)
{
    static QPointer<QObject> pressed;                           /* a maximized window's bar */
    static QPoint from;
    if (e->type() != QEvent::MouseButtonPress && e->type() != QEvent::MouseButtonDblClick && e->type() != QEvent::MouseMove && e->type() != QEvent::MouseButtonRelease) return false;
    if (!o->isWidgetType()) return false;
    const QMouseEvent *m = static_cast<QMouseEvent *>(e);
    if (e->type() == QEvent::MouseButtonRelease) {
        pressed.clear();
        QWidget *w = static_cast<QWidget *>(o);
        if (m->button() == Qt::LeftButton && o->objectName() == QLatin1String("max_btn_") && w->parentWidget() && w->parentWidget()->parentWidget() && w->rect().contains(m->pos())) toScreen(w->parentWidget()->parentWidget(), m->globalPos());
        return false;
    }
    if (e->type() == QEvent::MouseMove && o != pressed) return false;
    QWidget *bar = static_cast<QWidget *>(o);
    QAbstractButton *max = button(o, "max_btn_"), *restore = button(o, "restore_btn_");
    if (!max || !restore || !bar->parentWidget() || max->isVisible() == restore->isVisible()) return false;     /* another widget, or a window of a fixed size */
    if (e->type() == QEvent::MouseMove) {
        if (!(m->buttons() & Qt::LeftButton) || max->isVisible()) { pressed.clear(); return false; }
        if ((m->globalPos() - from).manhattanLength() < QApplication::startDragDistance()) return false;
        pressed.clear();
        dragOut(bar, restore, from, m->globalPos());
        return true;
    }
    if (m->button() != Qt::LeftButton) return false;
    pressed.clear();
    if (e->type() == QEvent::MouseButtonPress) {
        if (restore->isVisible()) { pressed = o; from = m->globalPos(); }
        return false;
    }
    if (max->isVisible()) toScreen(bar->parentWidget(), m->globalPos());
    (max->isVisible() ? max : restore)->click();
    return true;
}
