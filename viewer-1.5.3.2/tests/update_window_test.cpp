/* Checks src/update_window.cpp, title bar integration, first-start notice, consent, terms and downloads with a fake network.
 * Usage: update_window_test <empty folder> */
#include "../src/icons.h"
#include "../src/library.h"
#include "../src/open_file.h"
#include "../src/text.h"
#include "../src/titlebar.h"
#include "../src/update_info.h"
#include "../src/updates.h"
#include "../src/update_window.h"
#include "sign.h"
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QHelpEvent>
#include <QToolButton>
#include <QToolTip>
#include <QTranslator>
#include <cstdio>
#include <string>

static int fails, checks;
#define CHECK(...) do { checks++; if (!(__VA_ARGS__)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
#define U(s) QString::fromUtf8(s)

unsigned dl_cameras(dl_camera *, unsigned) { return 0; }
unsigned dl_clips(const char *, dl_clip *, unsigned) { return 0; }
unsigned dl_jobs(dl_job *, unsigned) { return 0; }
int dl_paused() { return 0; }
void dl_cancel(unsigned) {}
void dl_forget(const char *, DWORD, unsigned) {}
int dl_move(unsigned, const WCHAR *) { return 1; }
unsigned dl_add(const char *, dl_clip, const WCHAR *, int, int) { return 0; }

/* ---- fake network (counts every request) ---- */

struct NetCall { Net::Done done; Net::Progress progress; };
static QSharedPointer<NetCall> g_call;
static QVector<Net::Request> g_asked;
static std::function<void()> g_release;
static bool g_cancelled;

bool Net::get(const Request &r, const Done &done, const Progress &progress)
{
    if (busy() || m_stopped) return false;
    m_call = g_call = QSharedPointer<NetCall>(new NetCall{ done, progress });
    g_asked << r;
    g_cancelled = false;
    g_release = [this] { m_call.reset(); };
    return true;
}
void Net::cancel() { if (m_call) g_cancelled = true; }
void Net::stop() { m_stopped = true; m_call.reset(); g_call.reset(); }

static bool answer(Net::Error e, const QByteArray &body = QByteArray(), int status = 0)
{
    if (!g_call) return false;
    const QSharedPointer<NetCall> c = g_call;
    g_call.reset();
    g_release();
    Net::Answer a;
    a.error = e;
    a.body = body;
    a.status = status ? status : e == Net::None ? 200 : 0;
    c->done(a);
    return true;
}

/* ---- helpers ---- */

class AppTexts : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *s, const char *, int) const override
    {
        return strcmp(s, "Cancel") ? QString() : chinese ? U("\xE5\x8F\x96\xE6\xB6\x88") : QString("Cancel");
    }
    bool chinese = false;
};
static AppTexts g_texts;

static void setLang(const char *l)
{
    text_set_turkish(*l == 't');
    g_texts.chinese = *l == 'z';
    QCoreApplication::installTranslator(&g_texts);
    QCoreApplication::processEvents();
}

template <class F> static bool wait(F f, int ms = 60000)
{
    QElapsedTimer t; t.start();
    while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(5); }
    return f();
}
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(10); QCoreApplication::processEvents(); } }
static void tick() { pause(120); }

static TestKey &key() { static TestKey k; return k; }
static const UpdateSource &testSource()
{
    static const UpdateSource s = [] {
        UpdateSource x = UpdateSource::from(text_file(GetModuleHandleW(nullptr), L"UPDATE"));
        x.keys = { { 1, key().point } };
        return x;
    }();
    return s;
}

static const QByteArray WHEN = "2026-12-30T18:00:00Z";
static QDateTime g_now(QDate(2026, 12, 31), QTime(12, 0), Qt::UTC);
static const QByteArray PKG_DATA = "PK" + QByteArray(12001, 'a') + "end";
static const QByteArray PKG_SHA = update_sha256(PKG_DATA).toHex().toUpper();
static const QByteArray MOD_SHA = QByteArray(32, '\x2D').toHex().toUpper();

static QByteArray makeEntry(const QByteArray &viewer, const QByteArray &patch, const QByteArray &more = QByteArray())
{
    return "{\"viewer\": \"" + viewer + "\", \"patch\": \"" + patch + "\", \"size\": " + QByteArray::number(PKG_DATA.size())
        + ", \"sha256\": \"" + PKG_SHA + "\", \"module\": \"" + MOD_SHA + '"' + more + '}';
}

static QByteArray signedInfo(const QByteArray &entries, const QByteArray &date = WHEN, const QByteArray &format = "1")
{
    return key().file("{\n  \"product\": \"XiaomiCameraViewerPatch\",\n  \"format\": " + format + ",\n  \"date\": \"" + date + "\",\n  \"viewers\": [" + entries + "]\n}\n");
}

static void fresh()
{
    settings().clear();
    g_asked.clear();
    g_call.reset();
    g_cancelled = false;
    g_now = QDateTime(QDate(2026, 12, 31), QTime(12, 0), Qt::UTC);
}

static QString ini(const char *k) { return settings().value(QString("update/") + k).toString(); }

static QLabel *label(QWidget *w, const char *name) { return w->findChild<QLabel *>(name); }
static QString visibleText(QWidget *w, const char *name) { QLabel *l = label(w, name); return l && l->isVisible() ? l->text() : QString(); }
static QPushButton *btn(QWidget *w, const char *name) { return w->findChild<QPushButton *>(name); }
static QCheckBox *box(QWidget *w) { return w->findChild<QCheckBox *>("accept_box"); }
static QComboBox *oftenBox(QWidget *w) { return w->findChild<QComboBox *>("often"); }

/* Verifies that every visible label, button and combo box fits without clipping or horizontal overflow. */
static void fits(QWidget *w, const QString &tag)
{
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    for (QWidget *x : w->findChildren<QWidget *>()) {
        if (!x->isVisible()) continue;
        const QLabel *l = qobject_cast<QLabel *>(x);
        if (l && l->text().isEmpty()) continue;
        const bool ok = l && l->wordWrap()
            ? l->height() >= l->heightForWidth(l->width()) && l->width() >= l->fontMetrics().horizontalAdvance("MMMM")
            : l || qobject_cast<QAbstractButton *>(x) || qobject_cast<QComboBox *>(x)
                ? x->width() >= x->sizeHint().width()
                : true;
        if (!ok) printf("FITS %s: %s (%s) \"%s\" %dx%d hint %dx%d hfw %d\n",
            tag.toUtf8().constData(), x->metaObject()->className(), x->objectName().toUtf8().constData(),
            l ? l->text().toUtf8().constData() : "", x->width(), x->height(), x->sizeHint().width(), x->sizeHint().height(),
            l ? l->heightForWidth(l->width()) : 0);
        CHECK(ok);
    }
    if (const QScrollArea *area = w->findChild<QScrollArea *>()) {
        if (area->widget()->width() > area->viewport()->width())
            printf("FITS %s: scroll page %d > viewport %d\n", tag.toUtf8().constData(), area->widget()->width(), area->viewport()->width());
        CHECK(area->widget()->width() <= area->viewport()->width());
    }
}

/* The window is as high as what it shows: nothing to scroll, and no empty space in the middle. */
static void asHighAsNeeded(QWidget *w, const QString &tag)
{
    tick(); QCoreApplication::processEvents();
    const QScrollArea *area = w->findChild<QScrollArea *>();
    int end = 0;
    for (const QWidget *x : area->widget()->findChildren<QWidget *>()) if (x->isVisible()) end = qMax(end, x->mapTo(area->widget(), QPoint(0, x->height())).y());
    const bool ok = area->widget()->height() <= area->viewport()->height() && area->viewport()->height() - end <= 4;
    if (!ok) printf("HEIGHT %s: window %d, viewport %d, page %d, used %d\n", tag.toUtf8().constData(), w->height(), area->viewport()->height(), area->widget()->height(), end);
    CHECK(ok);
}

/* How often a widget is asked to arrange itself again while nothing changes. */
class Requests : public QObject {
public:
    explicit Requests(QWidget *w) { w->installEventFilter(this); }
    int count = 0;
protected:
    bool eventFilter(QObject *, QEvent *e) override { count += e->type() == QEvent::LayoutRequest; return false; }
};

/* Fake main window with a title bar shaped like Viewer's. */
struct FakeMain {
    QWidget win;
    QWidget *bar;
    QHBoxLayout *line;
    QLabel *user;
    QToolButton *allBtn, *recBtn;
    QLabel *views;

    FakeMain()
    {
        win.resize(1100, 700);
        bar = new QWidget(&win);
        bar->setGeometry(0, 0, 1100, 40);
        line = new QHBoxLayout(bar);
        line->setContentsMargins(8, 4, 8, 4);
        line->setSpacing(6);
        QLabel *logo = new QLabel("Xiaomi Camera Viewer", bar);
        logo->setFixedWidth(160);
        line->addWidget(logo);
        line->addStretch();
        user = new QLabel("Somebody Else", bar);
        user->setObjectName("user_name_");
        user->setToolTip("Somebody Else");
        user->setFixedWidth(100);
        line->addWidget(user);
        allBtn = new QToolButton(bar);
        allBtn->setObjectName("all_cameras_button");
        allBtn->setIcon(picture_icon(CameraPicture, 1));
        titlebar_button(allBtn, U("T\xC3\xBCm kameralar"), QChar(0x25BE));
        allBtn->setFixedHeight(26);
        line->addWidget(allBtn);
        recBtn = new QToolButton(bar);
        recBtn->setObjectName("recordings_button");
        recBtn->setIcon(picture_icon(CardPicture, 1));
        titlebar_button(recBtn, U("SD kart kay\xC4\xB1tlar\xC4\xB1"));
        recBtn->setFixedHeight(26);
        line->addWidget(recBtn);
        views = new QLabel("v", bar);
        views->setObjectName("page_mode_cbx_");
        views->setFixedWidth(30);
        line->addWidget(views);
        QLabel *sys = new QLabel("- o x", bar);
        sys->setFixedWidth(90);
        line->addWidget(sys);
    }

    bool apart() const
    {
        QRect before;
        for (int i = 0; i < line->count(); i++) {
            if (QWidget *w = line->itemAt(i)->widget()) {
                if (w->isVisible() && w->width() > 0) {
                    if (before.isValid() && w->x() <= before.right()) return false;
                    before = w->geometry();
                }
            }
        }
        return true;
    }
};

/* ---- 1. first-start notice & zero requests until answered ---- */

static void testFirstNotice()
{
    setLang("tr");

    /* Row 6: viewer closes without answering -> 0 requests, asked empty, shown again on next start. */
    fresh();
    {
        FakeMain m;
        Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> win;
        UpdateBar bar(&u, [&](bool) { if (!win) win = update_window(&u); win->show(); }, nullptr);
        m.win.show();
        bar.attach(m.views);
        u.shown(g_now);
        bar.sync(win);
        CHECK(bar.firstNotice() && bar.firstNotice()->isVisible() && !bar.firstNotice()->isActiveWindow());
        CHECK(!bar.button());                                   /* no update available -> button not created */
        for (const char *l : { "en", "zh", "tr" }) { setLang(l); fits(bar.firstNotice(), QString("notice-%1").arg(l)); }
        /* Simulate 3 days passing without answering: ZERO network requests. */
        for (int i = 1; i <= 300; i++) { u.step(g_now.addSecs(i * 600)); bar.sync(win); }
        CHECK(g_asked.isEmpty() && ini("asked").isEmpty());
    }

    /* Row 1: clicking OK writes asked=1, hides notice, allows request after 15s. */
    {
        FakeMain m;
        Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
        UpdateBar bar(&u, [](bool) {}, nullptr);
        m.win.show(); bar.attach(m.views); u.shown(g_now); bar.sync();
        CHECK(bar.firstNotice() && bar.firstNotice()->isVisible());
        btn(bar.firstNotice(), "primary")->click();
        CHECK(!bar.firstNotice()->isVisible() && ini("asked") == "1");
        u.step(g_now.addSecs(14)); CHECK(g_asked.isEmpty());
        u.step(g_now.addSecs(15)); CHECK(g_asked.size() == 1);
        answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.4.0")));
    }

    /* Row 2 & 4: "Change how often" opens window, closing without picking writes nothing, 0 requests. */
    fresh();
    {
        FakeMain m;
        Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> win;
        UpdateBar *bp = nullptr;
        UpdateBar bar(&u, [&](bool) { bp->hideFirstNotice(); if (!win) win = update_window(&u); win->show(); }, nullptr);
        bp = &bar;
        m.win.show(); bar.attach(m.views); u.shown(g_now); bar.sync(win);
        CHECK(bar.firstNotice() && bar.firstNotice()->isVisible());
        btn(bar.firstNotice(), "change_often")->click();
        CHECK(!bar.firstNotice()->isVisible() && win && win->isVisible() && ini("asked").isEmpty());
        u.step(g_now.addSecs(3600)); CHECK(g_asked.isEmpty());
        win->close(); QCoreApplication::processEvents();
        CHECK(ini("asked").isEmpty());
        u.step(g_now.addSecs(7200)); CHECK(g_asked.isEmpty());
        delete win.data();
    }

    /* Row 3: choosing frequency (including Off) and closing writes asked=1 via windowClosed(). */
    {
        FakeMain m;
        Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> win;
        UpdateBar *bp = nullptr;
        UpdateBar bar(&u, [&](bool) { bp->hideFirstNotice(); if (!win) win = update_window(&u); win->show(); }, nullptr);
        bp = &bar;
        m.win.show(); bar.attach(m.views); u.shown(g_now); bar.sync(win);
        btn(bar.firstNotice(), "change_often")->click();
        CHECK(win && win->isVisible());
        /* Choosing Daily keeps asked empty until window closes. */
        oftenBox(win)->setCurrentIndex(Updates::Daily);
        emit oftenBox(win)->activated(Updates::Daily);
        CHECK(ini("asked").isEmpty() && ini("check") == "daily");
        u.step(g_now.addSecs(3600)); CHECK(g_asked.isEmpty());
        win->close(); QCoreApplication::processEvents();
        CHECK(ini("asked") == "1");
        u.step(g_now.addSecs(3600)); CHECK(g_asked.size() == 1);
        answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.4.0")));
        delete win.data();
    }
    fresh();
    {
        FakeMain m;
        Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> win;
        UpdateBar *bp = nullptr;
        UpdateBar bar(&u, [&](bool) { bp->hideFirstNotice(); if (!win) win = update_window(&u); win->show(); }, nullptr);
        bp = &bar;
        m.win.show(); bar.attach(m.views); u.shown(g_now); bar.sync(win);
        btn(bar.firstNotice(), "change_often")->click();
        oftenBox(win)->setCurrentIndex(Updates::Off);
        emit oftenBox(win)->activated(Updates::Off);
        win->close(); QCoreApplication::processEvents();
        CHECK(ini("asked") == "1" && ini("check") == "off");
        u.step(g_now.addDays(10)); CHECK(g_asked.isEmpty());
        delete win.data();
    }

    /* Row 5: "Check now" writes asked=1 and sends request immediately, even when Off. */
    fresh();
    settings().setValue("update/check", "off");
    {
        Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QWidget *w = update_window(&u); w->show(); tick();
        CHECK(!u.noticeNeeded());
        btn(w, "check_now")->click();
        CHECK(g_asked.size() == 1 && ini("asked") == "1" && !btn(w, "check_now")->isEnabled());
        CHECK(visibleText(w, "status") == "Denetleniyor...");
        answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.4.0"))); tick();
        CHECK(visibleText(w, "status") == U("Yama g\xC3\xBCncel") && btn(w, "check_now")->isEnabled());
        delete w;
    }
}

/* ---- 2. title bar button, 8s toast, checking on a click & narrow title bar ---- */

static void testTitleBarAndToast()
{
    setLang("tr");
    fresh();
    settings().setValue("update/asked", "1");

    FakeMain m;
    Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
    QPointer<QWidget> win;
    const auto open = [&](bool fromButton) {
        if (!win) win = update_window(&u);
        win->show();
        if (fromButton) u.pressed(g_now);
    };
    UpdateBar bar(&u, open, nullptr);
    m.win.show(); bar.attach(m.views); u.shown(g_now); bar.sync(win);
    CHECK(!bar.button());

    /* Background check finds a new patch -> button appears left of all_cameras_button, 8s toast appears once. */
    u.step(g_now.addSecs(15));
    CHECK(g_asked.size() == 1);
    answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.0")));
    bar.sync(win);
    CHECK(bar.button() && bar.button()->isVisible());
    CHECK(m.line->indexOf(bar.button()) < m.line->indexOf(m.allBtn));
    CHECK(bar.button()->text() == QString(QChar(0x2193)) + U(" G\xC3\xBCncelleme"));
    CHECK(bar.toast() && bar.toast()->isVisible() && !bar.toast()->isActiveWindow());
    if (bar.toast()) {
        CHECK(qobject_cast<QLabel *>(bar.toast())->text() == U("Yama 1.5.0 \xC3\xA7\xC4\xB1kt\xC4\xB1"));
        CHECK(u.news().isEmpty());                                  /* told() was called */
        CHECK(wait([&] { return !bar.toast()->isVisible(); }, 30000));
        bar.sync(win);
        CHECK(!bar.toast()->isVisible());                           /* shown only once */
    }

    /* Narrow title bar: user_name_ elides, then hides, then all three buttons keep only their pictures, no overlap. */
    for (const char *l : { "tr", "en", "zh" }) {
        setLang(l);
        m.bar->resize(1100, 40); tick();
        const int fullW = m.line->minimumSize().width();
        CHECK(m.apart() && m.user->width() == 100 && bar.button()->text().size() > 1);
        m.bar->resize(fullW - 40, 40); tick();
        CHECK(m.apart() && m.user->width() > 0 && m.user->width() < 100 && m.user->text().endsWith(QChar(0x2026)) && bar.button()->text().size() > 1);
        m.bar->resize(fullW - 110, 40); tick();
        CHECK(m.apart() && m.user->width() == 0 && bar.button()->text() == QString(QChar(0x2193)) && m.allBtn->text() == QString(QChar(0x25BE)) && m.recBtn->text().isEmpty() && m.recBtn->toolButtonStyle() == Qt::ToolButtonIconOnly);
        for (QToolButton *b : { bar.button(), m.allBtn, m.recBtn }) CHECK(b->width() >= b->sizeHint().width() && b->width() < 60);
        /* a picture alone says what it is, and what it said before */
        const auto tip = [&](QToolButton *b) { QToolTip::hideText(); QHelpEvent e(QEvent::ToolTip, { 2, 2 }, { 2, 2 }); QCoreApplication::sendEvent(b, &e); return QToolTip::text(); };
        CHECK(tip(m.recBtn) == U("SD kart kay\xC4\xB1tlar\xC4\xB1")); m.recBtn->setToolTip("<p>Disk dolu</p>"); CHECK(tip(m.recBtn) == U("<p>SD kart kay\xC4\xB1tlar\xC4\xB1</p><p>Disk dolu</p>")); m.recBtn->setToolTip("x < y"); CHECK(tip(m.recBtn) == U("SD kart kay\xC4\xB1tlar\xC4\xB1\nx < y")); m.recBtn->setToolTip(QString());
        { Requests again(m.bar); tick(); CHECK(again.count <= 1); if (again.count > 1) printf("  %d requests\n", again.count); }
        m.bar->resize(1100, 40); tick();
        CHECK(m.apart() && m.user->width() == 100 && bar.button()->text().size() > 1 && m.allBtn->text().size() > 2 && m.recBtn->text().size() > 2 && m.recBtn->toolButtonStyle() == Qt::ToolButtonTextBesideIcon); m.recBtn->setToolTip("Disk"); CHECK(tip(m.recBtn) == "Disk"); m.recBtn->setToolTip(QString()); QToolTip::hideText();
        /* exactly at the place where they fit, and one pixel below: the width was added up right */
        int whole = 1100; while (whole > 300 && bar.button()->text().size() > 1) { m.bar->resize(--whole, 40); QCoreApplication::processEvents(); } CHECK(whole > 300 && m.line->minimumSize().width() < whole); m.bar->resize(whole + 1, 40); tick(); CHECK(bar.button()->text().size() > 1 && m.apart() && m.line->minimumSize().width() == whole + 1); m.bar->resize(1100, 40); tick();
    }
    setLang("tr");

    /* What is new is known already: a click only opens the window. */
    { const int before = g_asked.size(); bar.button()->click(); CHECK(win && win->isVisible() && g_asked.size() == before); win->hide(); }

    /* Update withdrawn -> button removed. */
    u.checkNow(g_now.addSecs(60));
    answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.4.0"), "2026-12-30T19:00:00Z"));
    bar.sync(win);
    CHECK(!bar.button());
    delete win.data();

    /* Next start with told in settings (available() == true, informed() == false): clicking button checks immediately if not Off. */
    fresh();
    settings().setValue("update/asked", "1");
    settings().setValue("update/told", "1.5.3.2-1.5.0");
    {
        FakeMain m2;
        Updates u2(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> w2;
        UpdateBar bar2(&u2, [&](bool fromButton) {
            if (!w2) w2 = update_window(&u2);
            w2->show();
            if (fromButton) u2.pressed(g_now);
        }, nullptr);
        m2.win.show(); bar2.attach(m2.views); u2.shown(g_now); bar2.sync(w2);
        CHECK(u2.available() && !u2.informed() && bar2.button() && g_asked.isEmpty());
        bar2.button()->click();
        CHECK(w2 && w2->isVisible() && g_asked.size() == 1);
        answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.0")));
        delete w2.data();
    }

    /* The notice is there and not answered: the button does not answer it. */
    fresh();
    settings().setValue("update/told", "1.5.3.2-1.5.0");
    {
        FakeMain m2;
        Updates u2(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> w2;
        UpdateBar bar2(&u2, [&](bool fromButton) {
            if (!w2) w2 = update_window(&u2);
            w2->show();
            if (fromButton) u2.pressed(g_now);
        }, nullptr);
        m2.win.show(); bar2.attach(m2.views); u2.shown(g_now); bar2.sync(w2);
        CHECK(bar2.button() && bar2.firstNotice() && bar2.firstNotice()->isVisible());
        bar2.button()->click();
        CHECK(w2 && w2->isVisible() && g_asked.isEmpty() && ini("asked").isEmpty());
        delete w2.data();
    }

    /* Same start when check=off: clicking button opens window, sends NO request, waits for Check now. */
    fresh();
    settings().setValue("update/asked", "1");
    settings().setValue("update/check", "off");
    settings().setValue("update/told", "1.5.3.2-1.5.0");
    {
        FakeMain m2;
        Updates u2(testSource(), nullptr, "1.5.3.2", "1.4.0");
        QPointer<QWidget> w2;
        UpdateBar bar2(&u2, [&](bool fromButton) {
            if (!w2) w2 = update_window(&u2);
            w2->show();
            if (fromButton) u2.pressed(g_now);
        }, nullptr);
        m2.win.show(); bar2.attach(m2.views); u2.shown(g_now); bar2.sync(w2);
        CHECK(u2.available() && !u2.informed() && bar2.button());
        bar2.button()->click();
        CHECK(w2 && w2->isVisible() && g_asked.isEmpty());
        btn(w2, "check_now")->click();
        CHECK(g_asked.size() == 1);
        answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.0")));
        delete w2.data();
    }
}

/* ---- 3. consent, terms (local and remote), download, cancel, two offers, errors & ownDownloads=false ---- */

static void testWindowFlows(const QString &dir)
{
    setLang("tr");
    fresh();
    settings().setValue("update/asked", "1");

    const QByteArray localEn = text_resource(L"TERMS_EN"), localTr = text_resource(L"TERMS_TR"), localZh = text_resource(L"TERMS_ZH");
    const QByteArray notes = ", \"notes\": {\"en\": \"<b>Fix</b> one\", \"tr\": \"<b>Bir</b> d\xC3\xBCzeltme\", \"zh\": \"<b>\xE4\xBF\xAE\xE5\xA4\x8D</b>\"}";
    const QByteArray sameTerms = ", \"terms\": {\"en\": \"" + update_sha256(localEn).toHex().toUpper()
        + "\", \"tr\": \"" + update_sha256(localTr).toHex().toUpper()
        + "\", \"zh\": \"" + update_sha256(localZh).toHex().toUpper() + "\"}";

    Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0");
    QWidget *w = update_window(&u);
    w->show(); QApplication::setActiveWindow(w); tick();
    asHighAsNeeded(w, "nothing"); const int nothing = w->height();
    /* What there is to know about the installed patch is always there, before any check, and nothing is requested for it. */
    const auto about = [&] { return visibleText(w, "about_label").contains("href=\"license\"") && visibleText(w, "about_label").contains("href=\"installed_terms\"") && !visibleText(w, "not_xiaomi").isEmpty(); };
    const auto dialog = [&](const char *link, const char *name) { QString got; QTimer t; QObject::connect(&t, &QTimer::timeout, [&] { for (QWidget *x : QApplication::topLevelWidgets()) if (x->objectName() == name) { t.stop(); got = x->findChild<QPlainTextEdit *>("document_text")->toPlainText(); x->findChild<QPushButton *>("document_close")->click(); } }); t.start(15); emit label(w, "about_label")->linkActivated(link); QCoreApplication::processEvents(); return got; };
    CHECK(w->windowTitle() == U("Yama hakk\xC4\xB1nda ve g\xC3\xBCncellemeler") && about() && visibleText(w, "project_page") == U("Proje sayfas\xC4\xB1: https://github.com/mtosun07/XiaomiCameraViewerPatch"));
    CHECK(dialog("license", "license_dialog").contains("MIT License") && dialog("installed_terms", "terms_dialog") == QString::fromUtf8(localTr).replace("\r\n", "\n")); setLang("en"); tick(); CHECK(dialog("installed_terms", "terms_dialog") == QString::fromUtf8(localEn) && g_asked.isEmpty()); setLang("tr"); tick();

    /* Single offer: no radio buttons, notes shown as plain text (literal <b>), checkbox required for download. */
    u.checkNow(g_now);
    answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.0", sameTerms + notes)));
    tick();
    CHECK(visibleText(w, "installed") == U("Kurulu yama: 1.4.0 (Viewer 1.5.3.2 i\xC3\xA7in)"));
    CHECK(visibleText(w, "offer_title_0") == U("Yeni s\xC3\xBCr\xC3\xBCm: 1.5.0 (Viewer 1.5.3.2 i\xC3\xA7in)"));
    CHECK(!w->findChild<QRadioButton *>("offer_radio_0")->isVisible());
    asHighAsNeeded(w, "single"); CHECK(w->height() > nothing);
    { const int own = w->height() + 90; w->resize(w->width(), own); u.setOften(u.often()); tick(); CHECK(w->height() == own); }      /* the user made it higher, and nothing new is shown */
    CHECK(visibleText(w, "offer_notes_0") == U("Yeni: <b>Bir</b> d\xC3\xBCzeltme"));
    CHECK(label(w, "offer_notes_0")->textFormat() == Qt::PlainText);
    CHECK(box(w)->isEnabled() && !box(w)->isChecked() && !btn(w, "primary")->isEnabled());
    CHECK(g_asked.size() == 1);                                 /* embedded terms hash matched -> no remote fetch */

    /* Clicking download without checking does nothing. */
    btn(w, "primary")->click();
    CHECK(g_asked.size() == 1 && u.download().state == Updates::NothingSaved);

    /* License & Terms links open modal plain-text dialogs with the embedded files. */
    const auto checkDialog = [&](const char *link, const char *dlgName, const QString &mustContain) {
        QString got;
        QTimer t;
        QObject::connect(&t, &QTimer::timeout, [&] {
            for (QWidget *x : QApplication::topLevelWidgets()) if (x->objectName() == dlgName) {
                t.stop();
                got = x->findChild<QPlainTextEdit *>("document_text")->toPlainText();
                x->findChild<QPushButton *>("document_close")->click();
            }
        });
        t.start(15);
        emit label(w, "accept_label")->linkActivated(link);
        QCoreApplication::processEvents();
        CHECK(got.contains(mustContain));
    };
    checkDialog("license", "license_dialog", "MIT License");
    checkDialog("terms", "terms_dialog", U("Kullan\xC4\xB1" "c\xC4\xB1 S\xC3\xB6zle\xC5\x9Fmesi"));

    /* Checking enables download; hiding and reopening clears the checkbox. */
    box(w)->setChecked(true);
    CHECK(btn(w, "primary")->isEnabled());
    w->hide(); w->show(); tick();
    CHECK(!box(w)->isChecked() && !btn(w, "primary")->isEnabled());

    /* Check all 3 languages fit at minimum width (560) and default width (600). */
    for (const char *l : { "tr", "en", "zh" }) {
        setLang(l); tick();
        for (int width : { w->minimumWidth(), 600 }) { w->resize(width, 480); fits(w, QString("single-%1-%2").arg(l).arg(width)); }
    }
    setLang("tr"); tick();

    /* Two offers: radio buttons shown, switching radio unchecks consent box. */
    u.checkNow(g_now.addSecs(10));
    answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.0", sameTerms + notes) + "," + makeEntry("1.6.0.0", "1.0.0", sameTerms)));
    tick();
    QRadioButton *r0 = w->findChild<QRadioButton *>("offer_radio_0"), *r1 = w->findChild<QRadioButton *>("offer_radio_1");
    CHECK(r0->isVisible() && r1->isVisible() && r0->isChecked() && !r1->isChecked());
    CHECK(r0->text() == U("Yeni s\xC3\xBCr\xC3\xBCm: 1.5.0 (Viewer 1.5.3.2 i\xC3\xA7in)") && r1->text() == U("Yeni s\xC3\xBCr\xC3\xBCm: 1.0.0 (Viewer 1.6.0.0 i\xC3\xA7in)"));
    for (const char *l : { "en", "zh", "tr" }) { setLang(l); asHighAsNeeded(w, QString("two-%1").arg(l)); }
    CHECK(!visibleText(w, "offer_newer_0").isEmpty() == false && !visibleText(w, "offer_newer_1").isEmpty());
    box(w)->setChecked(true); CHECK(btn(w, "primary")->isEnabled());
    r1->click(); tick();
    CHECK(r1->isChecked() && !box(w)->isChecked() && !btn(w, "primary")->isEnabled());
    for (const char *l : { "tr", "en", "zh" }) { setLang(l); tick(); w->resize(560, 520); fits(w, QString("two-%1").arg(l)); }
    setLang("tr"); r0->click(); tick();

    CHECK(about());
    /* Remote updated terms: checkbox disabled while loading and on error, enabled only after hash matches. */
    const QByteArray newTr = "Guncel kullanici sozlesmesi v2\n", newEn = "Updated user agreement v2\n", newZh = "\xE6\x9B\xB4\xE6\x96\xB0\xE5\x8D\x8F\xE8\xAE\xAE\n";
    const QByteArray diffTerms = ", \"terms\": {\"en\": \"" + update_sha256(newEn).toHex().toUpper()
        + "\", \"tr\": \"" + update_sha256(newTr).toHex().toUpper()
        + "\", \"zh\": \"" + update_sha256(newZh).toHex().toUpper() + "\"}";
    g_asked.clear();
    u.checkNow(g_now.addSecs(20));
    answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.1", diffTerms)));
    tick();
    /* Window automatically requested TERMS.tr.md; checkbox must be disabled while loading. */
    CHECK(g_asked.size() == 2 && g_asked.last().address.endsWith("/TERMS.tr.md"));
    CHECK(!box(w)->isEnabled() && !btn(w, "primary")->isEnabled());
    CHECK(visibleText(w, "terms_note") == U("Kullan\xC4\xB1" "c\xC4\xB1 S\xC3\xB6zle\xC5\x9Fmesi okunuyor..."));
    CHECK(!btn(w, "check_now")->isEnabled());                   /* there is one request at a time */
    /* Tampered remote terms -> checkbox stays disabled and error is shown. */
    answer(Net::None, "wrong text"); tick();
    CHECK(btn(w, "check_now")->isEnabled());
    CHECK(!box(w)->isEnabled() && !btn(w, "primary")->isEnabled());
    CHECK(visibleText(w, "terms_note") == U("Kullan\xC4\xB1" "c\xC4\xB1 S\xC3\xB6zle\xC5\x9Fmesi okunamad\xC4\xB1."));
    /* Clicking User Agreement retries; matching bytes enable checkbox and show the new verified text. */
    emit label(w, "accept_label")->linkActivated("terms"); tick();
    CHECK(g_asked.size() == 3 && !box(w)->isEnabled());
    answer(Net::None, newTr); tick();
    CHECK(box(w)->isEnabled() && visibleText(w, "terms_note").isEmpty());
    checkDialog("terms", "terms_dialog", "Guncel kullanici sozlesmesi v2");

    /* The same version with another agreement, one that is known already: what was accepted was not this one. */
    u.checkNow(g_now.addSecs(21)); answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.1", sameTerms))); tick();
    box(w)->setChecked(true); CHECK(btn(w, "primary")->isEnabled());
    u.checkNow(g_now.addSecs(22)); answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.1", diffTerms))); tick();
    CHECK(box(w)->isEnabled() && !box(w)->isChecked() && !btn(w, "primary")->isEnabled());

    /* A closed window reads no agreement. It does when it is opened. */
    {
        const QByteArray later = "Kapaliyken okunmayan sozlesme\n", hash = update_sha256(later).toHex().toUpper();
        w->hide(); g_asked.clear();
        u.checkNow(g_now.addSecs(23)); answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.1", ", \"terms\": {\"en\": \"" + hash + "\", \"tr\": \"" + hash + "\", \"zh\": \"" + hash + "\"}"))); tick();
        setLang("en"); setLang("tr"); tick();
        CHECK(g_asked.size() == 1);
        w->show(); tick();
        CHECK(g_asked.size() == 2 && g_asked.last().address.endsWith("/TERMS.tr.md"));
        answer(Net::None, later); tick(); CHECK(box(w)->isEnabled());
        u.checkNow(g_now.addSecs(24)); answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.1", diffTerms))); tick();
    }

    /* Download with ownDownloads() == false asks folder; cancel starts nothing; choosing folder downloads & verifies. */
    static QString pickedFolder;
    static int askCount = 0;
    static QString shownPackage;
    static bool showOk = true;
    const auto choose = update_choose_folder;
    update_own_downloads = [] { return false; };
    update_choose_folder = [](QWidget *, const QString &) { askCount++; return pickedFolder; };
    update_show_package = [](const QString &p) { shownPackage = p; return showOk; };
    w->hide(); w->show(); tick();
    CHECK(visibleText(w, "folder_hint") == U("Dosyan\xC4\xB1n kaydedilece\xC4\x9Fi yeri siz se\xC3\xA7" "ersiniz. Kurulumu siz ba\xC5\x9Flat\xC4\xB1rs\xC4\xB1n\xC4\xB1z."));
    box(w)->setChecked(true);
    pickedFolder.clear(); askCount = 0;
    btn(w, "primary")->click(); tick();
    CHECK(askCount == 1 && u.download().state == Updates::NothingSaved);

    pickedFolder = dir + "/chosen";
    box(w)->setChecked(true);
    btn(w, "primary")->click(); tick();
    CHECK(askCount == 2 && u.download().state == Updates::Loading);
    CHECK(w->findChild<QWidget *>("loading_box")->isVisible() && !w->findChild<QWidget *>("ready_box")->isVisible());
    g_call->progress(PKG_DATA.size() / 2); tick();
    CHECK(w->findChild<QProgressBar *>("progress")->value() == 50);

    /* Closing window does not cancel the download; Cancel button does. */
    w->hide(); tick();
    CHECK(u.download().state == Updates::Loading && !g_cancelled);
    w->show(); tick();
    btn(w, "cancel_download")->click();
    CHECK(g_cancelled);
    answer(Net::Cancelled); tick();
    CHECK(u.download().state == Updates::SaveCancelled && w->findChild<QWidget *>("ready_box")->isVisible() && !box(w)->isChecked());

    /* Complete download -> shows path, module hash, step, and Open folder button. */
    box(w)->setChecked(true);
    btn(w, "primary")->click(); tick();
    answer(Net::None, PKG_DATA); tick();
    CHECK(u.download().state == Updates::Saved && w->findChild<QWidget *>("saved_box")->isVisible());
    CHECK(visibleText(w, "saved_title") == U("\xC4\xB0ndirildi ve do\xC4\x9Fruland\xC4\xB1"));
    CHECK(visibleText(w, "saved_path").contains("XiaomiCameraViewerPatch-1.5.1-viewer-1.5.3.2.zip"));
    CHECK(visibleText(w, "saved_hash").contains(QString::fromLatin1(MOD_SHA)));
    CHECK(visibleText(w, "saved_step").contains("INSTALL.txt"));
    asHighAsNeeded(w, "saved");
    shownPackage.clear(); showOk = true;
    btn(w, "open_folder")->click();
    CHECK(shownPackage == u.download().file && visibleText(w, "open_error").isEmpty());
    showOk = false;
    btn(w, "open_folder")->click();
    CHECK(visibleText(w, "open_error").contains(QDir::toNativeSeparators(u.download().file)));
    asHighAsNeeded(w, "open-error");
    for (const char *l : { "tr", "en", "zh" }) { setLang(l); tick(); w->resize(560, 480); fits(w, QString("saved-%1").arg(l)); }
    setLang("tr");

    /* Download errors: releases URL ONLY on SaveNoConnection, NEVER on SaveNotExpected or SaveNotSecure. */
    const auto dlErr = [&](Net::Error err, const QByteArray &body = QByteArray()) {
        u.checkNow(g_now.addSecs(30));
        answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.2", sameTerms))); tick();
        box(w)->setChecked(true);
        btn(w, "primary")->click(); tick();
        answer(err, body); tick();
        return visibleText(w, "download_error");
    };
    const QString rel = testSource().releases;
    CHECK(dlErr(Net::NoConnection).contains(rel));
    CHECK(!dlErr(Net::NotSecure).contains(rel) && visibleText(w, "download_error").contains(U("G\xC3\xBCvenli ba\xC4\x9Flant\xC4\xB1")));
    CHECK(!dlErr(Net::None, "bad zip").contains(rel) && visibleText(w, "download_error").contains(U("Elle de indirmeyin")));
    CHECK(visibleText(w, "project_page").isEmpty() && about());      /* no address beside that */
    /* The address does not come back with the next check while that is still there. */
    u.checkNow(g_now.addSecs(31)); answer(Net::NoConnection); tick();
    CHECK(visibleText(w, "download_error").contains(U("Elle de indirmeyin")) && !visibleText(w, "status").isEmpty() && !visibleText(w, "status").contains(rel));
    pickedFolder = dir + "/not-a-dir"; { QFile f(pickedFolder); f.open(QIODevice::WriteOnly); f.write("x"); }
    CHECK(!dlErr(Net::None, PKG_DATA).contains(rel) && visibleText(w, "download_error").contains(QDir::toNativeSeparators(pickedFolder)));

    /* Check errors: NotVerified clears offers and NEVER shows releases URL; NewFormat and NoConnection show releases URL. */
    u.checkNow(g_now.addSecs(40)); answer(Net::NoConnection); tick();
    CHECK(visibleText(w, "status").contains(rel));
    u.checkNow(g_now.addSecs(41)); answer(Net::NotSecure); tick();
    CHECK(!visibleText(w, "status").contains(rel) && visibleText(w, "status").contains(U("G\xC3\xBCvenli")));
    u.checkNow(g_now.addSecs(42)); answer(Net::None, key().file(QByteArray("{}"))); tick();
    CHECK(!visibleText(w, "status").contains(rel) && visibleText(w, "status") == U("S\xC3\xBCr\xC3\xBCm bilgisi okunamad\xC4\xB1"));
    u.checkNow(g_now.addSecs(43)); answer(Net::None, signedInfo(QByteArray(), WHEN, "2")); tick();
    CHECK(visibleText(w, "status").contains(rel));
    u.checkNow(g_now.addSecs(44)); answer(Net::None, signedInfo(QByteArray(), "2026-12-29T00:00:00Z")); tick();
    CHECK(!visibleText(w, "status").contains(rel) && visibleText(w, "status").contains("eski"));
    /* NotVerified: must clear previously offered updates and never link to releases. */
    u.checkNow(g_now.addSecs(45)); answer(Net::None, "bad signature\n\n{}"); tick();
    CHECK(!visibleText(w, "status").contains(rel) && visibleText(w, "status").contains(U("Elle de indirmeyin")));
    CHECK(!w->findChild<QWidget *>("offers")->isVisible() && !w->findChild<QWidget *>("ready_box")->isVisible());
    CHECK(visibleText(w, "project_page").isEmpty() && about());
    for (const char *l : { "tr", "en", "zh" }) { setLang(l); tick(); w->resize(560, 480); fits(w, QString("notverified-%1").arg(l)); }
    setLang("tr");

    /* Not listed Viewer version. */
    u.checkNow(g_now.addSecs(46)); answer(Net::None, signedInfo(QByteArray())); tick();
    CHECK(visibleText(w, "status") == U("Uygulaman\xC4\xB1z\xC4\xB1n s\xC3\xBCr\xC3\xBCm\xC3\xBC i\xC3\xA7in bilgi yok"));
    CHECK(!visibleText(w, "project_page").isEmpty());

    /* Deleting window while a modal dialog (license_dialog) is open does not crash (Owned). */
    u.checkNow(g_now.addSecs(47)); answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.5.2", sameTerms))); tick();
    QPointer<QWidget> wp(w);
    QTimer::singleShot(20, [&] { delete wp.data(); });
    emit label(w, "accept_label")->linkActivated("license");
    QCoreApplication::processEvents();
    CHECK(wp.isNull());

    /* Restore default hooks. */
    update_own_downloads = Updates::ownDownloads;
    update_choose_folder = choose;
    update_show_package = show_package;
}

/* ---- "Download and install": what the window shows; the files themselves are checked in update_test.cpp ---- */

static void testInstall(const QString &dir)
{
    setLang("tr"); fresh(); settings().setValue("update/asked", "1"); static const std::wstring own = L"Local\\update-window-test-" + std::to_wstring(GetCurrentProcessId()); install_lock = own.c_str();
    const auto put = [](const QString &path, const QByteArray &data) { QFile f(path); CHECK(f.open(QIODevice::WriteOnly) && f.write(data) == data.size()); };
    const auto get = [](const QString &path) { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
    const QString app = dir + "/app"; QDir().mkpath(app); const InstallPlace place = { app + "/Xiaomi Camera Viewer.exe", app + "/libmiss.rec" };
    const QByteArray exe = "MZ patched", data = "MZ" + QByteArray(2000000, 'n'); put(place.exe, exe); put(place.module, "MZ old");
    const QByteArray hash = update_sha256(data).toHex().toUpper(), direct = ", \"direct\": {\"from\": \"1.4.0\", \"size\": " + QByteArray::number(data.size()) + ", \"exe\": \"" + update_sha256(exe).toHex().toUpper() + "\"}";
    const auto info = [&](const QByteArray &more, const QByteArray &also = QByteArray(), const QByteArray &date = WHEN) { return signedInfo(makeEntry("1.5.3.2", "1.5.0", more).replace(MOD_SHA, hash) + also, date); };
    const auto shown = [](QWidget *w, const char *name) { return btn(w, name)->isVisible(); };
    const auto three = [](QWidget *w, const char *tag) { for (const char *l : { "en", "zh", "tr" }) { setLang(l); tick(); asHighAsNeeded(w, QString("%1-%2").arg(tag, l)); w->resize(560, w->height()); fits(w, QString("%1-%2").arg(tag, l)); w->resize(600, w->height()); } };

    Updates u(testSource(), nullptr, "1.5.3.2", "1.4.0"); QWidget *w = update_window(&u); w->show(); QApplication::setActiveWindow(w); tick();
    /* not without the place, or without the field: as before */
    u.checkNow(g_now); answer(Net::None, info(direct)); tick(); CHECK(btn(w, "primary")->text() == U("G\xC3\xBCncellemeyi indir") && !shown(w, "only_download"));
    u.setPlace(place); u.checkNow(g_now); answer(Net::None, info(QByteArray())); tick(); CHECK(btn(w, "primary")->text() == U("G\xC3\xBCncellemeyi indir") && !shown(w, "only_download") && visibleText(w, "package_size").startsWith("0,"));
    /* both ways, only with the consent, and with the size of what is read */
    u.checkNow(g_now); answer(Net::None, info(direct)); tick(); CHECK(btn(w, "primary")->text() == U("\xC4\xB0ndir ve kur") && shown(w, "only_download") && !btn(w, "primary")->isEnabled() && !btn(w, "only_download")->isEnabled() && visibleText(w, "package_size") == "1,9 MB");
    three(w, "both"); box(w)->setChecked(true); CHECK(btn(w, "primary")->isEnabled() && btn(w, "only_download")->isEnabled());
    g_asked.clear(); btn(w, "only_download")->click(); CHECK(g_asked.size() == 1 && g_asked[0].address.endsWith(".zip") && !u.download().install); u.cancel(); answer(Net::Cancelled); tick(); CHECK(!box(w)->isChecked());
    /* withdrawn meanwhile: that is said, although nothing is offered any more */
    box(w)->setChecked(true); g_asked.clear(); btn(w, "primary")->click(); tick(); CHECK(g_asked.size() == 1 && g_asked[0].address.endsWith("/updates.txt") && w->findChild<QWidget *>("loading_box")->isVisible());
    answer(Net::None, signedInfo(QByteArray(), "2026-12-30T18:30:00Z")); tick(); CHECK(visibleText(w, "download_error").contains("sunulmuyor") && !w->findChild<QWidget *>("ready_box")->isVisible()); three(w, "withdrawn");
    /* no address of a page beside a file that was not the expected one */
    const QByteArray now = "2026-12-30T19:00:00Z"; u.checkNow(g_now); answer(Net::None, info(direct, QByteArray(), now)); tick(); box(w)->setChecked(true); btn(w, "primary")->click(); answer(Net::None, info(direct, QByteArray(), now)); answer(Net::None, "MZ other"); tick();
    CHECK(visibleText(w, "download_error").contains("Elle de") && !visibleText(w, "download_error").contains("http") && get(place.module) == "MZ old" && shown(w, "primary"));
    /* installed: what to do next, and what if the app does not open; nothing is offered or up to date */
    box(w)->setChecked(true); btn(w, "primary")->click(); answer(Net::None, info(direct, QByteArray(), now)); tick(); g_call->progress(1000000); tick(); CHECK(w->findChild<QProgressBar *>("progress")->value() == 49);
    answer(Net::None, data); tick(); CHECK(get(place.module) == data && visibleText(w, "installed_title") == "Yama 1.5.0 kuruldu" && visibleText(w, "installed_step").contains(U("yeniden a\xC3\xA7")) && visibleText(w, "installed_help").contains(QDir::toNativeSeparators(app)) && visibleText(w, "installed_help").contains("libmiss.rec.old"));
    CHECK(visibleText(w, "installed").contains("1.4.0") && visibleText(w, "status").isEmpty() && visibleText(w, "download_error").isEmpty() && !w->findChild<QWidget *>("ready_box")->isVisible() && !w->findChild<QWidget *>("saved_box")->isVisible() && !u.available()); three(w, "installed");
    /* a later one in the same start can only be downloaded */
    u.checkNow(g_now); answer(Net::None, signedInfo(makeEntry("1.5.3.2", "1.6.0", direct), "2026-12-30T20:00:00Z")); tick(); CHECK(btn(w, "primary")->text() == U("G\xC3\xBCncellemeyi indir") && !shown(w, "only_download") && !visibleText(w, "installed_title").isEmpty());
    box(w)->setChecked(true); btn(w, "primary")->click(); tick(); CHECK(u.download().state == Updates::Loading && !visibleText(w, "installed_title").isEmpty()); btn(w, "cancel_download")->click(); answer(Net::Cancelled); tick();
    /* taken away, and nothing to put back: the user must not close the app */
    QFile::remove(place.module); QFile::remove(place.module + ".old"); u.step(g_now); tick(); CHECK(u.broken() && visibleText(w, "download_error").contains(U("kapatmay\xC4\xB1n")) && visibleText(w, "download_error").contains(QDir::toNativeSeparators(app)) && visibleText(w, "installed_title").isEmpty()); three(w, "broken");
    delete w;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config");
    QApplication app(argc, argv);
    app.setFont(QFont("Tahoma", 8));
    text_init(GetModuleHandleW(nullptr));
    update_now = [] { return g_now; };

    testFirstNotice();
    testTitleBarAndToast();
    testWindowFlows(dir);
    testInstall(dir);

    printf("%d checks, %d failed\n", checks, fails);
    /* The app ends while the notice is there, and its main window is never deleted. */
    fresh(); setLang("tr");
    FakeMain *m = new FakeMain; m->win.show();
    Updates *u = new Updates(testSource(), nullptr, "1.5.3.2", "1.4.0");
    UpdateBar *bar = new UpdateBar(u, [](bool) {}, qApp);
    bar->attach(m->views); u->shown(g_now); bar->sync();
    if (!bar->firstNotice() || !bar->firstNotice()->isVisible()) return 1;
    return fails != 0;
}
