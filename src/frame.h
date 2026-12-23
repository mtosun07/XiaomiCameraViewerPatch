/* The size and the place of the app's main window. */
#ifndef FRAME_H
#define FRAME_H
#include <QEvent>
#include <QWidget>

void frame_watch(QWidget *window);              /* puts it where it was the last time, and remembers that from then on */
bool frame_event(QObject *o, QEvent *e);        /* every event of the app; true: the app does not get it */

#endif
