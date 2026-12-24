#include "layout.h"
#include <QStringList>
#include <algorithm>

static const int GAP = 3;                                       /* on each side of a camera, like the app */

static void sort(Layout &l)
{
    std::sort(l.cells.begin(), l.cells.end(), [](const QRect &a, const QRect &b) { return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x(); });
}

/* Single squares wherever no cell is. */
static void fill(Layout &l)
{
    const QVector<QRect> cells = l.cells;
    for (int y = 0; y < l.rows; y++)
        for (int x = 0; x < l.columns; x++)
            if (std::none_of(cells.begin(), cells.end(), [=](const QRect &c) { return c.contains(x, y); })) l.cells << QRect(x, y, 1, 1);
    sort(l);
}

Layout layout_grid(int columns, int rows)
{
    Layout l;
    l.columns = qBound(1, columns, LAYOUT_MAX);
    l.rows = qBound(1, rows, LAYOUT_MAX);
    fill(l);
    return l;
}

void layout_join(Layout &l, QRect squares)
{
    squares &= QRect(0, 0, l.columns, l.rows);
    if (squares.isEmpty()) return;
    for (bool more = true; more; ) {
        more = false;
        for (const QRect &c : l.cells)
            if (c.intersects(squares) && !squares.contains(c)) { squares |= c; more = true; }
    }
    l.cells.erase(std::remove_if(l.cells.begin(), l.cells.end(), [&](const QRect &c) { return squares.contains(c); }), l.cells.end());
    l.cells << squares;
    sort(l);
}

void layout_split(Layout &l, const QPoint &square)
{
    l.cells.erase(std::remove_if(l.cells.begin(), l.cells.end(), [&](const QRect &c) { return c.contains(square); }), l.cells.end());
    fill(l);
}

Layout layout_resized(const Layout &l, int columns, int rows)
{
    Layout n;
    n.columns = qBound(1, columns, LAYOUT_MAX);
    n.rows = qBound(1, rows, LAYOUT_MAX);
    for (const QRect &c : l.cells) if (QRect(0, 0, n.columns, n.rows).contains(c)) n.cells << c;
    fill(n);
    return n;
}

/* "3x2 0,0,2,2 2,0,1,1 2,1,1,1": the size, then x, y, width and height of the cells */
QString layout_text(const Layout &l)
{
    QStringList t(QString("%1x%2").arg(l.columns).arg(l.rows));
    for (const QRect &c : l.cells) t << QString("%1,%2,%3,%4").arg(c.x()).arg(c.y()).arg(c.width()).arg(c.height());
    return t.join(' ');
}

Layout layout_parse(const QString &text)
{
    const QStringList t = text.split(' ', QString::SkipEmptyParts), size = t.value(0).split('x');
    Layout l;
    l.columns = size.value(0).toInt();
    l.rows = size.value(1).toInt();
    if (l.columns < 1 || l.rows < 1 || l.columns > LAYOUT_MAX || l.rows > LAYOUT_MAX) return Layout();
    int covered = 0;
    for (int i = 1; i < t.size(); i++) {
        const QStringList n = t[i].split(',');
        const QRect c(n.value(0).toInt(), n.value(1).toInt(), n.value(2).toInt(), n.value(3).toInt());
        if (n.size() != 4 || c.isEmpty() || !QRect(0, 0, l.columns, l.rows).contains(c)) return Layout();
        for (const QRect &o : l.cells) if (o.intersects(c)) return Layout();
        l.cells << c;
        covered += c.width() * c.height();
    }
    if (covered != l.columns * l.rows) return Layout();
    sort(l);
    return l;
}

const QVector<Preset> &layout_presets()
{
    static const QVector<Preset> all = [] {
        QVector<Preset> v;
        const auto add = [&v](int columns, int rows, const QVector<QRect> &large) {
            Layout l = layout_grid(columns, rows);
            for (const QRect &r : large) layout_join(l, r);
            v << Preset{ large.size(), l.cells.size() - large.size(), l };
        };
        for (int n = 2; n <= 4; n++) add(n + 1, n, { QRect(0, 0, n, n) });      /* the small ones in a column */
        for (int n = 3; n <= 4; n++) add(n + 1, n + 1, { QRect(0, 0, n, n) });  /* and around a corner */
        add(4, 4, { QRect(1, 1, 2, 2) });
        add(4, 4, { QRect(0, 0, 2, 2), QRect(2, 0, 2, 2) });
        return v;
    }();
    return all;
}

/* ---- pixels ---- */

static QRect camera(const QRectF &r)
{
    const double w = qMax(16.0, qMin(r.width() - 2 * GAP, (r.height() - 2 * GAP - LAYOUT_STRIP) * 16 / 9));
    const int width = int(w), height = int(w * 9 / 16) + LAYOUT_STRIP;
    return QRect(int(r.x() + (r.width() - width) / 2), int(r.y() + (r.height() - height) / 2), width, height);
}

/* The size of a square that holds one camera. */
static QSizeF square(int columns, int rows, const QRect &area)
{
    const double w = qMin(double(area.width()) / columns, (double(area.height()) / rows - LAYOUT_STRIP - 2 * GAP) * 16 / 9 + 2 * GAP);
    const double width = qMax(w, 16.0 + 2 * GAP);
    return QSizeF(width, (width - 2 * GAP) * 9 / 16 + LAYOUT_STRIP + 2 * GAP);
}

QVector<QRect> layout_place(const Layout &l, const QRect &area)
{
    QVector<QRect> v;
    if (l.cells.isEmpty()) return v;
    const QSizeF s = square(l.columns, l.rows, area);
    const QPointF o(area.x() + (area.width() - s.width() * l.columns) / 2, area.y() + (area.height() - s.height() * l.rows) / 2);
    for (const QRect &c : l.cells) v << camera(QRectF(o.x() + c.x() * s.width(), o.y() + c.y() * s.height(), c.width() * s.width(), c.height() * s.height()));
    return v;
}

QVector<QRect> layout_equal(int count, const QRect &area)
{
    QVector<QRect> v;
    int columns = 1;
    for (int i = 2; i <= count; i++)
        if (square(i, (count + i - 1) / i, area).width() > square(columns, (count + columns - 1) / columns, area).width()) columns = i;
    const int rows = (count + columns - 1) / columns;
    const QSizeF s = square(columns, rows, area);
    for (int i = 0; i < count; i++) {
        const int row = i / columns, in_row = row == rows - 1 ? count - row * columns : columns;    /* the last row is centred */
        v << camera(QRectF(area.x() + (area.width() - s.width() * in_row) / 2 + (i % columns) * s.width(),
                           area.y() + (area.height() - s.height() * rows) / 2 + row * s.height(), s.width(), s.height()));
    }
    return v;
}
