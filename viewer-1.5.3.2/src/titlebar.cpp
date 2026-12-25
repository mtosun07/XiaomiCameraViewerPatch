#include "titlebar.h"
#include <QAbstractButton>
#include <QApplication>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QToolButton>
#include <windows.h>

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

/* The app chooses the frame with this function of its own library, in the constructor of the main window. */
void titlebar_resize_live(QWidget *window)
{
    typedef void (__thiscall *Set)(QObject *, bool);
    const HMODULE library = GetModuleHandleW(L"IMIWidgets.dll");
    const Set set = library ? reinterpret_cast<Set>(GetProcAddress(library, "?setRubberBandOnResize@FramelessHelper@@QAEX_N@Z")) : nullptr;
    if (set) for (QObject *o : window->children()) if (o->inherits("FramelessHelper")) set(o, false);
}

/* The app gives the name of the account a fixed width, so in a narrow window the buttons would be drawn over it.
 * If the update button is there and there is still not enough room after hiding the name, it shrinks to its arrow. */
class NameFit : public QObject {
public:
    NameFit(QWidget *area, QLabel *name) : QObject(area), m_area(area), m_name(name), m_width(name ? name->minimumWidth() : 0) { area->installEventFilter(this); fit(); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (o == m_area && (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest)) fit();
        return false;
    }

private:
    void fit()
    {
        if (!m_area || !m_area->layout()) return;
        QToolButton *update = m_area->findChild<QToolButton *>("update_button", Qt::FindDirectChildrenOnly);
        const QString whole = update ? update->property("full_text").toString() : QString();
        /* As if the button had its whole text: changing that to find it out would ask for the next arrangement, without an end. */
        const int more = whole.isEmpty() ? 0 : textWidth(update, whole) - textWidth(update, update->text());
        const int room = m_area->width() - (m_area->layout()->minimumSize().width() - (m_name ? m_name->minimumWidth() : 0) + more);
        const int width = room < 24 ? 0 : qMin(room, m_width);  /* less than that shows no letter */
        if (m_name && width != m_name->minimumWidth()) {
            m_name->setFixedWidth(width);
            const QString full = m_name->toolTip();             /* the app has the whole name there */
            if (!full.isEmpty()) m_name->setText(m_name->fontMetrics().elidedText(full, Qt::ElideRight, width));
        }
        if (!whole.isEmpty()) update->setText(room < 0 ? update->property("short_text").toString() : whole);
    }
    static int textWidth(const QWidget *w, const QString &text) { return w->fontMetrics().size(Qt::TextShowMnemonic, text).width(); }
    QPointer<QWidget> m_area;
    QPointer<QLabel> m_name;
    int m_width;
};

void titlebar_fit(QWidget *views)
{
    QWidget *area = views ? views->parentWidget() : nullptr;
    if (!area || !area->layout() || area->property("_titlebar_fit").toBool()) return;
    QLabel *name = area->findChild<QLabel *>("user_name_", Qt::FindDirectChildrenOnly);
    if (name && area->layout()->indexOf(name) < 0) name = nullptr;
    area->setProperty("_titlebar_fit", true);
    new NameFit(area, name);
}

/* When the pointer enters the picture of the account, the app opens its menu, and when it leaves, the app brings its
 * window to the front. While another window is in use, that one would be gone behind the main window only because the
 * pointer came along there. So the picture does not notice it then, until it is clicked. */
static bool passing(QObject *o, QEvent *e)
{
    static QPointer<QObject> passed;
    static bool clicked;
    if (!o->inherits("MLabel")) return false;                   /* no other one of the app reacts to the pointer */
    const bool was = passed == o;
    if (e->type() == QEvent::Enter && !clicked) {
        passed = static_cast<QWidget *>(o)->window()->isActiveWindow() ? nullptr : o;
        return passed;
    }
    if (e->type() != QEvent::Leave && e->type() != QEvent::MouseButtonPress) return false;
    passed.clear();
    if (!was || e->type() == QEvent::Leave) return was;
    const QMouseEvent *m = static_cast<QMouseEvent *>(e);
    QEnterEvent enter(m->localPos(), m->windowPos(), m->screenPos());
    clicked = true;
    QCoreApplication::sendEvent(o, &enter);
    clicked = false;
    return false;
}

bool titlebar_event(QObject *o, QEvent *e)
{
    static QPointer<QObject> pressed;                           /* a maximized window's bar */
    static QPoint from;
    if ((e->type() == QEvent::Enter || e->type() == QEvent::Leave || e->type() == QEvent::MouseButtonPress) && passing(o, e)) return true;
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
