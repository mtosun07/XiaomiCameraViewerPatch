#include "view.h"
#include "connect.h"
#include "layout_editor.h"
#include "library.h"
#include "owned.h"
#include "text.h"
#include <windows.h>
#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QCursor>
#include <QFile>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QSaveFile>
#include <QTimer>
#include <QToolButton>
#include <cstring>
#include <functional>

/* The main window of the app keeps the number of columns of its view at +7Ch (4 for the view
 * with one large camera), and asks functions with it: how many cameras a page has, where
 * they go, and which one begins a page. A number of our own stands for the arrangements made here, so that pages,
 * rooms and full screen go on as they are. See docs\TECHNICAL.md for the functions. */
static const int OURS = 100;                                    /* far from the app's 1 to 4 */

typedef void *Ui;                                               /* the app's MainWindowUI, a QObject */
template <class T> static T &at(Ui ui, int offset) { return *reinterpret_cast<T *>(static_cast<char *>(ui) + offset); }
typedef QList<QWidget *> Cells;
static QWidget *page(Ui ui) { return at<QWidget *>(ui, 0x24); } /* the parent of the cells */
static QWidget *bar(Ui ui) { return at<QWidget *>(ui, 0x40); }  /* the title bar, hidden in full screen */
static int &mode(Ui ui) { return at<int>(ui, 0x7C); }
static Cells &all(Ui ui) { return at<Cells>(ui, 0x80); }        /* the cameras in their order */
static Cells &room(Ui ui) { return at<Cells>(ui, 0x84); }       /* those of the room */
static Cells &shown(Ui ui) { return at<Cells>(ui, 0x88); }      /* those of the page */
static Cells &blank(Ui ui) { return at<Cells>(ui, 0x8C); }      /* and what fills it up */
static QWidget *&current(Ui ui) { return at<QWidget *>(ui, 0x90); }     /* the page is the one that has this camera */
static bool ready(Ui ui) { return at<int>(ui, 0x38) == 7 && at<void *>(ui, 0x64); }
static bool fullScreen(Ui ui) { return bar(ui)->testAttribute(Qt::WA_WState_ExplicitShowHide) && bar(ui)->testAttribute(Qt::WA_WState_Hidden); }

static int (__fastcall *g_count)(Ui, void *);
static void (__fastcall *g_place)(Ui, void *);
static void (__fastcall *g_setMode)(Ui, void *, int);
static void (__fastcall *g_chosen)(Ui, void *, int);
static void (__fastcall *g_turn)(Ui, void *, int);
static void (__fastcall *g_fill)(Ui, void *);                    /* shows the page of the current camera */
static void (__fastcall *g_box)(QWidget *, void *, int, bool);  /* the entry that the app's own menu shows as chosen */
static QPointer<QObject> g_ui;
static QString g_active;                                        /* "all", "equal N", "ready N", "own NAME"; empty: a view of the app */

/* ---- the arrangement that is in use ---- */

static Layout activeLayout()                                    /* no cells: all of the same size */
{
    const QString kind = g_active.section(' ', 0, 0), rest = g_active.section(' ', 1);
    if (kind == "ready") return layout_presets().value(rest.toInt(), Preset()).layout;
    if (kind == "own") for (const QPair<QString, Layout> &l : layouts_own()) if (l.first == rest) return l.second;
    return Layout();
}

static int perPage(Ui ui)
{
    const Layout l = activeLayout();
    if (!l.cells.isEmpty()) return l.cells.size();
    const int n = g_active.startsWith("equal ") ? g_active.section(' ', 1).toInt() : 0;
    return n > 0 ? qMin(n, LAYOUT_MAX * LAYOUT_MAX) : qMax(1, room(ui).size());
}

/* ---- in place of the app's functions ---- */

static int __fastcall count(Ui ui, void *) { return mode(ui) == OURS ? perPage(ui) : g_count(ui, nullptr); }

static void __fastcall place(Ui ui, void *)
{
    if (mode(ui) != OURS) { g_place(ui, nullptr); return; }
    const QWidget *window = static_cast<QWidget *>(static_cast<QObject *>(ui)->parent());
    QRect area(0, 0, window->width(), window->height());
    if (bar(ui)->isVisible()) area.adjust(0, 0, -at<int>(ui, 0x2C), -at<int>(ui, 0x30) - at<int>(ui, 0x28));
    const Layout l = activeLayout();
    const QVector<QRect> r = l.cells.isEmpty() ? layout_equal(perPage(ui), area) : layout_place(l, area);
    int i = 0;
    for (const Cells *c : { &shown(ui), &blank(ui) })
        for (QWidget *w : *c) if (i < r.size()) w->setGeometry(r[i++]);
}

static void __fastcall setMode(Ui ui, void *, int m)
{
    if (!g_ui && bar(ui)) if (QToolButton *b = bar(ui)->findChild<QToolButton *>("layouts_button")) b->setEnabled(true);
    g_ui = static_cast<QObject *>(ui);
    if (!g_active.isEmpty() && m != OURS && bar(ui) && at<QWidget *>(ui, 0x50) && !fullScreen(ui)) {
        m = OURS;
        g_box(at<QWidget *>(ui, 0x50), nullptr, OURS - 1, false);   /* so that every entry of the app's menu is a change */
    }
    g_setMode(ui, nullptr, m);
}

/* Page 1 is the first. The app's own function squares the number of columns to find its beginning. */
static void __fastcall turn(Ui ui, void *, int number)
{
    if (mode(ui) != OURS) { g_turn(ui, nullptr, number); return; }
    const int per = perPage(ui), first = (number - 1) * per;
    if (first < 0 || first >= room(ui).size() || qMax(0, room(ui).indexOf(current(ui))) / per == number - 1) return;
    current(ui) = room(ui)[first];
    g_fill(ui, nullptr);
}

static void use(const QString &active)
{
    g_active = active;
    settings().setValue("view/layout", active);
    if (g_ui && !active.isEmpty() && ready(g_ui) && !fullScreen(g_ui)) {
        if (mode(g_ui) == OURS) g_setMode(g_ui, nullptr, OURS);
        else setMode(g_ui, nullptr, mode(g_ui));
    }
}

static void __fastcall chosen(Ui ui, void *, int index)         /* from the app's own menu */
{
    use(QString());
    g_chosen(ui, nullptr, index);
}

struct Patch { DWORD address; int size; BYTE code[8]; void *ours; void **original; };

bool view_start()
{
    static const BYTE BOX[] = { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC }, FILL[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x60, 0x56 };
    static const Patch patches[] = {                            /* whole instructions that do not depend on their place */
        { 0x45FF00, 7, { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC }, reinterpret_cast<void *>(count), reinterpret_cast<void **>(&g_count) },
        { 0x460450, 6, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64 }, reinterpret_cast<void *>(place), reinterpret_cast<void **>(&g_place) },
        { 0x45C830, 7, { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC }, reinterpret_cast<void *>(setMode), reinterpret_cast<void **>(&g_setMode) },
        { 0x45C770, 5, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF }, reinterpret_cast<void *>(chosen), reinterpret_cast<void **>(&g_chosen) },
        { 0x45C8C0, 6, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 }, reinterpret_cast<void *>(turn), reinterpret_cast<void **>(&g_turn) },
    };
    BYTE *base = reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) - 0x400000;
    const auto same = [base](DWORD address, const BYTE *code, int size) {
        MEMORY_BASIC_INFORMATION m;
        return VirtualQuery(base + address, &m, sizeof m) && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && !memcmp(base + address, code, size_t(size));
    };
    if (!same(0x4900D0, BOX, sizeof BOX) || !same(0x45FC30, FILL, sizeof FILL)) return false;
    for (const Patch &p : patches) if (!same(p.address, p.code, p.size)) return false;
    BYTE *spare = static_cast<BYTE *>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!spare) return false;
    const auto jump = [](BYTE *from, const void *to) { const int d = int(static_cast<const BYTE *>(to) - from - 5); from[0] = 0xE9; memcpy(from + 1, &d, 4); };
    for (int i = 0; i < int(sizeof patches / sizeof *patches); i++) {   /* the original: its beginning here, then the rest in its place */
        memcpy(spare + 16 * i, patches[i].code, size_t(patches[i].size));
        jump(spare + 16 * i + patches[i].size, base + patches[i].address + patches[i].size);
        *patches[i].original = spare + 16 * i;
    }
    DWORD old;
    if (!VirtualProtect(spare, 4096, PAGE_EXECUTE_READ, &old)) return false;
    g_box = reinterpret_cast<void (__fastcall *)(QWidget *, void *, int, bool)>(base + 0x4900D0);
    g_fill = reinterpret_cast<void (__fastcall *)(Ui, void *)>(base + 0x45FC30);
    g_active = settings().value("view/layout").toString();
    const int n = int(sizeof patches / sizeof *patches);
    DWORD before[n];
    int open = 0;                                               /* all of them can be written to, or none is changed */
    while (open < n && VirtualProtect(base + patches[open].address, size_t(patches[open].size), PAGE_EXECUTE_READWRITE, &before[open])) open++;
    const bool ok = open == n;
    if (ok) for (const Patch &p : patches) jump(base + p.address, p.ours);
    while (open--) VirtualProtect(base + patches[open].address, size_t(patches[open].size), before[open], &old);     /* backwards: some are on the same page */
    if (ok) FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    else VirtualFree(spare, 0, MEM_RELEASE);
    return ok;
}

QStringList view_room()
{
    QStringList ids;
    if (g_ui && ready(g_ui)) for (const QWidget *w : room(g_ui)) if (cell_id_of(w)) ids << cell_id(w);
    return ids;
}

/* ---- the menu ---- */

const char MENU_STYLE[] =
    "QMenu{background:#ffffff;border:1px solid #cccccc}"
    "QMenu::item{color:#323232;font-size:12px;padding:6px 24px 6px 30px}"
    "QMenu::item:selected{background:#d5f3ed}"
    "QMenu::item:disabled{color:#7f7f7f;background:transparent}"
    "QMenu::icon{padding-left:8px}"
    "QMenu::separator{height:1px;background:#e5e5e5}";
static const QColor GREY(0x8c, 0x8c, 0x8c), GREEN(0x00, 0xbc, 0x9c);

/* What the chosen entry does; nothing if none was chosen, or the window has gone. It is done when the menu is no more: the
 * window can also go while the editor is open, and nothing of the menu may be left on the stack then. */
static std::function<void()> menuChoice(QWidget *window, const QPoint &where)
{
    QHash<const QAction *, std::function<void()>> does;
    const Owned<QMenu> menu(new QMenu(window));
    menu->setObjectName("layouts_menu");
    menu->setStyleSheet(MENU_STYLE);
    const auto entry = [&](QMenu *m, const QString &text, const QString &active, const Layout &l) {
        QAction *a = m->addAction(QIcon(layout_picture(l, QSize(16, 12), active == g_active ? GREEN : GREY, window->devicePixelRatioF())), text);
        does.insert(a, [active] { use(active); });
        if (active == g_active) { QFont f = a->font(); f.setBold(true); a->setFont(f); }
    };
    entry(menu.get(), T("All cameras at once"), "all", layout_grid(3, 3));
    QMenu *equal = menu->addMenu(T("Same size")), *made = menu->addMenu(T("Ready-made"));
    for (int n : { 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 16, 20, 25 }) entry(equal, T("%1 cameras").arg(n), QString("equal %1").arg(n), layout_grid(n < 4 ? n : 3, n < 4 ? 1 : 2));
    does.insert(equal->addAction(T("Other number...")), [window] {
        bool ok;
        const int n = QInputDialog::getInt(window, T("Same size"), T("Number of cameras"), 4, 1, LAYOUT_MAX * LAYOUT_MAX, 1, &ok, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
        if (ok) use(QString("equal %1").arg(n));
    });
    for (int i = 0; i < layout_presets().size(); i++) {
        const Preset &p = layout_presets()[i];
        entry(made, (p.large == 1 ? T("1 large, %1 small") : T("2 large, %1 small")).arg(p.others), QString("ready %1").arg(i), p.layout);
    }
    menu->addSeparator();
    const QVector<QPair<QString, Layout>> own = layouts_own();
    for (const QPair<QString, Layout> &l : own) entry(menu.get(), QString(l.first).replace('&', "&&"), "own " + l.first, l.second);
    does.insert(menu->addAction(own.isEmpty() ? T("New layout...") : T("Edit layouts...")), [window] {
        const QString before = g_active, name = layout_edit(window, g_active.startsWith("own ") ? g_active.mid(4) : QString());
        if (!name.isEmpty()) use("own " + name);
        else if (before.startsWith("own ") && activeLayout().cells.isEmpty()) use("all");     /* it was deleted */
    });
    menu->addSeparator();
    menu->addAction(T("Cameras can be moved by dragging their title"))->setEnabled(false);
    const QAction *chosen = menu->exec(where);
    return menu && chosen ? does.value(chosen) : std::function<void()>();
}

void view_menu(const QPoint &where)
{
    if (!g_ui) return;
    const std::function<void()> choice = menuChoice(static_cast<QWidget *>(g_ui->parent()), where);
    if (choice && g_ui) choice();
}

/* ---- the pages ---- */

/* The app only has small dots for them, below the cameras. */
class Pager : public QWidget {
public:
    explicit Pager(QWidget *parent) : QWidget(parent)
    {
        setObjectName("pager");
        setAttribute(Qt::WA_StyledBackground);
        setStyleSheet("QWidget#pager{background:#00bc9c;border-radius:4px}QLabel{color:#ffffff;background:transparent;font-size:12px;font-weight:bold}"
                      "QToolButton{color:#ffffff;background:transparent;border:0;border-radius:4px;font-size:16px;font-weight:bold}QToolButton:hover{background:#00997f}QToolButton:disabled{color:#7fddcd}");
        QHBoxLayout *line = new QHBoxLayout(this);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(4);
        line->addWidget(m_back = new QToolButton);
        line->addWidget(m_text = new QLabel);
        line->addWidget(m_next = new QToolButton);
        m_back->setObjectName("page_back");
        m_next->setObjectName("page_next");
        m_text->setObjectName("page_text");
        m_back->setText(QString(QChar(0x2039)));
        m_next->setText(QString(QChar(0x203A)));
        for (QToolButton *b : { m_back, m_next }) { b->setFixedSize(26, 26); b->setFocusPolicy(Qt::NoFocus); }
        connect(m_back, &QToolButton::clicked, this, [this] { go(-1); });
        connect(m_next, &QToolButton::clicked, this, [this] { go(1); });
        QTimer *t = new QTimer(this);                           /* the app changes pages and rooms in many ways */
        connect(t, &QTimer::timeout, this, [this] { look(); });
        t->start(250);
        look();
    }

private:
    static int here(int *pages)                                 /* from 0 */
    {
        const int per = qMax(1, count(g_ui, nullptr));
        *pages = (room(g_ui).size() + per - 1) / per;
        return qMax(0, room(g_ui).indexOf(current(g_ui))) / per;
    }
    void look()
    {
        int pages = 0;
        const int n = g_ui && ready(g_ui) ? here(&pages) : 0;
        if (pages > 1) {
            m_text->setText(T("Page %1 of %2").arg(n + 1).arg(pages));
            m_back->setEnabled(n > 0);
            m_next->setEnabled(n + 1 < pages);
        }
        setVisible(pages > 1);
    }
    void go(int by)
    {
        int pages;
        if (g_ui && ready(g_ui)) turn(g_ui, nullptr, here(&pages) + 1 + by);
        look();
    }
    QToolButton *m_back, *m_next;
    QLabel *m_text;
};

/* Next to the button for the views of the app. */
static void addButton(QWidget *box)
{
    QBoxLayout *line = box->parentWidget() ? qobject_cast<QBoxLayout *>(box->parentWidget()->layout()) : nullptr;
    if (!line || line->indexOf(box) < 0 || box->parentWidget()->findChild<QToolButton *>("layouts_button")) return;
    QToolButton *b = new QToolButton(box->parentWidget());
    b->setObjectName("layouts_button");
    b->setFixedSize(box->size());
    b->setStyleSheet("QToolButton{border:0;background:transparent}QToolButton:hover{background:rgba(127,127,127,60)}");
    b->setIconSize(QSize(18, 14));
    b->setIcon(QIcon(layout_picture(layout_presets()[3].layout, b->iconSize(), GREY, box->devicePixelRatioF())));
    b->setFocusPolicy(Qt::NoFocus);
    b->setEnabled(g_ui);
    b->setToolTip(T("Camera layouts"));
    const QPointer<QToolButton> there = b;                      /* not inside the event of a button that may be gone when the menu is closed */
    QObject::connect(b, &QToolButton::clicked, qApp, [there] { if (there && !QApplication::activePopupWidget()) view_menu(there->mapToGlobal(QPoint(0, there->height()))); }, Qt::QueuedConnection);
    line->insertWidget(line->indexOf(box) + 1, b);
    line->insertWidget(line->indexOf(box), new Pager(box->parentWidget()));
}

/* ---- moving a camera ---- */

struct Drag { QPointer<QWidget> cell; QPoint from; bool on = false; };
static Drag g_drag;

/* Shows where the camera goes. A window of its own, because the video may be drawn over any other. */
static QWidget *frame()
{
    static QPointer<QWidget> f;
    if (!f) {
        f = new QWidget(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        f->setObjectName("drop_frame");
        f->setAttribute(Qt::WA_ShowWithoutActivating);
        f->setAttribute(Qt::WA_QuitOnClose, false);
        QPalette p;
        p.setColor(QPalette::Window, GREEN);
        f->setPalette(p);
    }
    return f;
}

static QWidget *cellAt(const QPoint &screen)
{
    for (const Cells *c : { &shown(g_ui), &blank(g_ui) })
        for (QWidget *w : *c) if (w->isVisible() && w->rect().contains(w->mapFromGlobal(screen))) return w;
    return nullptr;
}

/* The app reads its order from this file whenever it gets the list of cameras; the settings write it too. */
static void storeOrder()
{
    QStringList ids;
    for (QWidget *w : all(g_ui)) ids << cell_id(w);
    const QString name = "DevicesSort.txt";
    {
        QFile before(name);
        if (before.open(QIODevice::ReadOnly)) for (const QString &id : QString::fromUtf8(before.readAll()).split(',', QString::SkipEmptyParts)) if (!ids.contains(id)) ids << id;
    }
    QSaveFile f(name);                                          /* the old order stays until the new one is complete */
    if (f.open(QIODevice::WriteOnly)) { f.write(ids.join(',').toUtf8()); f.commit(); }
}

/* Two cameras change places. On an empty place, the camera goes behind the last one. */
static void drop(QWidget *cell, QWidget *target)
{
    Cells &page = shown(g_ui), &in_room = room(g_ui), &every = all(g_ui);
    const Cells before = in_room;
    const int from = in_room.indexOf(cell), to = in_room.indexOf(target), first = in_room.indexOf(page.value(0));
    if (from < 0 || first < 0 || cell == target) return;
    if (to >= 0) in_room.swap(from, to);
    else in_room.move(from, in_room.size() - 1);
    for (int i = 0; i < page.size(); i++) page[i] = in_room[first + i];
    /* the other rooms keep their places in the whole list */
    QVector<int> places;
    for (int i = 0; i < every.size(); i++) if (before.contains(every[i])) places << i;
    if (places.size() == in_room.size()) for (int i = 0; i < places.size(); i++) every[places[i]] = in_room[i];
    place(g_ui, nullptr);
    storeOrder();
}

static void endDrag()
{
    if (g_drag.on) { frame()->hide(); QApplication::restoreOverrideCursor(); }
    g_drag = Drag();
}

static bool drag(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::MouseButtonPress) {
        const QMouseEvent *m = static_cast<QMouseEvent *>(e);
        QWidget *w = static_cast<QWidget *>(o);
        while (w && !cell_id_of(w)) w = w->isWindow() ? nullptr : w->parentWidget();
        if (g_drag.on || !w || qobject_cast<QAbstractButton *>(o) || m->button() != Qt::LeftButton || !ready(g_ui) || fullScreen(g_ui) || !shown(g_ui).contains(w)) return false;
        if (!QRect(0, 0, w->width(), LAYOUT_STRIP).contains(w->mapFromGlobal(m->globalPos()))) return false;
        g_drag.cell = w;
        g_drag.from = m->globalPos();
        return false;
    }
    if (!g_drag.cell) { if (g_drag.on) endDrag(); return false; }
    if (e->type() == QEvent::KeyPress && g_drag.on && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) { endDrag(); return true; }
    if (e->type() != QEvent::MouseMove && e->type() != QEvent::MouseButtonRelease) return false;
    const QMouseEvent *m = static_cast<QMouseEvent *>(e);
    if (e->type() == QEvent::MouseButtonRelease ? m->button() == Qt::LeftButton : !(m->buttons() & Qt::LeftButton)) {
        const bool on = g_drag.on;
        QWidget *cell = g_drag.cell, *target = on && e->type() == QEvent::MouseButtonRelease ? cellAt(m->globalPos()) : nullptr;
        endDrag();
        if (target && shown(g_ui).contains(cell)) drop(cell, target);
        return on;
    }
    if (e->type() != QEvent::MouseMove) return g_drag.on;
    if (!g_drag.on) {
        if ((m->globalPos() - g_drag.from).manhattanLength() < QApplication::startDragDistance()) return false;
        g_drag.on = true;
        QApplication::setOverrideCursor(Qt::ClosedHandCursor);
    }
    QWidget *target = cellAt(m->globalPos());
    if (target && target != g_drag.cell) {
        frame()->setGeometry(QRect(target->mapToGlobal(QPoint(0, 0)), target->size()));
        frame()->setMask(QRegion(frame()->rect()) - QRegion(frame()->rect().adjusted(4, 4, -4, -4)));
        frame()->show();
    } else frame()->hide();
    return true;
}

bool view_event(QObject *o, QEvent *e)
{
    if (!o->isWidgetType()) return false;
    switch (e->type()) {
    case QEvent::Show:
        if (o->objectName() == QLatin1String("page_mode_cbx_")) addButton(static_cast<QWidget *>(o));
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
    case QEvent::KeyPress:
        return g_ui && drag(o, e);
    default:
        return false;
    }
}
