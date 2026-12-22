/* The arrangements, and the module's part in the main window: at the addresses of the app's
 * functions stand small ones that do the same as the app's. Usage: view_test <empty folder> */
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include "../src/connect.h"
#include "../src/layout.h"
#include "../src/layout_editor.h"
#include "../src/text.h"
#include "../src/titlebar.h"
#include "../src/view.h"
#include "fake_cell.h"
#include <windows.h>
#include <cstddef>
#include <cstdio>
#include <functional>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

/* What the tested files need from the others. */
static QString g_ini;
QSettings &settings() { static QSettings s(g_ini, QSettings::IniFormat); return s; }
QString T(const char *s) { return QString::fromUtf8(s); }
bool cell_id_of(const QWidget *w) { return w->inherits("MiCameraWidget"); }
QString cell_id(const QWidget *w) { return static_cast<const FakeCell *>(w)->cam.did; }

/* ---- the app's main window ---- */

struct Box : QLabel { using QLabel::QLabel; int index = 0; };
struct Ui : QObject {
    using QObject::QObject;
    char a[0x1C] = {}; QWidget *page = nullptr; int bottom = 0, side = 0, top = 0; char b[4]; int state = 0; char c[4];
    QWidget *bar = nullptr; char d[0xC]; Box *box = nullptr; char e[0x10]; void *pages = nullptr; char f[0x14];
    int mode = 0; QList<QWidget *> all, room, shown, blank; QWidget *full = nullptr;
    int saved = 0, stored = 0;                                  /* view before full screen, page_mode in the settings */
};
#pragma warning(suppress: 4200)
static_assert(sizeof(QObject) == 8, "QObject");
static BYTE cover[0x200000];
static BYTE *base() { return reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) - 0x400000; }
template <class F> static F app(DWORD address) { return reinterpret_cast<F>(base() + address); }
typedef int (__fastcall *Count)(Ui *, void *);
typedef void (__fastcall *Call)(Ui *, void *);
typedef void (__fastcall *CallInt)(Ui *, void *, int);
static int app_placed;

static int __fastcall a_count(Ui *u, void *) { return !u->mode ? 1 : u->mode == 4 ? 6 : u->mode * u->mode; }
static void __fastcall a_place(Ui *u, void *) { app_placed = u->mode; }
static int number(Ui *u) { return qMax(0, u->room.indexOf(u->full)) / app<Count>(0x45FF00)(u, nullptr); }
static void __fastcall a_fill(Ui *u, void *)
{
    const int per = app<Count>(0x45FF00)(u, nullptr);
    for (QWidget *w : u->all) w->hide();
    u->shown.clear(); qDeleteAll(u->blank); u->blank.clear();
    for (int from = number(u) * per, i = from; i < from + per; i++) if (i < u->room.size()) u->shown << u->room[i]; else u->blank << new QFrame(u->page);
    for (QWidget *w : u->shown + u->blank) w->show();
    app<Call>(0x460450)(u, nullptr);
}
static void __fastcall a_setMode(Ui *u, void *, int m) { u->mode = m; app<Call>(0x45FC30)(u, nullptr); }
static void __fastcall a_turn(Ui *u, void *, int page)
{
    const int start = (page - 1) * (u->mode == 4 ? 6 : u->mode * u->mode);
    if (page - 1 == number(u) || start >= u->room.size()) return;
    u->full = u->room[start]; app<Call>(0x45FC30)(u, nullptr);
}
static Ui *g;
static void turn(int page) { app<CallInt>(0x45C8C0)(g, nullptr, page); }
static void __fastcall a_chosen(Ui *u, void *, int index) { u->stored = index + 1; app<CallInt>(0x45C830)(u, nullptr, index + 1); }
static void __fastcall a_box(Box *b, void *, int index, bool tell) { if (b->index == index) return; b->index = index; if (tell) app<CallInt>(0x45C770)(g, nullptr, index); }
static void click(int index) { app<void (__fastcall *)(Box *, void *, int, bool)>(0x4900D0)(g->box, nullptr, index, true); }
static void full(bool on, QWidget *cell = nullptr)
{
    if (on) { g->bar->hide(); g->saved = g->mode; g->full = cell; if (g->mode != 1) { a_box(g->box, nullptr, 0, false); app<CallInt>(0x45C830)(g, nullptr, 1); } }
    else { g->bar->show(); if (g->saved != g->mode) { a_box(g->box, nullptr, g->saved - 1, false); app<CallInt>(0x45C830)(g, nullptr, g->saved); } }
}
/* The beginning of the app's function, then its end, then the one above. */
static bool put(DWORD address, std::initializer_list<BYTE> start, const void *fn)
{
    BYTE *p = base() + address; DWORD old;
    if (p < cover || p + 32 > cover + sizeof cover || !VirtualProtect(p, 32, PAGE_EXECUTE_READWRITE, &old)) return false;
    for (BYTE b : start) *p++ = b;
    if (start.size() == 7 && *(start.end() - 1) == 0x56) *p++ = 0x5E;     /* push esi; pop esi */
    *p++ = 0x8B; *p++ = 0xE5; *p++ = 0x5D; *p++ = 0xE9;         /* mov esp,ebp; pop ebp; jmp */
    const int rel = int(static_cast<const BYTE *>(fn) - p - 4); memcpy(p, &rel, 4);
    return true;
}

/* ---- the test ---- */

class Filter : public QObject { public: int kept = 0; bool eventFilter(QObject *o, QEvent *e) override { const bool k = view_event(o, e); kept += k; return k; } };
static void mouse(QWidget *w, QEvent::Type t, const QPoint &screen)
{
    QMouseEvent e(t, w->mapFromGlobal(screen), screen, t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}
/* QMessageBox::showEvent needs the Windows platform plugin; these tests run without a screen. */
class NoShow : public QObject { bool eventFilter(QObject *o, QEvent *e) override { return e->type() == QEvent::Show && o->objectName() == "ask_replace"; } };
static QWidget *frame() { for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == "drop_frame") return w; return nullptr; }
static QPoint title(QWidget *w) { return w->mapToGlobal(QPoint(w->width() / 2, 10)); }
static void move(QWidget *from, const QPoint &to, bool release = true)
{
    mouse(from, QEvent::MouseButtonPress, title(from)); mouse(from, QEvent::MouseMove, title(from) + QPoint(1, 1)); mouse(from, QEvent::MouseMove, to);
    if (release) mouse(from, QEvent::MouseButtonRelease, to);
}
static QString order(const QList<QWidget *> &l) { QStringList s; for (QWidget *w : l) s << cell_id(w); return s.join(""); }
static QString file() { QFile f("DevicesSort.txt"); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); }
static bool pictures(const QVector<QRect> &v, const QRect &area)     /* inside, apart from each other, 16:9 below the title */
{
    for (int i = 0; i < v.size(); i++) {
        if (!area.contains(v[i]) || qAbs((v[i].height() - 30) * 16 - v[i].width() * 9) > 16) return false;
        for (int k = 0; k < i; k++) if (v[i].intersects(v[k])) return false;
    }
    return true;
}
/* Opens the menu and chooses an entry, "a/b" for one in a submenu. */
static bool choose(const QString &path)
{
    bool found = false;
    QTimer::singleShot(0, [&] {
        QMenu *m = nullptr;
        for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == "layouts_menu") m = static_cast<QMenu *>(w);
        if (!m) return;
        QMenu *in = m; QAction *a = nullptr;
        for (const QString &s : path.split('/')) { a = nullptr; if (in) for (QAction *x : in->actions()) if (x->text() == s) a = x; in = a ? a->menu() : nullptr; }
        m->close();
        if ((found = a != nullptr)) a->trigger();
    });
    view_menu(QPoint(0, 0));
    return found;
}

/* ---- the title bar of the app, as in the EXE ---- */

struct Bar : QWidget {
    QAbstractButton *max = new QPushButton(this), *restore = new QPushButton(this); QLabel *title = new QLabel("title", this);
    bool dragging = false; QPoint last; QRect normal;
    explicit Bar(QWidget *w) : QWidget(w)
    {
        max->setObjectName("max_btn_"); restore->setObjectName("restore_btn_"); restore->hide(); setGeometry(0, 0, 400, 40); title->setGeometry(0, 0, 100, 40); max->setGeometry(360, 0, 40, 40); restore->setGeometry(360, 0, 40, 40);
        connect(max, &QAbstractButton::clicked, this, [this, w] { max->hide(); restore->show(); normal = w->geometry(); w->setGeometry(0, 0, 800, 800); resize(800, 40); });
        connect(restore, &QAbstractButton::clicked, this, [this, w] { restore->hide(); max->show(); w->setGeometry(normal); resize(normal.width(), 40); });
    }
    void mousePressEvent(QMouseEvent *e) override { if (max->isVisible()) { dragging = true; last = e->globalPos(); } }
    void mouseMoveEvent(QMouseEvent *e) override { if (dragging) { parentWidget()->move(parentWidget()->pos() + e->globalPos() - last); last = e->globalPos(); } }
    void mouseReleaseEvent(QMouseEvent *) override { dragging = false; }
    void mouseDoubleClickEvent(QMouseEvent *e) override { if (max->isVisible() || restore->isVisible()) (max->isVisible() ? max : restore)->click(); mousePressEvent(e); }
};

static void titleBar()
{
    struct F : QObject { bool eventFilter(QObject *o, QEvent *e) override { return titlebar_event(o, e); } } filter; qApp->installEventFilter(&filter);
    QWidget w; w.setWindowFlags(Qt::FramelessWindowHint); w.setGeometry(100, 100, 400, 300); Bar *b = new Bar(&w); w.show(); QCoreApplication::processEvents();
    const auto send = [&](QWidget *to, QEvent::Type t, const QPoint &p) { QMouseEvent e(t, to->mapFromGlobal(p), w.mapFromGlobal(p), p, t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier); QCoreApplication::sendEvent(to, &e); };
    const auto twice = [&](const QPoint &p) { send(b, QEvent::MouseButtonPress, p); send(b, QEvent::MouseButtonRelease, p); send(b, QEvent::MouseButtonDblClick, p); };
    const auto up = [&](const QPoint &p) { send(b, QEvent::MouseButtonRelease, p); };
    /* there and back: the window is where it was, also when the mouse trembles in the double click */
    twice({ 200, 110 }); up({ 200, 110 }); CHECK(b->restore->isVisible() && w.geometry() == QRect(0, 0, 800, 800));
    twice({ 200, 10 }); send(b, QEvent::MouseMove, { 197, 6 }); up({ 197, 6 }); CHECK(b->max->isVisible() && w.geometry() == QRect(100, 100, 400, 300));
    /* the corner is off the screen that has the pointer: it goes there first, for the button too */
    w.move(-30, -5); twice({ 200, 10 }); up({ 200, 10 }); CHECK(b->restore->isVisible() && b->normal == QRect(0, 0, 400, 300)); b->restore->click();
    w.move(-30, 50); { const QPoint p = b->max->mapToGlobal(QPoint(10, 10)); send(b->max, QEvent::MouseButtonPress, p); send(b->max, QEvent::MouseButtonRelease, p); } CHECK(b->restore->isVisible() && b->normal == QRect(0, 50, 400, 300));
    b->restore->click(); w.move(-30, 50); send(b->max, QEvent::MouseButtonPress, b->max->mapToGlobal(QPoint(10, 10))); send(b->max, QEvent::MouseButtonRelease, { 600, 400 }); CHECK(b->max->isVisible() && w.pos() == QPoint(-30, 50));     /* the click was given up */
    b->max->click();
    /* a maximized window is dragged by its title: a click does nothing; then it is below the pointer at the same part of its width, and follows */
    send(b->title, QEvent::MouseButtonPress, { 80, 10 }); send(b->title, QEvent::MouseMove, { 81, 11 }); CHECK(b->restore->isVisible() && w.width() == 800); send(b->title, QEvent::MouseButtonRelease, { 81, 11 });
    send(b, QEvent::MouseMove, { 200, 200 }); CHECK(b->restore->isVisible());
    send(b, QEvent::MouseButtonPress, { 200, 10 }); send(b, QEvent::MouseMove, { 300, 210 }); CHECK(b->max->isVisible() && w.geometry() == QRect(200, 200, 400, 300));
    send(b, QEvent::MouseMove, { 310, 230 }); CHECK(w.pos() == QPoint(210, 220)); up({ 310, 230 }); send(b, QEvent::MouseMove, { 400, 400 }); CHECK(w.pos() == QPoint(210, 220));
    /* a window of a fixed size has neither button */
    b->max->hide(); twice({ 220, 230 }); up({ 220, 230 }); CHECK(w.geometry() == QRect(210, 220, 400, 300));
    qApp->removeEventFilter(&filter);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    cover[0] = 1;
    setvbuf(stdout, nullptr, _IONBF, 0);
    QDir::setCurrent(QString::fromLocal8Bit(argv[1]));
    g_ini = QDir::currentPath() + "/settings.ini";
    QApplication application(argc, argv);

    /* arrangements */
    Layout l = layout_grid(4, 3);
    CHECK(l.cells.size() == 12 && l.cells[5] == QRect(1, 1, 1, 1));
    layout_join(l, QRect(0, 0, 2, 2)); CHECK(l.cells.size() == 9 && l.cells[0] == QRect(0, 0, 2, 2));
    layout_join(l, QRect(1, 1, 2, 1)); CHECK(l.cells.size() == 7 && l.cells[0] == QRect(0, 0, 3, 2));    /* what is touched comes along */
    CHECK(layout_parse(layout_text(l)).cells == l.cells && layout_text(l).startsWith("4x3 0,0,3,2 3,0,1,1 "));
    CHECK(layout_resized(l, 3, 2).cells == QVector<QRect>{ QRect(0, 0, 3, 2) } && layout_resized(l, 2, 2).cells.size() == 4);
    layout_split(l, QPoint(2, 1)); CHECK(l.cells == layout_grid(4, 3).cells);
    for (const char *bad : { "", "x", "2x1", "2x1 0,0,1,1", "2x1 0,0,2,1 1,0,1,1", "3x1 0,0,2,1 1,0,1,1", "2x1 0,0,3,1", "13x1 0,0,13,1", "2x1 0,0,2", "0x0", "2x1 -1,0,3,1" }) CHECK(layout_parse(bad).cells.isEmpty());
    for (const QSize &s : { QSize(1920, 1000), QSize(1000, 900), QSize(2560, 600) }) {
        const QRect area(QPoint(0, 0), s);
        bool ok = true;
        for (int n = 1; n <= 40; n++) { const QVector<QRect> v = layout_equal(n, area); ok = ok && v.size() == n && pictures(v, area); for (const QRect &r : v) ok = ok && r.size() == v[0].size(); }
        CHECK(ok);
        for (const Preset &p : layout_presets()) { const QVector<QRect> v = layout_place(p.layout, area); CHECK(v.size() == p.large + p.others && pictures(v, area)); }
    }
    { const QVector<QRect> v = layout_equal(5, QRect(0, 0, 1920, 1000)); CHECK(v[0].y() == v[2].y() && v[3].y() > v[2].y() && qAbs(v[3].x() + v[4].right() - 1920) <= 2); }
    { const QVector<QRect> v = layout_equal(2, QRect(0, 0, 1920, 1000)), t = layout_equal(2, QRect(0, 0, 600, 1000)); CHECK(v[0].y() == v[1].y() && v[0].width() > 940 && t[0].x() == t[1].x() && t[0].width() > 580); }
    { const QVector<QRect> v = layout_place(layout_presets()[3].layout, QRect(0, 0, 1920, 1000)); CHECK(v.size() == 8 && v[0].width() > 2.9 * v[1].width()); }
    CHECK(layout_equal(3, QRect(0, 0, 5, 5)).size() == 3);      /* a window that is too small: no crash */

    /* not the app it was made for: nothing is touched */
    CHECK(!view_start());
    const std::initializer_list<BYTE> usual = { 0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC };
    CHECK(put(0x45FF00, usual, a_count) && put(0x460450, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64 }, a_place) && put(0x45C830, usual, a_setMode)
          && put(0x45C770, { 0x55, 0x8B, 0xEC, 0x6A, 0xFE }, a_chosen) && put(0x4900D0, usual, a_box)
          && put(0x45C8C0, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 }, a_turn) && put(0x45FC30, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x60, 0x56 }, a_fill));
    if (fails) { printf("%d checks, %d failed\n", checks, fails); return 1; }
    { BYTE was[16]; memcpy(was, base() + 0x45FF00, 16); CHECK(!view_start() && !memcmp(was, base() + 0x45FF00, 16)); }  /* one byte differs */
    base()[0x45C770 + 4] = 0xFF;
    CHECK(view_start());

    Filter filter; application.installEventFilter(&filter);
    QWidget window; window.resize(1300, 800);
    Ui *u = g = new Ui(&window);
    static_assert(offsetof(Ui, page) == 0x24 && offsetof(Ui, side) == 0x2C && offsetof(Ui, state) == 0x38 && offsetof(Ui, bar) == 0x40 && offsetof(Ui, box) == 0x50
                  && offsetof(Ui, pages) == 0x64 && offsetof(Ui, mode) == 0x7C && offsetof(Ui, all) == 0x80 && offsetof(Ui, blank) == 0x8C && offsetof(Ui, full) == 0x90, "layout");
    u->bar = new QWidget(&window); u->bar->setGeometry(0, 0, 1300, 40); u->top = 40; u->bottom = 60; u->side = 20;
    u->page = new QWidget(&window); u->page->setGeometry(10, 40, 1280, 700); u->pages = u->page;
    QHBoxLayout *line = new QHBoxLayout(u->bar); u->box = new Box("v"); u->box->setObjectName("page_mode_cbx_"); u->box->setFixedSize(32, 32); line->addStretch(); line->addWidget(u->box); line->addWidget(new QLabel("x"));
    const QRect area(0, 0, 1280, 700);
    FakeCell *c[7];
    for (int i = 0; i < 7; i++) { c[i] = new FakeCell(QString(QChar('a' + i)), "n", 2); c[i]->setParent(u->page); u->all << c[i]; }
    window.show(); QCoreApplication::processEvents();
    QToolButton *button = window.findChild<QToolButton *>("layouts_button");
    CHECK(button && !button->isEnabled() && line->indexOf(button) == line->indexOf(u->box) + 1 && button->size() == u->box->size());
    QWidget *pager = window.findChild<QWidget *>("pager"); CHECK(pager && line->indexOf(pager) == line->indexOf(u->box) - 1 && !pager->isVisible()); if (!pager) return 1;
    QLabel *page_text = pager->findChild<QLabel *>("page_text"); QToolButton *back = pager->findChild<QToolButton *>("page_back"), *next = pager->findChild<QToolButton *>("page_next");
    const auto look = [&] { for (int i = 0; i < 30; i++) { QCoreApplication::processEvents(); Sleep(10); } };
    window.hide(); window.show(); CHECK(window.findChildren<QToolButton *>("layouts_button").size() == 1 && window.findChildren<QWidget *>("pager").size() == 1);
    view_menu(QPoint(0, 0));                                    /* nothing to arrange yet */

    /* the app's own views stay as they are */
    u->state = 7; u->room = u->all; u->box->index = 1;
    app<CallInt>(0x45C830)(u, nullptr, 2);
    CHECK(button->isEnabled() && u->mode == 2 && app_placed == 2 && u->shown.size() == 4 && u->box->index == 1);
    /* the pages are named, and can be turned, there too */
    look(); CHECK(pager->isVisible() && page_text->text() == "Page 1 of 2" && !back->isEnabled() && next->isEnabled()); window.grab().save("pager.png");
    next->click(); CHECK(order(u->shown) == "efg" && page_text->text() == "Page 2 of 2" && back->isEnabled() && !next->isEnabled());
    u->state = 3; look(); CHECK(!pager->isVisible()); u->state = 7; back->click(); CHECK(order(u->shown) == "abcd" && page_text->text() == "Page 1 of 2");
    click(3); CHECK(u->mode == 4 && u->shown.size() == 6 && app_placed == 4 && u->stored == 4);

    /* all at once, with rooms and full screen */
    app_placed = 0;
    CHECK(choose("All cameras at once"));
    CHECK(u->mode == 100 && !app_placed && u->shown.size() == 7 && u->blank.isEmpty() && settings().value("view/layout") == "all");
    const auto geometry = [&] { QVector<QRect> v; for (QWidget *w : u->shown + u->blank) v << w->geometry(); return v; };
    CHECK(geometry() == layout_equal(7, area));
    look(); CHECK(!pager->isVisible());                         /* one page */
    for (int n : { 4, 6, 9 }) { CHECK(choose(QString("Same size/%1 cameras").arg(n)) && u->shown.size() == qMin(n, 7) && u->shown.size() + u->blank.size() == n); }
    CHECK(choose("Same size/2 cameras")); look(); CHECK(page_text->text() == "Page 1 of 4"); next->click(); next->click(); next->click(); next->click(); CHECK(order(u->shown) == "g" && page_text->text() == "Page 4 of 4");
    CHECK(choose("All cameras at once"));
    u->room = { c[1], c[3] }; app<CallInt>(0x45C830)(u, nullptr, u->mode); CHECK(u->shown.size() == 2 && geometry() == layout_equal(2, area));
    u->room.clear(); app<CallInt>(0x45C830)(u, nullptr, u->mode); CHECK(u->blank.size() == 1);
    u->room = u->all; app<CallInt>(0x45C830)(u, nullptr, u->mode);
    full(true, c[4]); CHECK(u->mode == 1 && u->shown == QList<QWidget *>{ c[4] } && app_placed == 1);
    CHECK(choose("Same size/3 cameras") && u->mode == 1);       /* waits for the end of full screen */
    full(false); CHECK(u->mode == 100 && u->shown.size() == 3 && u->shown.contains(c[4]) && number(u) == 1);
    turn(1); CHECK(order(u->shown) == "abc"); turn(4); turn(0); CHECK(order(u->shown) == "abc"); turn(2); CHECK(order(u->shown) == "def");
    turn(3); CHECK(u->shown.size() == 1 && u->blank.size() == 2 && geometry() == layout_equal(3, area));   /* the last page */
    turn(1);
    /* every view of the app can be chosen again, also the one from before */
    click(1); turn(2); CHECK(order(u->shown) == "efg"); turn(1); click(3); CHECK(u->mode == 4 && app_placed == 4 && settings().value("view/layout").toString().isEmpty());
    CHECK(choose("Ready-made/1 large, 4 small")); CHECK(u->mode == 100 && u->shown.size() == 5 && geometry() == layout_place(layout_presets()[2].layout, area));
    window.resize(1000, 800); app<Call>(0x460450)(u, nullptr); CHECK(geometry() == layout_place(layout_presets()[2].layout, QRect(0, 0, 980, 700)));
    window.resize(1300, 800); app<Call>(0x460450)(u, nullptr);
    u->mode = 0; app<CallInt>(0x45C830)(u, nullptr, 2); CHECK(u->mode == 100 && u->shown.size() == 5 && u->box->index == 99);   /* as when the app starts */

    /* an arrangement of the user */
    const auto editor = [&](std::function<void(QDialog *)> f) {
        QTimer::singleShot(50, [f] { for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == "layout_editor" && w->isVisible()) { f(static_cast<QDialog *>(w)); w->close(); } });
    };
    editor([&](QDialog *d) {
        QWidget *canvas = d->findChild<QWidget *>("canvas"); QPushButton *save = d->findChild<QPushButton *>("primary");
        CHECK(!save->isEnabled()); d->findChild<QLineEdit *>("name")->setText(" Ev & bah\xC3\xA7" "e "); CHECK(save->isEnabled());
        QSpinBox *columns = d->findChild<QSpinBox *>("columns"); columns->setValue(4);
        const auto at = [&](int x, int y) { return canvas->mapToGlobal(QPoint(canvas->width() * (2 * x + 1) / 8, canvas->height() * (2 * y + 1) / 4)); };
        mouse(canvas, QEvent::MouseButtonPress, at(3, 1)); mouse(canvas, QEvent::MouseMove, at(2, 1)); mouse(canvas, QEvent::MouseButtonRelease, at(2, 0));
        columns->setValue(1); columns->setValue(12); columns->setValue(4);      /* typing 12 passes 1: what was joined stays */
        d->grab().save("editor.png"); save->click();
    });
    CHECK(choose("New layout...")); for (int i = 0; i < 50 && layouts_own().isEmpty(); i++) { QCoreApplication::processEvents(); Sleep(10); }
    CHECK(layouts_own().size() == 1 && layouts_own()[0].first == QString::fromUtf8("Ev & bah\xC3\xA7" "e") && layout_text(layouts_own()[0].second) == "4x2 0,0,1,1 1,0,1,1 2,0,2,2 0,1,1,1 1,1,1,1");
    CHECK(settings().value("view/layout") == "own " + layouts_own()[0].first && u->shown.size() == 5 && u->shown[2]->width() > 1.9 * u->shown[1]->width());
    click(0); CHECK(u->mode == 1); CHECK(choose(QString::fromUtf8("Ev && bah\xC3\xA7" "e")) && u->mode == 100 && u->shown.size() == 5);
    /* saved under another name, it does not stay under the old one */
    editor([&](QDialog *d) { d->findChild<QLineEdit *>("name")->setText("Two"); d->findChild<QPushButton *>("primary")->click(); });
    CHECK(choose("Edit layouts...")); for (int i = 0; i < 50 && layouts_own()[0].first != "Two"; i++) { QCoreApplication::processEvents(); Sleep(10); }
    CHECK(layouts_own().size() == 1 && layouts_own()[0].first == "Two" && settings().value("view/layout") == "own Two" && u->shown.size() == 5);
    /* a name that is taken: asks first */
    NoShow no_show; application.installEventFilter(&no_show);
    const auto taken = [&](const char *reply) { editor([&, reply](QDialog *d) { d->findChild<QComboBox *>()->setCurrentIndex(0); d->findChild<QLineEdit *>("name")->setText("Two");
        QTimer::singleShot(30, [reply] { for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == "ask_replace") for (QPushButton *b : w->findChildren<QPushButton *>()) if (b->text() == reply) { b->click(); return; } CHECK(!"asked"); });
        d->findChild<QPushButton *>("primary")->click(); }); choose("Edit layouts..."); for (int i = 0; i < 30; i++) { QCoreApplication::processEvents(); Sleep(10); } };
    taken("Cancel"); CHECK(layouts_own().size() == 1 && layouts_own()[0].second.cells.size() == 5);
    taken("Replace"); CHECK(layouts_own().size() == 1 && layouts_own()[0].second.cells.size() == 6);
    editor([&](QDialog *d) { CHECK(d->findChild<QComboBox *>()->currentIndex() == 1); for (QPushButton *b : d->findChildren<QPushButton *>()) if (b->text() == "Delete") b->click(); });
    CHECK(choose("Edit layouts...")); for (int i = 0; i < 50 && u->shown.size() != 7; i++) { QCoreApplication::processEvents(); Sleep(10); }
    CHECK(layouts_own().isEmpty() && settings().value("view/layout") == "all" && u->shown.size() == 7);

    /* moving cameras */
    { QFile f("DevicesSort.txt"); f.open(QIODevice::WriteOnly); f.write("a,b,c,d,z,e,f,g"); }
    const QRect first = c[0]->geometry();
    filter.kept = 0; mouse(c[0], QEvent::MouseButtonPress, title(c[0])); mouse(c[0], QEvent::MouseButtonRelease, title(c[0])); CHECK(order(u->all) == "abcdefg" && !filter.kept);
    move(c[0], title(c[2]), false); CHECK(frame() && frame()->isVisible() && frame()->geometry() == QRect(c[2]->mapToGlobal(QPoint(0, 0)), c[2]->size()));
    mouse(c[0], QEvent::MouseButtonRelease, title(c[2]));
    CHECK(order(u->all) == "cbadefg" && order(u->room) == "cbadefg" && order(u->shown) == "cbadefg" && c[2]->geometry() == first && !frame()->isVisible() && filter.kept == 2 && !QApplication::overrideCursor());
    CHECK(file() == "c,b,a,d,e,f,g,z");
    { QPoint p = c[0]->mapToGlobal(QPoint(20, 60)); mouse(c[0], QEvent::MouseButtonPress, p); mouse(c[0], QEvent::MouseMove, title(c[1])); mouse(c[0], QEvent::MouseButtonRelease, title(c[1])); CHECK(order(u->all) == "cbadefg"); }  /* the picture has its own uses */
    move(c[0], title(c[1]), false); { QKeyEvent k(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QCoreApplication::sendEvent(&window, &k); } mouse(c[0], QEvent::MouseButtonRelease, title(c[1])); CHECK(order(u->all) == "cbadefg" && !frame()->isVisible());
    { QWidget popup(c[0], Qt::Popup); popup.setGeometry(QRect(c[0]->mapToGlobal(QPoint(0, -40)), QSize(100, 80))); popup.show();     /* a menu of a camera is not its title */
      for (int y : { 10, 50 }) { const QPoint p = popup.mapToGlobal(QPoint(20, y)); mouse(&popup, QEvent::MouseButtonPress, p); mouse(&popup, QEvent::MouseMove, title(c[1])); mouse(&popup, QEvent::MouseButtonRelease, title(c[1])); CHECK(order(u->all) == "cbadefg"); } }
    move(c[0], QPoint(-500, -500)); CHECK(order(u->all) == "cbadefg");
    /* in a room, on the second page, onto an empty place: the others keep theirs */
    u->room = { c[2], c[0], c[4], c[5], c[6] }; choose("Same size/3 cameras"); turn(2);
    CHECK(order(u->shown) == "fg" && u->blank.size() == 1);
    move(c[5], title(u->blank[0])); CHECK(order(u->room) == "caegf" && order(u->shown) == "gf" && order(u->all) == "cbadegf" && file().startsWith("c,b,a,d,e,g,f,"));
    /* also in the views of the app, which then places them itself */
    click(1); turn(1); app_placed = 0; move(c[2], title(c[0])); CHECK(app_placed == 2 && order(u->shown) == "aceg" && order(u->all) == "abcdegf");
    full(true, c[0]); move(c[0], title(c[0]) + QPoint(50, 0)); CHECK(order(u->all) == "abcdegf"); full(false);
    /* the main window goes away, for example when the user logs out */
    choose("Same size/2 cameras"); look(); CHECK(pager->isVisible());
    delete u; g = nullptr; look(); CHECK(!pager->isVisible()); mouse(&window, QEvent::MouseButtonPress, QPoint(5, 5)); view_menu(QPoint(0, 0));
    titleBar();
    printf("%d checks, %d failed\n", checks, fails);
    fflush(stdout);
    return fails != 0;
}
