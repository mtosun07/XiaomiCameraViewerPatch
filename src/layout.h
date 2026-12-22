/* Arrangements of cameras in the main window. */
#ifndef LAYOUT_H
#define LAYOUT_H
#include <QRect>
#include <QString>
#include <QVector>

/* A grid whose squares are joined into cells. The cells cover the whole grid, in reading order. */
struct Layout {
    int columns = 0, rows = 0;
    QVector<QRect> cells;
};

static const int LAYOUT_MAX = 12;                               /* columns, and rows */
static const int LAYOUT_STRIP = 30;                             /* height of the title above the picture of a camera */

Layout layout_grid(int columns, int rows);
void layout_join(Layout &l, QRect squares);                     /* together with every cell that is touched */
void layout_split(Layout &l, const QPoint &square);
Layout layout_resized(const Layout &l, int columns, int rows);  /* keeps the cells that fit */
QString layout_text(const Layout &l);
Layout layout_parse(const QString &text);                       /* no cells if the text is not valid */

struct Preset { int large, others; Layout layout; };
const QVector<Preset> &layout_presets();

/* Where the cameras go. Pictures are 16:9 with the title above, as large as they can be. */
QVector<QRect> layout_place(const Layout &l, const QRect &area);
QVector<QRect> layout_equal(int count, const QRect &area);

#endif
