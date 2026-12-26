/* The title bar that the app draws itself: a double click and dragging, as in other windows, and the picture of the account. */
#ifndef TITLEBAR_H
#define TITLEBAR_H
#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <QToolButton>
#include <QVariant>
#include <QWidget>

bool titlebar_event(QObject *o, QEvent *e);     /* every event of the app; true: the app does not get it */
void titlebar_resize_live(QWidget *window);      /* the window follows the mouse while it is resized, not only a frame */
void titlebar_notice(QWidget *notice);          /* shows a window that belongs to the main window, which stays behind the one that is in use */
void titlebar_fit(QWidget *views);              /* the account name makes room for the buttons beside that one of the app */

/* The text of one of these buttons, which has a picture. In a narrow window only the picture and brief are left. */
inline void titlebar_button(QToolButton *button, const QString &name, const QString &brief = QString())
{
    const QString full = brief.isEmpty() ? name : name + ' ' + brief;
    button->setProperty("name", name);
    button->setProperty("full_text", full);
    button->setProperty("short_text", brief);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setText(full);
    if (button->parentWidget()) QCoreApplication::postEvent(button->parentWidget(), new QEvent(QEvent::LayoutRequest));
}

#endif
