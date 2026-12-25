/* The title bar that the app draws itself: a double click and dragging, as in other windows, and the picture of the account. */
#ifndef TITLEBAR_H
#define TITLEBAR_H
#include <QEvent>
#include <QObject>
#include <QWidget>

bool titlebar_event(QObject *o, QEvent *e);     /* every event of the app; true: the app does not get it */
void titlebar_resize_live(QWidget *window);      /* the window follows the mouse while it is resized, not only a frame */
void titlebar_fit(QWidget *views);              /* the account name makes room for the buttons beside that one of the app */

#endif
