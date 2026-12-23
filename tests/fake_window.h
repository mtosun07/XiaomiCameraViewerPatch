/* The app's main window as the module sees it: its object, and small functions at the addresses of the app's. */
#ifndef FAKE_WINDOW_H
#define FAKE_WINDOW_H
#include <QFrame>
#include <QLabel>
#include <QList>
#include <QWidget>
#include <windows.h>
#include <cstring>
#include <initializer_list>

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
#endif
