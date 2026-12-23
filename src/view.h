/* More arrangements of the cameras in the app's main window, and moving cameras with the mouse. */
#ifndef VIEW_H
#define VIEW_H
#include <QEvent>
#include <QWidget>

bool view_start();                              /* once, before the app has a window; false: not the version it was made for */
bool view_event(QObject *o, QEvent *e);         /* every event of the app; true: the app does not get it */
QStringList view_room();                        /* the cameras of the selected room, in their order; empty: there is no main window yet */
extern const char MENU_STYLE[];
void view_menu(const QPoint &where);            /* the choice of arrangements, at a place of the screen */

#endif
