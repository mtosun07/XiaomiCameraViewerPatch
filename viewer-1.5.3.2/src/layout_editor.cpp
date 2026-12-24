#include "layout_editor.h"
#include "library.h"
#include "owned.h"
#include "text.h"
#include <QComboBox>
#include <QDialog>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

static const char STYLE[] =
    "QDialog{background:#ffffff}"
    "*{color:#323232;font-size:12px}"
    "QPushButton{background:#ffffff;border:1px solid #cccccc;border-radius:4px;padding:5px 12px}"
    "QPushButton:hover{border-color:#00bc9c}"
    "QPushButton:disabled{color:#7f7f7f;background:#f2f2f2}"
    "QPushButton#primary{background:#00bc9c;border-color:#00bc9c;color:#ffffff}"
    "QPushButton#primary:disabled{background:#cccccc;border-color:#cccccc}"
    "QComboBox,QSpinBox,QLineEdit{background:#ffffff;border:1px solid #cccccc;border-radius:4px;padding:4px 6px}"
    "QComboBox QAbstractItemView{background:#ffffff;selection-background-color:#00bc9c}"
    "QLabel#hint{color:#7f7f7f}";

QVector<QPair<QString, Layout>> layouts_own()
{
    QVector<QPair<QString, Layout>> v;
    for (const QString &s : settings().value("view/own").toStringList()) {
        const Layout l = layout_parse(s.section('\t', 1));
        if (!l.cells.isEmpty()) v << qMakePair(s.section('\t', 0, 0), l);
    }
    return v;
}

void layouts_store(const QVector<QPair<QString, Layout>> &all)
{
    QStringList s;
    for (const QPair<QString, Layout> &l : all) s << l.first + '\t' + layout_text(l.second);
    settings().setValue("view/own", s);
}

/* The rectangle of some squares in a drawing of the grid. */
static QRectF part(const Layout &l, const QRect &squares, const QSizeF &size)
{
    const double w = size.width() / l.columns, h = size.height() / l.rows;
    return QRectF(squares.x() * w, squares.y() * h, squares.width() * w, squares.height() * h);
}

QPixmap layout_picture(const Layout &l, const QSize &size, const QColor &color, double ratio)
{
    QPixmap p(size * ratio);
    p.setDevicePixelRatio(ratio);
    p.fill(Qt::transparent);
    QPainter g(&p);
    for (const QRect &c : l.cells) g.fillRect(part(l, c, size).adjusted(0.5, 0.5, -0.5, -0.5), color);
    return p;
}

class Canvas : public QWidget {
public:
    Canvas() { setFixedSize(480, 300); setObjectName("canvas"); setCursor(Qt::PointingHandCursor); }
    Layout layout = layout_grid(3, 2), whole = layout;          /* whole: before the last changes of its size */

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        QFont f = font();
        f.setPixelSize(16);
        g.setFont(f);
        for (int i = 0; i < layout.cells.size(); i++) {
            const QRectF r = part(layout, layout.cells[i], size()).adjusted(2, 2, -2, -2);
            const bool chosen = m_down && layout.cells[i].intersects(area());
            g.setPen(chosen ? QColor(0x00, 0xbc, 0x9c) : QColor(0xcc, 0xcc, 0xcc));
            g.setBrush(chosen ? QColor(0xd5, 0xf3, 0xed) : QColor(0xf5, 0xf5, 0xf5));
            g.drawRoundedRect(r, 4, 4);
            g.setPen(QColor(0x32, 0x32, 0x32));
            g.drawText(r, Qt::AlignCenter, QString::number(i + 1));
        }
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        m_down = true;
        m_from = m_to = square(e->pos());
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override { if (m_down) { m_to = square(e->pos()); update(); } }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton || !m_down) return;
        m_to = square(e->pos());
        m_down = false;
        if (m_from == m_to) layout_split(layout, m_from); else layout_join(layout, area());
        whole = layout;
        update();
    }

private:
    QPoint square(const QPoint &p) const { return QPoint(qBound(0, p.x() * layout.columns / width(), layout.columns - 1), qBound(0, p.y() * layout.rows / height(), layout.rows - 1)); }
    QRect area() const { return QRect(QPoint(qMin(m_from.x(), m_to.x()), qMin(m_from.y(), m_to.y())), QPoint(qMax(m_from.x(), m_to.x()), qMax(m_from.y(), m_to.y()))); }
    QPoint m_from, m_to;
    bool m_down = false;
};

QString layout_edit(QWidget *parent, const QString &start)
{
    const Owned<QDialog> d(new QDialog(parent, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint));
    d->setObjectName("layout_editor");
    d->setWindowTitle(T("Edit layouts"));
    d->setStyleSheet(STYLE);
    QGridLayout *g = new QGridLayout(d.get());
    QComboBox *which = new QComboBox;
    QPushButton *remove = new QPushButton(T("Delete")), *save = new QPushButton(T("Save and use")), *close = new QPushButton(T("Close"));
    QLineEdit *name = new QLineEdit;
    QSpinBox *columns = new QSpinBox, *rows = new QSpinBox;
    Canvas *canvas = new Canvas;
    QLabel *hint = new QLabel(T("Drag over several squares to join them. Click a large one to split it."));
    hint->setObjectName("hint");
    hint->setWordWrap(true);
    save->setObjectName("primary");
    columns->setObjectName("columns");
    rows->setObjectName("rows");
    name->setObjectName("name");
    name->setMaxLength(40);
    for (QSpinBox *s : { columns, rows }) s->setRange(1, LAYOUT_MAX);
    g->addWidget(new QLabel(T("Layout")), 0, 0);
    g->addWidget(which, 0, 1, 1, 3);
    g->addWidget(remove, 0, 4);
    g->addWidget(new QLabel(T("Name")), 1, 0);
    g->addWidget(name, 1, 1, 1, 4);
    g->addWidget(new QLabel(T("Columns")), 2, 0);
    g->addWidget(columns, 2, 1);
    g->addWidget(new QLabel(T("Rows")), 2, 2);
    g->addWidget(rows, 2, 3);
    g->addWidget(canvas, 3, 0, 1, 5, Qt::AlignCenter);
    g->addWidget(hint, 4, 0, 1, 5);
    QHBoxLayout *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(close);
    row->addWidget(save);
    g->addLayout(row, 5, 0, 1, 5);

    QVector<QPair<QString, Layout>> all = layouts_own();
    QString result;
    bool saving = false;                                        /* Enter was pressed twice: once is enough */
    const auto show = [&](int i) {                              /* 0 is a new one */
        canvas->layout = canvas->whole = i > 0 ? all[i - 1].second : layout_grid(3, 2);
        QSignalBlocker a(columns), b(rows);
        columns->setValue(canvas->layout.columns);
        rows->setValue(canvas->layout.rows);
        name->setText(i > 0 ? all[i - 1].first : QString());
        remove->setEnabled(i > 0);
        canvas->update();
    };
    const auto list = [&](const QString &chosen) {
        QSignalBlocker b(which);
        which->clear();
        which->addItem(T("New layout"));
        int at = 0;
        for (const QPair<QString, Layout> &l : all) { which->addItem(l.first); if (l.first == chosen) at = which->count() - 1; }
        which->setCurrentIndex(at);
        show(at);
    };
    const auto resized = [&] { canvas->layout = layout_resized(canvas->whole, columns->value(), rows->value()); canvas->update(); };
    save->setEnabled(false);
    QObject::connect(name, &QLineEdit::textChanged, d.get(), [&](const QString &t) { save->setEnabled(!t.trimmed().isEmpty()); });
    QObject::connect(which, QOverload<int>::of(&QComboBox::currentIndexChanged), d.get(), [&](int i) { show(i); });
    QObject::connect(columns, QOverload<int>::of(&QSpinBox::valueChanged), d.get(), [&](int) { resized(); });
    QObject::connect(rows, QOverload<int>::of(&QSpinBox::valueChanged), d.get(), [&](int) { resized(); });
    QObject::connect(close, &QPushButton::clicked, d.get(), [&] { d->reject(); });
    QObject::connect(remove, &QPushButton::clicked, d.get(), [&] { all.removeAt(which->currentIndex() - 1); layouts_store(all); list(QString()); });
    QObject::connect(save, &QPushButton::clicked, d.get(), [&] {
        if (saving || !result.isEmpty()) return;
        const QString n = name->text().simplified();
        const int i = which->currentIndex() - 1;
        for (int k = 0; k < all.size(); k++) {
            if (k == i || all[k].first != n) continue;
            const Owned<QMessageBox> ask(new QMessageBox(QMessageBox::Question, T("Save and use"), T("There is already a layout with this name. Replace it?"), QMessageBox::NoButton, d.get()));
            ask->setObjectName("ask_replace");
            QPushButton *yes = ask->addButton(T("Replace"), QMessageBox::AcceptRole);
            ask->setDefaultButton(ask->addButton(T("Cancel"), QMessageBox::RejectRole));
            saving = true;
            ask->exec();
            saving = false;
            if (!ask || ask->clickedButton() != yes) return;
        }
        if (i >= 0) all.removeAt(i);
        all.erase(std::remove_if(all.begin(), all.end(), [&](const QPair<QString, Layout> &l) { return l.first == n; }), all.end());
        all.insert(i >= 0 ? qMin(i, all.size()) : all.size(), qMakePair(n, canvas->layout));
        layouts_store(all);
        result = n;
        d->accept();
    });
    for (QPushButton *b : { remove, close, save }) b->setAutoDefault(false);  /* Enter in a number does not save */
    QObject::connect(name, &QLineEdit::returnPressed, save, [save] { save->click(); }, Qt::QueuedConnection);     /* the question can take the field with it */
    list(start);
    d->exec();
    return result;
}
