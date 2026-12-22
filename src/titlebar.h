/* The title bar that the app draws itself: a double click and dragging, as in other windows. */
#ifndef TITLEBAR_H
#define TITLEBAR_H
#include <QEvent>
#include <QObject>

bool titlebar_event(QObject *o, QEvent *e);     /* every event of the app; true: the app does not get it */

#endif
