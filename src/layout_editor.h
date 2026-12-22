/* Where the user makes arrangements. */
#ifndef LAYOUT_EDITOR_H
#define LAYOUT_EDITOR_H
#include "layout.h"
#include <QPixmap>
#include <QWidget>

/* Own arrangements by name, kept in the settings. */
QVector<QPair<QString, Layout>> layouts_own();
void layouts_store(const QVector<QPair<QString, Layout>> &all);

/* Returns the name of the arrangement to use now, empty for none. */
QString layout_edit(QWidget *parent, const QString &name);
QPixmap layout_picture(const Layout &l, const QSize &size, const QColor &color, double ratio);

#endif
