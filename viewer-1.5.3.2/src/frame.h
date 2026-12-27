/* The size and the place of the app's main window. */
#ifndef FRAME_H
#define FRAME_H
#include <QEvent>
#include <QRect>
#include <QVector>
#include <QWidget>

struct FrameScreen { QRect bounds, work; };

void frame_watch(QWidget *window);              /* puts it where it was the last time, and remembers that from then on */
bool frame_event(QObject *o, QEvent *e);        /* every event of the app; true: the app does not get it */
QRect frame_maximized_place(const QRect &saved, const QRect &window, const QVector<FrameScreen> &screens);      /* keeps saved if on the same screen, else moves it onto window's screen */

#endif
