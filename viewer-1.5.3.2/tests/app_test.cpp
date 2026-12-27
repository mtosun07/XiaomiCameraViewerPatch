/* A small program built like the app: it links to libmiss.rec by ordinal, has its own
 * translator and a user menu made in the same steps. Usage: app_test <empty folder> */
#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QProgressBar>
#include <QTimeEdit>
#include <QDateEdit>
#include <QCalendarWidget>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QTranslator>
#include <QTreeView>
#include "fake_cell.h"
#include "low_memory.h"
#include "make_mp4.h"
#include "../src/open_file.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QToolButton>
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <memory>

extern "C" {
int __cdecl x_rpc(int); int __cdecl x_cmd(void *, int);
int __cdecl x_close(void *); void *__cdecl x_open(void **, void *);
int __cdecl x_rdt_send(void *, const void *, unsigned);
void __cdecl x_register(void *, void *, void *, void *, void *, void *, void *, void *, void *);
extern int shell_away; extern WCHAR shell_file[], shell_arguments[];     /* fake_shell.c */
HRESULT WINAPI fake_create(REFCLSID, IUnknown *, DWORD, REFIID, void **);
}
static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
template <class F> static bool wait(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { QCoreApplication::processEvents(); Sleep(10); } return f(); }
/* Also what is late because the computer was busy has happened then. */
static void pause(int ms) { wait([] { return false; }, ms); for (int i = 0; i < 5; i++) { Sleep(20); QCoreApplication::processEvents(); } }

class AppTexts : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *s, const char *, int) const override
    {
        if (!strcmp(s, "QMenuAbout")) return chinese ? QString::fromUtf8("\xE5\x85\xB3\xE4\xBA\x8E") : QString("About");
        if (!strcmp(s, "QMenuManageFiles")) return "Manage Files";
        if (!strcmp(s, "QMenuManageDevices")) return "Manage Devices";
        if (!strcmp(s, "Cancel")) return chinese ? QString::fromUtf8("\xE5\x8F\x96\xE6\xB6\x88") : QString("Cancel");
        return QString();
    }
    bool chinese = false;
};

/* The app's menu: a frameless window without content that holds the two menus. */
class FaceMenu : public QWidget {
public:
    FaceMenu(AppTexts *texts) : m_texts(texts)
    {
        main = make("QMenuMain");
        main->installEventFilter(this);
        main->addSeparator();
        main->addAction(" ")->setCheckable(true);
        for (const char *s : { "QMenuManageFiles", "QMenuManageDevices", "QMenuAbout" }) { main->addSeparator(); main->addAction(QCoreApplication::translate("FaceMenu", s)); }
        resize(main->sizeHint());
        languages = make("QMenuLanguage");
        QActionGroup *group = new QActionGroup(this);
        for (const QString &s : { QString::fromUtf8("\xE4\xB8\xAD\xE6\x96\x87"), QString("English") }) {
            QAction *a = languages->addAction(s);
            connect(a, &QAction::triggered, this, [this, s] {
                switched << s;
                m_texts->chinese = s != "English";
                QCoreApplication::installTranslator(m_texts);
                about_seen = QCoreApplication::translate("FaceMenu", "QMenuAbout");
                label->setText(s + " >");
            });
            a->setCheckable(true); a->setActionGroup(group);
            if (s == "English") a->setChecked(true);
            languages->addSeparator();
        }
        languages->removeAction(languages->actions().last());
        label = new QLabel(main); label->setObjectName("QLabelSelectedLanguage"); label->setText("English >");
        title = new QLabel(main); title->setObjectName("QLabelSelectedLanguage"); title->setText("Dil");
    }
    static QMenu *make(const char *name)
    {
        QMenu *m = new QMenu(nullptr); m->setObjectName(name);
        m->setAttribute(Qt::WA_TranslucentBackground); m->setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        return m;
    }
    bool eventFilter(QObject *o, QEvent *e) override { if (e->type() == QEvent::Leave) leaves++; return QWidget::eventFilter(o, e); }
    QMenu *main, *languages; QLabel *label, *title; QStringList switched; QString about_seen; int leaves = 0;
private:
    AppTexts *m_texts;
};
static QStringList entries(QMenu *m) { QStringList l; for (QAction *a : m->actions()) if (a->isVisible()) l << (a->isSeparator() ? QString("-") : a->text()); return l; }
static QAction *entry(QMenu *m, const QString &text) { for (QAction *a : m->actions()) if (a->text() == text) return a; return nullptr; }
/* A click like the user's, at the place where the entry is drawn. */
static void click(QMenu *m, QAction *a)
{
    const QPoint p = m->actionGeometry(a).center(), g = m->mapToGlobal(p);
    for (QEvent::Type t : { QEvent::MouseMove, QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) {
        QMouseEvent e(t, p, g, t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(m, &e);
    }
}

static volatile LONG app_bytes;
static void __cdecl app_rdt(void *, const BYTE *, int n, void *) { InterlockedExchangeAdd(&app_bytes, n); }

/* x_open reads the camera name through the frame of its caller at a fixed place in the EXE.
   This array covers that place, and the same instructions are put there. */
static BYTE cover[0x200000];
typedef void *(__cdecl *caller_fn)(void *client, void **dev);
static caller_fn make_caller()
{
    BYTE *at = reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr)) + 0xC3820;
    static const BYTE before[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0x8B, 0x45, 0x08, 0x89, 0x45, 0xF0, 0x6A, 0x00, 0xFF, 0x75, 0x0C, 0xE8 };
    static const BYTE after[] = { 0x83, 0xC4, 0x08, 0xC9, 0xC3 };
    if (at - 22 < cover || at + 16 > cover + sizeof cover) return nullptr;
    DWORD old; VirtualProtect(at - 22, 64, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at - 22, before, sizeof before);
    const int rel = int(reinterpret_cast<BYTE *>(x_open) - at);
    memcpy(at - 4, &rel, 4); memcpy(at, after, sizeof after);
    return reinterpret_cast<caller_fn>(at - 22);
}

/* In place of functions of Windows that the module calls. */
static bool replace(const char *name, void *fn, const char *module = "libmiss.rec")
{
    BYTE *m = reinterpret_cast<BYTE *>(GetModuleHandleA(module));
    const IMAGE_NT_HEADERS *h = reinterpret_cast<IMAGE_NT_HEADERS *>(m + reinterpret_cast<IMAGE_DOS_HEADER *>(m)->e_lfanew);
    for (IMAGE_IMPORT_DESCRIPTOR *d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(m + h->OptionalHeader.DataDirectory[1].VirtualAddress); d->Name; d++) {
        IMAGE_THUNK_DATA *n = reinterpret_cast<IMAGE_THUNK_DATA *>(m + d->OriginalFirstThunk), *f = reinterpret_cast<IMAGE_THUNK_DATA *>(m + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, f++) {
            if (IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) || strcmp(reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(m + n->u1.AddressOfData)->Name, name)) continue;
            DWORD old; VirtualProtect(f, sizeof *f, PAGE_READWRITE, &old); f->u1.Function = reinterpret_cast<DWORD>(fn); VirtualProtect(f, sizeof *f, old, &old);
            return true;
        }
    }
    return false;
}
static UINT delete_flags; static QStringList deleted;
static int WINAPI fake_delete(SHFILEOPSTRUCTW *op)
{
    delete_flags = op->fFlags;
    for (const wchar_t *p = op->pFrom; *p; p += wcslen(p) + 1) { deleted << QString::fromWCharArray(p); if (!DeleteFileW(p)) return 1; }
    return op->wFunc != FO_DELETE;
}
/* A card that is really in this computer is not touched. */
static UINT WINAPI fake_drive(LPCWSTR) { return DRIVE_FIXED; }
static EXECUTION_STATE awake = ES_CONTINUOUS;
static EXECUTION_STATE WINAPI fake_awake(EXECUTION_STATE s) { awake = s; return ES_CONTINUOUS; }

/* What the Explorer is asked for. No window opens on this computer. */
static void inExplorer(const QString &dir)
{
    const auto started = [] { const QStringList l = { QString::fromWCharArray(shell_file), QString::fromWCharArray(shell_arguments) }; shell_file[0] = shell_arguments[0] = 0; return l; };
    const QStringList nothing = { "", "" };
    const auto touch = [](const QString &n) { QDir().mkpath(QFileInfo(n).path()); QFile f(n); CHECK(f.open(QIODevice::WriteOnly)); };
    wchar_t windows[MAX_PATH]; GetWindowsDirectoryW(windows, MAX_PATH); const QString explorer = QString::fromWCharArray(windows) + "\\explorer.exe";
    const QString video = dir + QString::fromUtf8("/shell/Kap\xC4\xB1, arka  bah\xC3\xA7" "e/a.mp4"), text = dir + "/shell/a.txt", native = QDir::toNativeSeparators(video); touch(video); touch(text);
    CHECK(show_in_folder(video) && started() == QStringList({ explorer, "/select,\"" + native + '"' }));      /* one path, with its comma and spaces */
    CHECK(open_file(video) && started() == QStringList({ native, "" }) && open_file(dir + "/shell") && started() == QStringList({ QDir::toNativeSeparators(dir + "/shell"), "" }));
    CHECK(!show_in_folder(text) && !show_in_folder(dir + "/shell") && !show_in_folder(dir + "/shell/none.mp4") && !open_file(text) && started() == nothing);
    /* the last length that the Explorer takes, and one more: it would show another folder */
    const QString base = QDir::toNativeSeparators(dir + "/shell/"); const int rest = MAX_PATH - 1 - base.size() - 5; CHECK(rest > 20); if (rest <= 20) return;
    const QString folder = dir + "/shell/" + QString(rest / 2, 'd') + '/', fits = folder + QString(rest - rest / 2, 'n') + ".mp4", longer = folder + QString(rest - rest / 2 + 1, 'n') + ".mp4"; CHECK(fits.size() == MAX_PATH - 1);
    touch(fits); touch(longer); CHECK(QFileInfo(longer).isFile() && show_in_folder(fits) && started()[1].size() == 9 + MAX_PATH && !show_in_folder(longer) && started() == nothing);
    /* the package of a new version, and nothing else that way */
    const QString package = dir + "/shell/XiaomiCameraViewerPatch-1.4.0-viewer-1.5.3.2/XiaomiCameraViewerPatch-1.4.0-viewer-1.5.3.2.zip"; touch(package);
    CHECK(show_package(package) && started() == QStringList({ explorer, "/select,\"" + QDir::toNativeSeparators(package) + '"' }));
    for (const char *other : { "/shell/other.zip", "/shell/XiaomiCameraViewerPatch-1.4.0.exe", "/shell/XiaomiCameraViewerPatch-x.zip.lnk" }) { touch(dir + other); CHECK(!show_package(dir + other)); }
    CHECK(!show_package(video) && !show_package(QFileInfo(package).path()) && !show_package(dir + "/shell/XiaomiCameraViewerPatch-none.zip") && !show_in_folder(package) && !open_file(package) && started() == nothing);
    shell_away = 1; CHECK(!show_package(package) && started() == nothing); CHECK(!show_in_folder(video) && !open_file(video) && started() == nothing); shell_away = 0;
}

static QWidget *window() { for (QWidget *w : QApplication::topLevelWidgets()) if (w->objectName() == "sd_downloads") return w; return nullptr; }
static QAbstractButton *button(QWidget *w, const QString &text) { for (QAbstractButton *b : w->findChildren<QAbstractButton *>()) if (b->text().startsWith(text)) return b; return nullptr; }

/* Answers a dialog that is about to open. A computer can be slow, so f is called until it returns true. */
template <class F> static void soon(F f)
{
    QTimer *t = new QTimer; int *n = new int(0);
    QObject::connect(t, &QTimer::timeout, [t, n, f] { t->stop(); if (f() || ++*n > 300) { t->deleteLater(); delete n; } else t->start(50); });
    t->start(50);
}

/* QMessageBox::showEvent needs the Windows platform plugin; these tests run without a screen. */
class NoShow : public QObject { bool eventFilter(QObject *o, QEvent *e) override { return e->type() == QEvent::Show && (o->objectName().startsWith("ask_") || o->objectName() == "not_opened"); } };

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    cover[0] = 1;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const QString dir = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
    QDir().mkpath(dir + "/temp"); qputenv("TMP", QDir::toNativeSeparators(dir + "/temp").toLocal8Bit());    /* previews */
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/config");
    { QSettings s(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings"); s.setValue("folder", dir + "/clips"); s.setValue("language/turkish", true); s.setValue("update/check", "off"); }
    /* what was left the last time */
    DWORD kept = DWORD(QDateTime(QDate::currentDate().addDays(-4), QTime(0, 10)).toSecsSinceEpoch()) + 10 * 1200;
    { QFile q(dir + "/config/XiaomiCameraViewerPatch/queue.txt"); q.open(QIODevice::WriteOnly); q.write("777 " + QByteArray::number(uint(kept)) + " 60 0\n"); }
    QApplication app(argc, argv); app.setFont(QFont("Tahoma", 8));      /* as in the app */
    const QString about = QString::fromUtf8("Hakk\xC4\xB1nda");

    if (!replace("CoCreateInstance", reinterpret_cast<void *>(fake_create), nullptr) || !replace("CoCreateInstance", reinterpret_cast<void *>(fake_create))) { CHECK(!"the desktop is left alone"); return 1; }
    inExplorer(dir);

    /* texts of the app */
    AppTexts texts;
    QCoreApplication::installTranslator(&texts);           /* later than the module's own */
    CHECK(QCoreApplication::translate("FaceMenu", "QMenuAbout") == about);
    CHECK(QCoreApplication::translate("FaceMenu", "not a text") == "not a text");
    CHECK(QCoreApplication::translate("HouseKeepingWidget", "FullScreen") == "Tam ekran" && QCoreApplication::translate("UI", "FullScreen") == "Tam ekran (F11)");

    /* The app runs for a while before it uses libmiss for the first time. */
    { QElapsedTimer e; e.start(); CHECK(wait([&] { return e.elapsed() > 2500; })); }

    /* the user menu */
    const QString tr = QString::fromUtf8("T\xC3\xBCrk\xC3\xA7" "e"), entry_tr = QString::fromUtf8("SD kart kay\xC4\xB1tlar\xC4\xB1"), chinese = QString::fromUtf8("\xE4\xB8\xAD\xE6\x96\x87");
    QMenu other; other.addAction("x"); other.popup(QPoint(0, 0)); CHECK(other.actions().size() == 1); other.hide();
    FaceMenu face(&texts); QMenu *menu = face.main, *languages = face.languages;
    face.show(); menu->move(0, 0); menu->show(); menu->hide(); menu->show();
    const QStringList files = { QString::fromUtf8("Dosyalar\xC4\xB1 y\xC3\xB6net"), "-", entry_tr, "-", QString::fromUtf8("Yama hakk\xC4\xB1nda ve g\xC3\xBCncellemeler"), "-", QString::fromUtf8("Cihazlar\xC4\xB1 y\xC3\xB6net"), "-", about };
    CHECK(entries(menu).mid(3) == files && entries(menu).size() == 12);
    CHECK(menu->sizeHint() == menu->size() && menu->rect().contains(menu->actionGeometry(menu->actions().last())));
    CHECK(face.label->text() == tr + " >" && face.title->text() == "Dil");
    menu->grab().save(dir + "/menu-tr.png");
    languages->show(); languages->hide(); languages->show();
    CHECK(entries(languages) == QStringList({ chinese, "-", "English", "-", tr }));
    QAction *turkish = entry(languages, tr), *english = entry(languages, "English"), *zh = entry(languages, chinese);
    CHECK(turkish->isChecked() && !english->isChecked() && face.switched.isEmpty() && languages->rect().contains(languages->actionGeometry(turkish)));
    languages->grab().save(dir + "/languages.png");
    click(languages, english);
    CHECK(english->isChecked() && !turkish->isChecked() && face.switched == QStringList("English") && face.about_seen == "About" && face.label->text() == "English >");
    menu->hide(); menu->show(); CHECK(face.label->text() == "English >" && entry(menu, "SD card recordings"));
    languages->show(); click(languages, turkish);
    CHECK(turkish->isChecked() && !english->isChecked() && face.switched.size() == 2 && face.about_seen == about && face.label->text() == tr + " >");
    languages->show(); click(languages, zh); CHECK(face.about_seen == QString::fromUtf8("\xE5\x85\xB3\xE4\xBA\x8E") && zh->isChecked());
    languages->show(); click(languages, turkish); CHECK(face.switched.last() == "English" && !texts.chinese && face.about_seen == about);
    menu->hide(); menu->show();
    QAction *open = entry(menu, entry_tr); CHECK(open); if (!open) return 1;
    {
        const QString updates = QString::fromUtf8("Yama hakk\xC4\xB1nda ve g\xC3\xBCncellemeler"); QWidget *w = nullptr;
        if (QAction *a = entry(menu, updates)) a->trigger();
        for (QWidget *t : QApplication::topLevelWidgets()) if (t->objectName() == "update_window") w = t;
        CHECK(w && w->isVisible() && w->windowTitle() == updates && w->findChild<QComboBox *>("often")->currentIndex() == 3 && !w->findChild<QLabel *>("status")->isVisible());
        if (w) w->close();
        CHECK(QSettings(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings").value("update/asked").isNull());
    }

    /* a camera */
    CHECK(x_rpc(1) == 76 && x_cmd(nullptr, 1) == 83);
    x_register(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<void *>(app_rdt));
    DWORD *base = reinterpret_cast<DWORD *>(GetProcAddress(GetModuleHandleA("libmiss.dll"), "fake_base"));
    *base = DWORD(QDateTime(QDate::currentDate().addDays(-4), QTime(0, 10)).toSecsSinceEpoch());
    const QString did = "123456789", none, name = QString::fromUtf8("K\xC3\xB6pr\xC3\xBC");
    BYTE device[0x40] = {}, client[0x70] = {};
    void *dev[3] = { const_cast<char *>("123456789"), nullptr, const_cast<char *>("some.model") }, *p = device, **pd = dev;
    memcpy(device + 0x2C, &did, 4); memcpy(device + 0x30, &none, 4); memcpy(device + 0x38, &name, 4); memcpy(client + 0x68, &p, 4); memcpy(client + 0x48, &pd, 4);
    const caller_fn call = make_caller(); CHECK(call != nullptr); if (!call) return 1;
    const DWORD six = 6;
    /* no camera yet: the window says so */
    CHECK(!window()); click(menu, open); QCoreApplication::processEvents(); CHECK(window() && window()->isVisible());
    { bool said = false; for (QLabel *l : window()->findChildren<QLabel *>()) said |= l->isVisible() && l->text() == QString::fromUtf8("Hen\xC3\xBCz kamera yok"); CHECK(said); }
    window()->hide();
    /* also from the title bar, before the button for the views, once */
    QWidget title; QHBoxLayout *line = new QHBoxLayout(&title); QLabel *views_button = new QLabel("v"); views_button->setObjectName("page_mode_cbx_"); line->addStretch(); line->addWidget(views_button);
    title.show(); title.hide(); title.show(); QToolButton *recordings = title.findChild<QToolButton *>("recordings_button");
    CHECK(recordings && title.findChildren<QToolButton *>().size() == 1 && line->indexOf(recordings) == line->indexOf(views_button) - 1 && recordings->text() == entry_tr); if (!recordings) return 1;
    recordings->click(); CHECK(window()->isVisible()); window()->hide(); title.setObjectName("title"); title.setStyleSheet("QWidget#title{background:#1e1e1e}"); title.resize(400, 40); pause(50); CHECK(recordings->isVisible() && recordings->width() > 60); title.grab().save(dir + "/title.png");
    /* the queue goes on as soon as its camera is known */
    FakeCell last("777", "Omega", 2); CHECK(wait([&] { return last.plays == 1; }));
    void *dev4[3] = { const_cast<char *>("777"), nullptr, const_cast<char *>("some.model") }, *s4 = x_open(dev4, nullptr);
    CHECK(x_rdt_send(s4, &six, 4) == 0);
    const auto omega = [&] { int n = 0; QDirIterator i(dir + "/clips/Omega [some.model 777]", { "*.mp4" }, QDir::Files, QDirIterator::Subdirectories); while (i.hasNext()) { i.next(); n++; } return n; };
    CHECK(wait([&] { return omega() == 1; })); pause(2500); CHECK(x_close(s4) == 7);        /* the connection is looked at every 2 s */
    app_bytes = 0;
    void *s = call(client, dev); CHECK(s != nullptr);
    void *dev2[3] = { const_cast<char *>("987"), nullptr, const_cast<char *>("other.model") };
    void *s2 = x_open(dev2, nullptr); CHECK(s2 != nullptr);  /* another caller: no name, no crash */
    const LONG list = 12 + 300 * 8;
    CHECK(x_rdt_send(s, &six, 4) == 0); CHECK(wait([&] { return app_bytes == list; }));

    /* the window */
    FakeCell cell("555", "Zeta<i>", 2);
    face.leaves = 0; click(menu, open); QCoreApplication::processEvents(); CHECK(face.leaves > 0);
    QWidget *w = window(); CHECK(w && w->isVisible()); if (!w) return 1;
    QListWidget *views = w->findChild<QListWidget *>("views"), *cams = w->findChild<QListWidget *>("cameras"); QTreeView *table = w->findChild<QTreeView *>();
    QAbstractItemModel *rows = table->model();
    const auto text = [&](int row, int column) { return rows->index(row, column).data().toString(); };
    /* A click like the user's. */
    const auto pick = [&](int row, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        table->scrollTo(rows->index(row, 1)); const QPoint p = table->visualRect(rows->index(row, 1)).center();
        for (QEvent::Type type : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) { QMouseEvent e(type, p, table->viewport()->mapToGlobal(p), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, keys); QCoreApplication::sendEvent(table->viewport(), &e); }
    };
    const QString saved_text = QString::fromUtf8("\xC4\xB0ndirildi"), waiting_text = "Bekliyor";
    CHECK(wait([&] { return views->count() == 7; }));      /* the queue, all, and five days */
    CHECK(views->currentRow() == 2 && views->item(1)->text() == QString::fromUtf8("T\xC3\xBCm kay\xC4\xB1tlar\n0 / 300 indirildi"));
    CHECK(cams->count() == 4 && cams->currentRow() == 0 && cams->item(0)->text() == name + QString::fromUtf8("\n300 kay\xC4\xB1t") && cams->item(1)->text().startsWith("Omega\n") && cams->item(2)->text().startsWith("other.model\n") && cams->item(3)->text() == QString::fromUtf8("Zeta<i>\nBa\xC4\x9Fl\xC4\xB1 de\xC4\x9Fil"));
    CHECK(cams->item(3)->toolTip().contains("Zeta&lt;i&gt;\n") && !cams->item(3)->toolTip().contains("<i>"));     /* a name is no HTML: it could load a file from anywhere */
    QAbstractButton *connect_button = button(w, QString::fromUtf8("Ba\xC4\x9Flan")); CHECK(connect_button && !connect_button->isVisible());
    views->setCurrentRow(6);
    CHECK(rows->rowCount() == 72 && text(71, 1) == "00:10:00" && text(71, 2) == "1:00" && table->isColumnHidden(0));
    QAbstractButton *go = w->findChild<QAbstractButton *>("primary"); CHECK(go && !go->isEnabled());
    /* a range with Shift, single ones with Ctrl */
    pick(60); pick(65, Qt::ShiftModifier); CHECK(go->isEnabled() && go->text().contains("(6)"));
    pick(62, Qt::ControlModifier); CHECK(go->text().contains("(5)"));
    /* a range of hours takes the place of the selection on the day that is shown; the list goes to its beginning */
    QTimeEdit *from = w->findChild<QTimeEdit *>("range_from"), *to = w->findChild<QTimeEdit *>("range_to"); QAbstractButton *range = w->findChild<QAbstractButton *>("range"); CHECK(from && to && range && range->text() == QString::fromUtf8("Se\xC3\xA7")); if (!from || !to || !range) return 1;
    const auto chosen_rows = [&] { QStringList l; for (const QModelIndex &i : table->selectionModel()->selectedRows(1)) l << i.data().toString().right(8); l.sort(); return l; };
    from->setTime(QTime(3, 0)); to->setTime(QTime(3, 50)); CHECK(go->text().contains("(5)")); range->click(); CHECK(chosen_rows() == QStringList({ "03:10:00", "03:30:00" }) && go->text().contains("(2)"));
    const auto top_row = [&] { return table->indexAt(QPoint(1, 1)).row(); }; const auto first_chosen = [&] { int n = 1 << 20; for (const QModelIndex &i : table->selectionModel()->selectedRows()) n = qMin(n, i.row()); return n; };
    table->scrollToBottom(); from->setTime(QTime(18, 0)); to->setTime(QTime(20, 0)); const int was_top = top_row(); range->click(); CHECK(was_top > first_chosen() && top_row() == first_chosen() && table->currentIndex().row() == first_chosen() && chosen_rows().size() == 6);
    table->scrollToTop(); from->setTime(QTime(10, 0)); to->setTime(QTime(12, 0)); range->click(); CHECK(top_row() == first_chosen() && top_row() > 0 && text(top_row(), 1) == "11:50:00" && chosen_rows().size() == 6);
    from->setTime(QTime(23, 45)); to->setTime(QTime(0, 11)); table->scrollToBottom(); range->click(); CHECK(chosen_rows() == QStringList({ "00:10:00", "23:50:00" }) && top_row() == 0 && table->currentIndex().row() == 0);
    const int stays = top_row(); from->setTime(QTime(3, 11)); to->setTime(QTime(3, 30)); range->click(); CHECK(chosen_rows().isEmpty() && !go->isEnabled() && top_row() == stays);
    /* in the list of all recordings, from a day and time to another */
    QDateEdit *from_day = w->findChild<QDateEdit *>("range_from_day"), *to_day = w->findChild<QDateEdit *>("range_to_day"); CHECK(from_day && to_day); if (!from_day || !to_day) return 1;
    const QDate today = QDate::currentDate(); CHECK(!from_day->isVisible() && !to_day->isVisible());
    views->setCurrentRow(1); CHECK(from_day->isVisible() && to_day->isVisible() && from_day->date() == to_day->date() && views->item(2)->text().contains(QString::number(from_day->date().day())));
    from_day->setDate(today.addDays(-3)); to_day->setDate(today.addDays(-2)); from->setTime(QTime(22, 0)); to->setTime(QTime(2, 0)); table->scrollToTop(); range->click();
    CHECK(chosen_rows().size() == 12 && chosen_rows().first() == "00:10:00" && chosen_rows().last() == "23:50:00" && go->text().contains("(12)") && top_row() == first_chosen() && text(top_row(), 1).startsWith(today.addDays(-2).toString("yyyy-MM-dd")) && text(top_row(), 1).endsWith("01:50:00"));
    from_day->setDate(today.addDays(-1)); CHECK(to_day->date() == today.addDays(-1)); to_day->setDate(today.addDays(-3)); CHECK(from_day->date() == today.addDays(-3));    /* never the wrong way round */
    range->click(); CHECK(chosen_rows().isEmpty()); to->setTime(QTime(23, 0)); range->click(); CHECK(chosen_rows() == QStringList({ "22:10:00", "22:30:00", "22:50:00" })); w->grab().save(dir + "/window-all.png"); CHECK(from_day->calendarWidget()->locale().language() == QLocale::Turkish); from_day->calendarWidget()->grab().save(dir + "/calendar.png");
    views->setCurrentRow(0); CHECK(!range->isEnabled() && !from->isEnabled() && !to->isEnabled()); views->setCurrentRow(6); CHECK(!from_day->isVisible() && range->isEnabled() && from->isEnabled() && to->isEnabled());
    pick(71); pick(70, Qt::ControlModifier); CHECK(go->text().contains("(2)"));
    QLabel *error = w->findChild<QLabel *>("error"), *now = w->findChild<QLabel *>("now"); QProgressBar *bar = w->findChild<QProgressBar *>();
    /* the button is disabled by the click, and the hours in the box after it do not become selected */
    CHECK(rows->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString() == QString::fromUtf8("Kay\xC4\xB1t zaman\xC4\xB1") && !qobject_cast<QAbstractSpinBox *>(w->focusWidget()));
    go->setFocus(); go->click(); CHECK(!go->isEnabled() && w->focusWidget() == table && from->findChild<QLineEdit *>()->selectedText().isEmpty());
    CHECK(wait([&] { return text(70, 3) == saved_text && !now->isVisible() && bar->text().startsWith("2 / 2"); }) && text(71, 3) == saved_text);
    CHECK(views->item(6)->text().endsWith("\n2 / 72 indirildi") && !go->isEnabled() && app_bytes == list);
    const QString d = QDate::currentDate().addDays(-4).toString("yyyy-MM-dd");
    const int offset = QDateTime(QDate::currentDate().addDays(-4), QTime(0, 10)).offsetFromUtc() / 60;
    QFile f(QString("%1/clips/%2 [some.model 123456789]/%3/%3_00-10-00%4-123456789.mp4").arg(dir, name, d, QString::asprintf("%c%02d%02d", offset < 0 ? '-' : '+', qAbs(offset) / 60, qAbs(offset) % 60))); CHECK(f.open(QIODevice::ReadOnly) && f.size() == 200000);
    DWORD start = 0; f.seek(32); f.read(reinterpret_cast<char *>(&start), 4); f.close(); CHECK(start == *base);   /* the clip that was asked for */
    /* a failure is explained, and the next download starts counting anew */
    const QString refused = QString::fromUtf8("Ba\xC5\x9F" "ar\xC4\xB1s\xC4\xB1z: kamera video g\xC3\xB6ndermedi"), fail1 = QString::fromUtf8("1 ba\xC5\x9F" "ar\xC4\xB1s\xC4\xB1z");
    CHECK(!error->isVisible() && !now->isVisible() && bar->text().startsWith("2 / 2"));
    /* rows that are there already do not count */
    pick(71); CHECK(!go->isEnabled()); pick(69, Qt::ShiftModifier); CHECK(go->text().contains("(1)"));
    pick(69); go->click();
    CHECK(wait([&] { return text(69, 3) == refused && error->isVisible(); }));
    CHECK(error->isVisible() && error->text() == name + ", " + d + " 00:50:00 - " + refused && bar->text().startsWith("0 / 1") && bar->value() == 0 && bar->text().contains(fail1));
    w->grab().save(dir + "/window-error.png");
    pick(68); go->click();
    CHECK(wait([&] { return text(68, 3) == saved_text && bar->text().startsWith("1 / 1"); }));
    CHECK(!error->isVisible() && bar->text().startsWith("1 / 1") && !bar->text().contains(fail1) && text(69, 3) == refused);
    /* the button in the title bar tells what needs the user, but not what the user has in front */
    /* the picture is always there, with a red dot in its corner or without */
    const auto dot = [&] { return !recordings->icon().isNull() && recordings->icon().pixmap(16, 16).toImage().pixelColor(13, 3) == QColor(0xff, 0x52, 0x52); };
    const auto marked = [&](const QString &why) { return recordings->toolTip().contains(why.toHtmlEscaped()) && dot() && recordings->styleSheet().contains("#ff5252"); };
    const auto unmarked = [&] { return recordings->toolTip().isEmpty() && !dot() && !recordings->icon().isNull() && !recordings->styleSheet().contains("#ff5252"); };
    pause(2500); CHECK(w->isActiveWindow() && unmarked());
    /* a folder that cannot be made: said at once, nothing is asked of the camera */
    QSettings set(QSettings::IniFormat, QSettings::UserScope, "XiaomiCameraViewerPatch", "settings");
    set.setValue("folder", f.fileName() + "/x");
    pick(67); go->click();
    CHECK(error->isVisible() && error->text().startsWith(QString::fromUtf8("Klas\xC3\xB6r kullan\xC4\xB1lam\xC4\xB1yor: ")) && go->text().contains("(1)") && bar->text().startsWith("1 / 1"));
    CHECK(wait([&] { return marked(QString::fromUtf8("Klas\xC3\xB6r kullan\xC4\xB1lam\xC4\xB1yor: ")); }));     /* that lasts, so also while the window is open */
    set.setValue("folder", dir + "/clips"); CHECK(wait([&] { return unmarked() && !error->isVisible(); }));
    /* a full card: the newest recording takes the place of the oldest, the number stays the same */
    pick(40); pick(42, Qt::ShiftModifier); table->scrollTo(rows->index(38, 1), QAbstractItemView::PositionAtTop);
    const QString top = text(table->indexAt(QPoint(1, 1)).row(), 1), chosen = text(40, 1), current = text(42, 1);
    DWORD *newer = reinterpret_cast<DWORD *>(GetProcAddress(GetModuleHandleA("libmiss.dll"), "fake_newer")); CHECK(newer != nullptr); if (!newer) return 1;
    views->setCurrentRow(2); const int before = rows->rowCount(); const QString newest = text(0, 1);
    *newer = 1; CHECK(x_rdt_send(s, &six, 4) == 0);
    CHECK(wait([&] { return text(0, 1) != newest; }) && rows->rowCount() == before + 1 && text(1, 1) == newest && views->currentRow() == 2);
    views->setCurrentRow(6); CHECK(rows->rowCount() == 72 && text(71, 1) == "00:10:00" && text(71, 2).isEmpty() && text(71, 3) == saved_text && text(70, 2) == "1:00");    /* what was downloaded stays in the list, without its length */
    pick(40); pick(42, Qt::ShiftModifier); table->scrollTo(rows->index(38, 1), QAbstractItemView::PositionAtTop);
    CHECK(text(40, 1) == chosen && text(table->indexAt(QPoint(1, 1)).row(), 1) == top);
    *newer = 2; CHECK(x_rdt_send(s, &six, 4) == 0);
    CHECK(wait([&] { return views->item(1)->text().endsWith("/ 302 indirildi"); }) && rows->rowCount() == 72 && views->currentRow() == 6);
    CHECK(cams->item(0)->text() == name + QString::fromUtf8("\n302 kay\xC4\xB1t"));
    CHECK(table->currentIndex().isValid() && text(table->currentIndex().row(), 1) == current);  /* Shift and the arrow keys go on from the same recording */
    CHECK(go->text().contains("(3)") && text(table->selectionModel()->selection().first().top(), 1) == chosen && text(table->indexAt(QPoint(1, 1)).row(), 1) == top);
    /* a file that was deleted is missed the next time the window is shown */
    { QDirIterator i(dir + "/clips/" + name + " [some.model 123456789]", { "*00-*.mp4", "*01-*.mp4", "*.mp4" }, QDir::Files, QDirIterator::Subdirectories); QStringList moved; while (i.hasNext()) moved << i.next();
      CHECK(moved.size() == 3 && views->item(6)->text().endsWith("\n3 / 72 indirildi") && text(68, 3) == saved_text);
      for (const QString &m : moved) QFile::rename(m, m + ".away");
      w->hide(); w->show(); CHECK(views->currentRow() == 2 && views->item(6)->text().endsWith("\n0 / 70 indirildi") && cams->item(0)->text() == name + QString::fromUtf8("\n300 kay\xC4\xB1t")); views->setCurrentRow(6); CHECK(text(68, 3).isEmpty());
      for (const QString &m : moved) QFile::rename(m + ".away", m);
      w->hide(); w->show(); CHECK(views->item(6)->text().endsWith("\n3 / 72 indirildi") && cams->item(0)->text() == name + QString::fromUtf8("\n302 kay\xC4\xB1t"));
      cams->setCurrentRow(2); CHECK(cams->item(0)->text() == name + QString::fromUtf8("\n302 kay\xC4\xB1t")); cams->setCurrentRow(0); views->setCurrentRow(6); }
    /* a double click downloads; what is there can be deleted, after a question */
    { const bool safe = replace("GetDriveTypeW", reinterpret_cast<void *>(fake_drive)); CHECK(safe); if (!safe) return 1; }
    CHECK(replace("SHFileOperationW", reinterpret_cast<void *>(fake_delete)) && replace("SetThreadExecutionState", reinterpret_cast<void *>(fake_awake)));
    const auto twice = [&](int row) {
        pick(row); const QPoint p = table->visualRect(rows->index(row, 1)).center();
        for (QEvent::Type type : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease }) { QMouseEvent e(type, p, table->viewport()->mapToGlobal(p), Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier); QCoreApplication::sendEvent(table->viewport(), &e); }
    };
    NoShow no_show; qApp->installEventFilter(&no_show);
    const auto answer = [&](const QString &text) { soon([text] { for (QWidget *q : QApplication::topLevelWidgets()) if (q->objectName() == "ask_delete") { q->grab().save("ask.png"); if (QAbstractButton *b = button(q, text)) b->click(); else { CHECK(!"no such button"); q->close(); } return true; } return false; }); };
    QAbstractButton *del = button(w, "Sil"), *some = button(w, QString::fromUtf8("Se\xC3\xA7ilenleri iptal")), *again = button(w, QString::fromUtf8("Ba\xC5\x9F" "ar\xC4\xB1s\xC4\xB1zlar\xC4\xB1"));
    CHECK(del && some && again && !del->isEnabled() && !some->isEnabled()); if (!del || !some || !again) return 1;
    views->setCurrentRow(6); twice(67); CHECK(wait([&] { return text(67, 3) == saved_text; }) && bar->text().startsWith("1 / 1"));
    pick(67); CHECK(del->isEnabled() && !go->isEnabled());
    answer(QString::fromUtf8("\xC4\xB0ptal")); del->click(); CHECK(deleted.isEmpty() && text(67, 3) == saved_text);
    answer("Sil"); del->click();
    CHECK(deleted.size() == 1 && deleted[0].contains(text(67, 1).replace(':', '-')) && (delete_flags & (FOF_ALLOWUNDO | FOF_WANTNUKEWARNING)) == (FOF_ALLOWUNDO | FOF_WANTNUKEWARNING) && text(67, 3).isEmpty() && !del->isEnabled() && views->item(6)->text().endsWith("\n3 / 72 indirildi"));
    /* the folder of a recording that is here, with the recording: for one at a time */
    const QString show_text = QString::fromUtf8("Klas\xC3\xB6rde g\xC3\xB6ster");
    const auto menuEntry = [&](const QString &text) { int result = -1;         /* chosen: 1, not to be had: 0 */
        soon([&] { for (QWidget *m : QApplication::topLevelWidgets()) if (m->objectName() == "clip_menu") { QAction *a = entry(static_cast<QMenu *>(m), text); m->close(); if (a) result = a->isEnabled(); if (result == 1) a->trigger(); return true; } return false; });
        emit table->customContextMenuRequested(table->visualRect(table->currentIndex()).center()); return result; };
    shell_file[0] = shell_arguments[0] = 0; const QString shown = "/select,\"" + QDir::toNativeSeparators(f.fileName()) + '"';
    pick(71); CHECK(menuEntry(show_text) == 1 && QString::fromWCharArray(shell_file).endsWith("\\explorer.exe") && QString::fromWCharArray(shell_arguments) == shown);
    shell_file[0] = shell_arguments[0] = 0; pick(67); CHECK(text(67, 3).isEmpty() && menuEntry(show_text) == 0); pick(71); pick(70, Qt::ControlModifier); CHECK(menuEntry(show_text) == 0 && !shell_file[0]);
    { QString said, title; shell_away = 1; pick(71); soon([&] { for (QWidget *q : QApplication::topLevelWidgets()) if (q->objectName() == "not_opened") { for (QLabel *l : q->findChildren<QLabel *>("qt_msgbox_label")) said = l->text(); title = q->windowTitle(); if (QAbstractButton *b = button(q, "Kapat")) b->click(); return true; } return false; });
      CHECK(menuEntry(show_text) == 1 && title == show_text && said.endsWith(": " + QDir::toNativeSeparators(f.fileName()))); shell_away = 0; }
    twice(71); CHECK(QString::fromWCharArray(shell_file) == QDir::toNativeSeparators(f.fileName()) && !shell_arguments[0]);     /* a double click plays it */
    /* a preview is not a download, but saves one */
    QLabel *picture = w->findChild<QLabel *>("picture"); QPushButton *play = w->findChild<QPushButton *>("play"); const QString was = bar->text();
    pick(66); CHECK(play->isEnabled() && play->text() == QString::fromUtf8("\xC3\x96nizle") && !picture->text().isEmpty());
    w->grab().save(dir + "/window-preview.png");
    QPushButton *save = w->findChild<QPushButton *>("save"); CHECK(save && !save->isVisible()); if (!save) return 1;
    play->click(); CHECK(wait([&] { return picture->text() == QString::fromUtf8("Video g\xC3\xB6sterilemiyor"); }));   /* this program has no FFmpeg */
    CHECK(text(66, 3).isEmpty() && bar->text() == was && go->isEnabled() && views->item(6)->text().endsWith("\n3 / 72 indirildi"));
    go->click(); CHECK(text(66, 3) == saved_text && bar->text() == was);
    pick(66); CHECK(save->isVisible() && !save->isEnabled() && save->text() == "Kaydedildi"); answer("Sil"); del->click(); CHECK(deleted.size() == 2 && text(66, 3).isEmpty());
    /* it is still there from before, and is kept with the button below it */
    pick(66); CHECK(save->isVisible() && save->isEnabled() && save->text() == "Kaydet"); save->click();
    CHECK(text(66, 3) == saved_text && bar->text() == was && !save->isEnabled()); answer("Sil"); del->click(); CHECK(deleted.size() == 3 && text(66, 3).isEmpty());
    pick(65); pick(64, Qt::ControlModifier); CHECK(!play->isEnabled() && picture->text().isEmpty() && !save->isVisible());
    /* what failed is tried again */
    CHECK(!again->isVisible()); twice(69); CHECK(wait([&] { return text(69, 3) == refused && again->isVisible(); }));
    again->click(); CHECK(!again->isVisible() && text(69, 3) != refused && wait([&] { return text(69, 3) == refused; }) && bar->text().startsWith("0 / 1"));
    /* the reason of a failure is in the language of the window: here a folder is in the way of the file */
    {
        const QString target = QFileInfo(f.fileName()).path() + '/' + d + '_' + text(64, 1).replace(':', '-') + f.fileName().right(19); CHECK(QDir().mkpath(target + ".part"));
        CHECK(text(64, 3).isEmpty()); twice(64); CHECK(wait([&] { return text(64, 3) == QString::fromUtf8("Ba\xC5\x9F" "ar\xC4\xB1s\xC4\xB1z: dosya yaz\xC4\xB1lamad\xC4\xB1 (eri\xC5\x9Fim engellendi)"); }));
        CHECK(QDir().rmdir(target + ".part")); again->click(); CHECK(wait([&] { return text(64, 3) == saved_text; }) && QFile::remove(target)); w->hide(); w->show(); views->setCurrentRow(6);
    }
    /* a failure while the window is closed, until the user has seen it there */
    {
        QApplication::setActiveWindow(w); CHECK(wait([&] { return unmarked(); })); const int plain = recordings->sizeHint().width(); const QString why = name + ", " + d + " 00:50:00 - " + refused, target = QFileInfo(f.fileName()).path() + '/' + d + '_' + text(64, 1).replace(':', '-') + f.fileName().right(19);
        pick(69); go->click(); w->hide(); CHECK(wait([&] { return marked(why); }) && recordings->sizeHint().width() == plain && recordings->text() == entry_tr); pause(50); title.grab().save(dir + "/title-trouble.png");
        const auto look = [&] { w->show(); QApplication::setActiveWindow(w); pause(700); };       /* for a moment, like a user. Without a screen, a window that was hidden does not become active by itself */
        look(); CHECK(wait([&] { return unmarked(); }) && error->isVisible() && error->text() == why); CHECK(recordings->sizeHint().width() == plain); w->hide(); pause(2500); CHECK(unmarked());
        /* with the window in front there is no flash of the mark, however late the window gets to it */
        look(); views->setCurrentRow(6); QTimer *slow = nullptr; for (QTimer *t : w->findChildren<QTimer *>()) if (t->interval() == 500) slow = t; CHECK(slow); if (!slow) return 1;
        pick(69); go->click(); slow->stop(); bool flash = false; wait([&] { flash = flash || !unmarked(); return false; }, 4500); CHECK(!flash); w->hide(); CHECK(wait([&] { return marked(why); })); slow->start(500); look(); CHECK(wait([&] { return unmarked(); })); w->hide();
        /* also one before others that did work out: the window counts only those, but it tells of it */
        w->show(); views->setCurrentRow(6); pick(69); go->click(); w->hide(); CHECK(wait([&] { return marked(why); })); pick(64); go->click(); CHECK(wait([&] { return QFile::exists(target); })); pause(2500); CHECK(marked(why));
        look(); CHECK(wait([&] { return unmarked(); }) && bar->text().startsWith("1 / 1") && error->isVisible() && error->text() == why);
        w->hide(); w->show(); CHECK(!error->isVisible()); w->hide(); CHECK(QFile::remove(target)); w->show(); views->setCurrentRow(6); CHECK(text(64, 3).isEmpty());
    }
    /* a camera that the user connects with the button is not closed after a minute: looked at again at the end */
    last.con.state = 2; cams->setCurrentRow(1); CHECK(connect_button->isVisible() && connect_button->isEnabled()); connect_button->click(); CHECK(last.plays == 2); last.con.state = 10;
    void *s5 = x_open(dev4, nullptr); QElapsedTimer minute; CHECK(x_rdt_send(s5, &six, 4) == 0 && wait([&] { return !connect_button->isVisible() && views->count() == 7; })); minute.start(); cams->setCurrentRow(0); views->setCurrentRow(6);
    /* one that is damaged on the card is saved all the same if the user wants it, and only that one */
    {
        DWORD *cut = reinterpret_cast<DWORD *>(GetProcAddress(GetModuleHandleA("libmiss.dll"), "fake_damaged")), *refuse = reinterpret_cast<DWORD *>(GetProcAddress(GetModuleHandleA("libmiss.dll"), "fake_refused")); CHECK(cut && refuse); if (!cut || !refuse) return 1;
        const QString anyway = "Yine de kaydet", broken = QString::fromUtf8("Ba\xC5\x9F" "ar\xC4\xB1s\xC4\xB1z: kay\xC4\xB1t karttaki h\xC3\xA2liyle bozuk"), kept_text = "Bozuk kaydedildi", folder = QFileInfo(f.fileName()).path();
        const auto file = [&](int row) { return folder + '/' + d + '_' + text(row, 1).replace(':', '-') + f.fileName().right(19); }; const QString whole = file(63), mine = QString(whole).replace(".mp4", "-damaged.mp4");
        *cut = *base + 8 * 1200; CHECK(text(63, 1) == "02:50:00" && text(63, 3).isEmpty()); pick(63); CHECK(menuEntry(anyway) == -1);
        twice(69); CHECK(wait([&] { return text(69, 3) == refused; })); pick(69); CHECK(menuEntry(anyway) == -1);        /* another failure */
        twice(63); CHECK(wait([&] { return text(63, 3) == broken; }, 90000) && !QFile::exists(whole) && !QFile::exists(mine)); pick(63);
        const auto use = [&](QAction *language) { languages->show(); click(languages, language); QCoreApplication::processEvents(); QCoreApplication::processEvents(); };
        const auto menuTexts = [&] { QStringList seen; soon([&] { for (QWidget *m : QApplication::topLevelWidgets()) if (m->objectName() == "clip_menu") { seen = entries(static_cast<QMenu *>(m)); m->grab().save(dir + "/menu-damaged.png"); m->close(); return true; } return false; }); emit table->customContextMenuRequested(table->visualRect(table->currentIndex()).center()); return seen; };
        const QString anyway_zh = QString::fromUtf8("\xE4\xBB\x8D\xE7\x84\xB6\xE4\xBF\x9D\xE5\xAD\x98");
        use(english); CHECK(menuTexts().value(1) == "Save anyway"); use(zh); CHECK(menuTexts().value(1) == anyway_zh); use(turkish); CHECK(menuTexts() == QStringList({ show_text, anyway, go->text(), some->text(), del->text() }));
        /* it does not come: the user can ask for it again */
        *refuse = *cut; pick(63); CHECK(menuEntry(anyway) == 1 && wait([&] { return text(63, 3) == refused; }) && !QFile::exists(mine)); *refuse = 0;
        /* with others in the selection, only this one */
        pick(62); pick(63, Qt::ControlModifier); CHECK(menuEntry(anyway) == 1); { QFile q(dir + "/config/XiaomiCameraViewerPatch/queue.txt"); CHECK(q.open(QIODevice::ReadOnly) && q.readAll() == "123456789 " + QByteArray::number(uint(*cut)) + " 60 0 1\n"); }
        CHECK(wait([&] { return text(63, 3) == kept_text; }) && bar->text().startsWith("1 / 1") && text(62, 3).isEmpty() && !QFile::exists(whole) && QFileInfo(mine).size() == 200000);
        const auto red = [&](int row) { return rows->index(row, 3).data(Qt::ForegroundRole).value<QColor>() == QColor(0xc6, 0x28, 0x28); }; CHECK(red(63) && !red(70) && text(70, 3) == saved_text);
        pick(63); CHECK(menuEntry(anyway) == -1 && !go->isEnabled() && del->isEnabled()); shell_arguments[0] = 0; CHECK(menuEntry(show_text) == 1 && QString::fromWCharArray(shell_arguments) == "/select,\"" + QDir::toNativeSeparators(mine) + '"');
        views->setCurrentRow(0); CHECK(text(0, 3) == kept_text && red(0)); views->setCurrentRow(6);
        /* it is known the next time too, and its text has room in each language */
        w->hide(); w->show(); views->setCurrentRow(6); pick(63);
        const auto roomy = [&](const QString &t) { return text(63, 3) == t && table->columnWidth(3) >= table->fontMetrics().horizontalAdvance(t) + 12; };
        use(english); views->setCurrentRow(6); pick(63); CHECK(roomy("Saved, but damaged")); w->grab().save(dir + "/damaged-en.png"); use(zh); views->setCurrentRow(6); pick(63); CHECK(roomy(QString::fromUtf8("\xE5\xB7\xB2\xE4\xBF\x9D\xE5\xAD\x98\xEF\xBC\x8C\xE4\xBD\x86\xE5\xBD\x95\xE5\x83\x8F\xE5\xB7\xB2\xE6\x8D\x9F\xE5\x9D\x8F"))); w->grab().save(dir + "/damaged-zh.png"); use(turkish); views->setCurrentRow(6); pick(63); CHECK(roomy(kept_text)); w->grab().save(dir + "/damaged-tr.png");
        /* it has no part in a joined video, or in what is said about one: two others that are here are joined without it */
        QComboBox *join = w->findChild<QComboBox *>("join"); QLabel *plan = w->findChild<QLabel *>("plan"); const auto way = [&](int i) { join->setCurrentIndex(i); emit join->activated(i); };
        for (int row : { 61, 62 }) { QFile v(file(row)); CHECK(v.open(QIODevice::WriteOnly)); v.write(plainMp4(row)); } w->hide(); w->show(); views->setCurrentRow(6); way(5);
        pick(63); CHECK(plan->text() == " " && !go->isEnabled()); pick(64, Qt::ControlModifier); CHECK(plan->text() == QString::fromUtf8("Ayr\xC4\xB1 klip olarak kalacak kay\xC4\xB1t: 1") && go->text() == QString::fromUtf8("\xC4\xB0ndir (1)"));
        pick(61); pick(63, Qt::ShiftModifier); CHECK(go->isEnabled() && go->text() == QString::fromUtf8("Birle\xC5\x9Ftir (2)") && plan->text() == QString::fromUtf8("2 kay\xC4\xB1ttan tek video \xC3\xA7\xC4\xB1kacak, uzunlu\xC4\x9Fu 2 dk")); way(0); for (int row : { 61, 62 }) CHECK(QFile::remove(file(row)));
        w->hide(); w->show(); views->setCurrentRow(6); pick(63); answer("Sil"); del->click(); CHECK(deleted.last().endsWith("-damaged.mp4") && !QFile::exists(mine) && text(63, 3).isEmpty()); *cut = 0;
    }
    QAbstractButton *stay = button(w, QString::fromUtf8("\xC4\xB0ndirme s\xC3\xBCrerken")); CHECK(stay && !stay->isChecked() && awake == ES_CONTINUOUS); if (!stay) return 1;
    stay->click();
    /* joined videos: two clips that are here, one that is not a video, and one that comes */
    {
        QComboBox *join = w->findChild<QComboBox *>("join"), *auto_join = w->findChild<QComboBox *>("auto_join"); CHECK(join && auto_join && join->count() == 7 && auto_join->count() == 5 && join->currentIndex() == 0 && !auto_join->isVisible());
        const QStringList ways = { QString::fromUtf8("Ayr\xC4\xB1 klipler"), QString::fromUtf8("Her saat i\xC3\xA7in bir video"), QString::fromUtf8("Her g\xC3\xBCn i\xC3\xA7in bir video"), QString::fromUtf8("Her ay i\xC3\xA7in bir video"), QString::fromUtf8("Ba\xC5\x9Fka s\xC3\xBCre..."), QString::fromUtf8("Se\xC3\xA7ilenlerin t\xC3\xBCm\xC3\xBC tek video"), QString::fromUtf8("Yakla\xC5\x9F\xC4\xB1k 60 dakikal\xC4\xB1k videolar") };
        for (int i = 0; i < 7; i++) CHECK(join->itemText(i) == ways[i] && (i > 4 || auto_join->itemText(i) == ways[i]));
        /* what comes of the selection is said before the download */
        QLabel *plan = w->findChild<QLabel *>("plan"); CHECK(plan && !plan->isVisible()); if (!plan) return 1;
        const auto way = [&](int i) { join->setCurrentIndex(i); emit join->activated(i); };
        QAbstractButton *all = button(w, QString::fromUtf8("T\xC3\xBCm\xC3\xBCn\xC3\xBC se\xC3\xA7"));
        all->click(); way(1); CHECK(rows->rowCount() == 72 && plan->isVisible() && plan->text() == QString::fromUtf8("69 kay\xC4\xB1ttan 23 video \xC3\xA7\xC4\xB1kacak, en uzunu 3 dk  -  Ayr\xC4\xB1 klip olarak kalacak kay\xC4\xB1t: 1"));   /* 00:50 is alone in its hour */
        way(6); CHECK(plan->text() == QString::fromUtf8("70 kay\xC4\xB1ttan 2 video \xC3\xA7\xC4\xB1kacak, en uzunu 60 dk"));
        way(5); CHECK(plan->text() == QString::fromUtf8("70 kay\xC4\xB1ttan tek video \xC3\xA7\xC4\xB1kacak, uzunlu\xC4\x9Fu 70 dk"));
        const int height = table->height(); table->clearSelection(); QCoreApplication::processEvents(); CHECK(plan->text() == " " && plan->isVisible() && table->height() == height);    /* the table does not move */
        /* the length of the slots is asked for; without an answer the choice stays */
        QString asked; const auto reply = [&](int minutes) { soon([&asked, minutes] { for (QWidget *q : QApplication::topLevelWidgets()) if (QInputDialog *i = qobject_cast<QInputDialog *>(q)) { asked = i->labelText(); i->setIntValue(minutes); if (minutes) i->accept(); else i->reject(); return true; } return false; }); way(4); };
        reply(0); CHECK(asked == QString::fromUtf8("Her dilimin s\xC3\xBCresi (dakika)") && join->currentIndex() == 5 && join->itemText(4) == ways[4]);
        reply(45); CHECK(join->currentIndex() == 4 && join->currentText() == QString::fromUtf8("Her 45 dakikal\xC4\xB1k dilim i\xC3\xA7in bir video"));
        way(1); CHECK(join->itemText(4) == ways[4]); pick(59); pick(61, Qt::ShiftModifier); CHECK(plan->text() == QString::fromUtf8("2 kay\xC4\xB1ttan tek video \xC3\xA7\xC4\xB1kacak, uzunlu\xC4\x9Fu 2 dk  -  Ayr\xC4\xB1 klip olarak kalacak kay\xC4\xB1t: 1"));
        pick(59); CHECK(plan->text() == QString::fromUtf8("Ayr\xC4\xB1 klip olarak kalacak kay\xC4\xB1t: 1"));
        views->setCurrentRow(0); CHECK(!plan->isVisible()); views->setCurrentRow(6); way(0); CHECK(!plan->isVisible());
        const QString folder = QFileInfo(f.fileName()).path(), camera_folder = QFileInfo(folder).path();
        const auto file = [&](int row) { return folder + '/' + d + '_' + text(row, 1).replace(':', '-') + f.fileName().right(19); };
        for (int row : { 60, 61 }) { QFile v(file(row)); CHECK(v.open(QIODevice::WriteOnly)); v.write(plainMp4(row)); }
        w->hide(); w->show(); views->setCurrentRow(6); CHECK(text(60, 3) == saved_text && text(61, 3) == saved_text);
        pick(60); pick(61, Qt::ShiftModifier); CHECK(!go->isEnabled());
        join->setCurrentIndex(2); emit join->activated(2); CHECK(go->isEnabled() && go->text() == QString::fromUtf8("Birle\xC5\x9Ftir (2)") && plan->text() == QString::fromUtf8("2 kay\xC4\xB1ttan tek video \xC3\xA7\xC4\xB1kacak, uzunlu\xC4\x9Fu 2 dk"));
        pick(59); pick(61, Qt::ShiftModifier); pick(71, Qt::ControlModifier); CHECK(text(71, 2).isEmpty() && go->text() == QString::fromUtf8("\xC4\xB0ndir (1)")); go->click();
        { QFile q(dir + "/config/XiaomiCameraViewerPatch/joins.txt"); CHECK(q.open(QIODevice::ReadOnly) && q.readAll().count("\nc ") == 3); }      /* not the one that is only here */
        CHECK(now->isVisible() && now->text().contains(QString::fromUtf8("birle\xC5\x9Ftirilecek video: 1")) && button(w, QString::fromUtf8("T\xC3\xBCm\xC3\xBCn\xC3\xBC iptal"))->isEnabled());
        CHECK(wait([&] { return QDir(camera_folder).entryList({ "*.mp4" }, QDir::Files).size() == 1 && !now->isVisible(); }));
        CHECK(text(59, 3) == saved_text && text(60, 3) == saved_text && text(61, 3) == saved_text);     /* what was here before, or did not fit, stays */
        const QString in_video = QString::fromUtf8("Birle\xC5\x9Fik videoda");
        for (int row : { 60, 61 }) CHECK(QFile::remove(file(row)));
        w->hide(); w->show(); views->setCurrentRow(6); CHECK(text(59, 3) == saved_text && text(60, 3) == in_video && text(61, 3) == in_video);
        /* one that is only in a video is shown there */
        { shell_arguments[0] = 0; pick(60); CHECK(menuEntry(show_text) == 1); CHECK(QString::fromWCharArray(shell_arguments) == "/select,\"" + QDir::toNativeSeparators(camera_folder + '/' + QDir(camera_folder).entryList({ "*.mp4" }, QDir::Files).value(0)) + '"'); }
        /* they can be joined again all the same: they are taken out of the video */
        pick(60); pick(61, Qt::ShiftModifier); CHECK(go->isEnabled() && go->text() == QString::fromUtf8("Birle\xC5\x9Ftir (2)"));
        { const QString out = dir + "/inside.mp4"; soon([&] { for (QWidget *q : QApplication::topLevelWidgets()) if (QFileDialog *f = qobject_cast<QFileDialog *>(q)) { f->findChild<QLineEdit *>("fileNameEdit")->setText(out); QMetaObject::invokeMethod(f, "accept"); return !f->isVisible(); } return false; }); go->click(); CHECK(wait([&] { return QFile::exists(out) && now->text().contains(QString::fromUtf8("Yaz\xC4\xB1lan birle\xC5\x9Fik video: 1")); }) && text(60, 3) == in_video && !error->isVisible()); }
        /* a video of before, which does not say where they are: they are downloaded once more, and removed again. What this camera sends is no video, so none comes of it */
        { const QString joined = camera_folder + '/' + QDir(camera_folder).entryList({ "*.mp4" }, QDir::Files).value(0), out = dir + "/fetched.mp4"; QFile v(joined); CHECK(v.open(QIODevice::ReadWrite)); QByteArray b = v.readAll(); const QByteArray good = b; b.replace("uuid", "free"); v.seek(0); v.write(b); v.close(); pick(60); pick(61, Qt::ShiftModifier);
          soon([&] { for (QWidget *q : QApplication::topLevelWidgets()) if (QFileDialog *f = qobject_cast<QFileDialog *>(q)) { f->findChild<QLineEdit *>("fileNameEdit")->setText(out); QMetaObject::invokeMethod(f, "accept"); return !f->isVisible(); } return false; }); go->click(); CHECK(wait([&] { return now->text().contains(QString::fromUtf8("sonra kald\xC4\xB1r\xC4\xB1lacak kay\xC4\xB1t: ")); }));
          CHECK(wait([&] { return now->text().contains(QString::fromUtf8("Yaz\xC4\xB1lan birle\xC5\x9Fik video: 0")); }) && !QFile::exists(out) && !QFile::exists(file(60)) && !QFile::exists(file(61)) && text(60, 3) == in_video && text(61, 3) == in_video); CHECK(v.open(QIODevice::WriteOnly)); v.write(good); v.close(); }
        pick(61); CHECK(!del->isEnabled() && !go->isEnabled() && !play->isEnabled() && picture->text().contains(QString::fromUtf8("\xC3\x87ift t\xC4\xB1klama")));
        pick(59); pick(61, Qt::ShiftModifier); CHECK(plan->text() == QString::fromUtf8("3 kay\xC4\xB1ttan tek video \xC3\xA7\xC4\xB1kacak, uzunlu\xC4\x9Fu 3 dk"));
        /* a clip that is in a video and a file of its own too: nothing is offered that would not be done */
        { QFile v(file(60)); CHECK(v.open(QIODevice::WriteOnly)); v.write(plainMp4(60)); } w->hide(); w->show(); views->setCurrentRow(6);
        /* all are here: a joined video can be made again, where the user wants it. The one that is no video stays alone */
        pick(59); pick(60, Qt::ShiftModifier); CHECK(text(60, 3) == saved_text && plan->text() == QString::fromUtf8("2 kay\xC4\xB1ttan tek video \xC3\xA7\xC4\xB1kacak, uzunlu\xC4\x9Fu 2 dk") && go->isEnabled() && go->text() == QString::fromUtf8("Birle\xC5\x9Ftir (2)"));
        { QFile v(file(61)); CHECK(v.open(QIODevice::WriteOnly)); v.write(plainMp4(61)); } w->hide(); w->show(); views->setCurrentRow(6); pick(60); pick(61, Qt::ShiftModifier);
        const QStringList taken = QDir(camera_folder).entryList({ "*.mp4" }, QDir::Files); CHECK(taken.size() == 1 && QFile::copy(camera_folder + '/' + taken.value(0), folder + '/' + taken.value(0)));      /* a video of these recordings, with the name that would be offered */
        QString begin, offered; const QString chosen = dir + "/chosen.mp4";
        soon([&] { for (QWidget *q : QApplication::topLevelWidgets()) if (QFileDialog *f = qobject_cast<QFileDialog *>(q)) { begin = f->directory().path(); QLineEdit *n = f->findChild<QLineEdit *>("fileNameEdit"); offered = n->text(); n->setText(chosen); QMetaObject::invokeMethod(f, "accept"); return !f->isVisible(); } return false; });
        const QString current = QDir::currentPath(); go->click(); w->hide(); CHECK(QDir::currentPath() == current && begin == folder && offered == QString(taken.value(0)).replace(".mp4", " (2).mp4") && QFile::remove(folder + '/' + taken.value(0)));
        CHECK(wait([&] { return QFile::exists(chosen); })); pause(2500); w->show(); views->setCurrentRow(6);     /* what came of it is said when the window is open again */
        CHECK(wait([&] { return QFile::exists(chosen) && now->text().contains(QString::fromUtf8("Yaz\xC4\xB1lan birle\xC5\x9Fik video: 1")); }) && text(60, 3) == saved_text && text(61, 3) == saved_text);
        pick(61); w->grab().save(dir + "/window-joined.png");
        join->setCurrentIndex(0); emit join->activated(0);
        for (int row : { 59, 60, 61 }) QFile::remove(file(row)); for (const QString &v : QDir(camera_folder).entryList({ "*.mp4", "joined.txt" }, QDir::Files)) QFile::remove(camera_folder + '/' + v);
        w->hide(); w->show(); views->setCurrentRow(6); CHECK(text(60, 3).isEmpty());
    }
    /* all of them; what is coming in is named, and the queue shows it on top */
    views->setCurrentRow(1); CHECK(rows->rowCount() == 302 && text(299, 1).startsWith(d + "  00:50"));
    QAbstractButton *fresh = button(w, QString::fromUtf8("\xC4\xB0ndirilmeyenleri")); fresh->click(); CHECK(go->text().contains("(299)"));   /* one is copied from its preview */
    go->click();
    CHECK(wait([&] { return now->isVisible() && now->text().contains("MB"); }));
    CHECK(now->text().startsWith(QString::fromUtf8("\xC5\x9Eu an iniyor: ") + name + ", " + d + " 0") && now->text().contains("/ 0,2 MB)"));
    views->setCurrentRow(0);
    CHECK(!go->isEnabled() && !table->isColumnHidden(0) && rows->rowCount() == 298 && text(0, 0) == name && text(0, 1).startsWith(d + "  0") && text(5, 3) == waiting_text && text(5, 1) < text(6, 1) && cams->item(0)->text().endsWith(QString::fromUtf8(" kald\xC4\xB1")) && !cams->item(3)->text().contains(QString::fromUtf8("kald\xC4\xB1")));
    CHECK(wait([&] { return bar->text().startsWith("6 /") && text(297, 3) == saved_text; }, 90000) && text(0, 3) != waiting_text && text(1, 3) == waiting_text);
    w->grab().save(dir + "/window-queue.png");
    CHECK(wait([&] { return awake == (ES_CONTINUOUS | ES_SYSTEM_REQUIRED); }));
    { const int n = rows->rowCount(); pick(50); pick(52, Qt::ShiftModifier); CHECK(some->isEnabled() && !del->isEnabled()); some->click(); CHECK(rows->rowCount() == n - 3 && bar->text().contains("/ 295 ")); }
    { QStringList seen; bool on = false; soon([&] { for (QWidget *m : QApplication::topLevelWidgets()) if (m->objectName() == "camera_menu") { seen = entries(static_cast<QMenu *>(m)); on = static_cast<QMenu *>(m)->actions()[0]->isEnabled(); m->close(); return true; } return false; });
      emit cams->customContextMenuRequested(cams->visualItemRect(cams->item(0)).center()); CHECK(seen.size() == 1 && seen[0].startsWith("Bu kamera") && on); }
    { QStringList seen; soon([&] { for (QWidget *m : QApplication::topLevelWidgets()) if (m->objectName() == "clip_menu") { seen = entries(static_cast<QMenu *>(m)); m->close(); return true; } return false; });
      pick(rows->rowCount() - 1); emit table->customContextMenuRequested(table->visualRect(rows->index(rows->rowCount() - 1, 1)).center()); CHECK(seen.size() == 5 && seen[0] == QString::fromUtf8("A\xC3\xA7") && seen[1] == show_text); }
    /* the longest texts have room in each language */
    QComboBox *join = w->findChild<QComboBox *>("join"); QLabel *plan = w->findChild<QLabel *>("plan"); const int width = w->width();
    const auto fits = [&](const QString &way, const QString &length, const QString &said) {
        QCoreApplication::processEvents(); QCoreApplication::processEvents();
        CHECK(join->currentText() == way && join->itemText(6) == length && plan->text() == said);
        const QComboBox *folders = w->findChild<QComboBox *>("folders"); CHECK(folders && folders->width() >= folders->sizeHint().width());
        for (QWidget *x : w->findChildren<QWidget *>()) if (x->isVisible() && x->parentWidget() == w && (qobject_cast<QAbstractButton *>(x) || qobject_cast<QDateTimeEdit *>(x))) CHECK(x->width() >= x->sizeHint().width());
        CHECK(join->width() >= join->sizeHint().width() && plan->width() >= plan->sizeHint().width() && w->width() == width && w->minimumSizeHint().width() <= width);
    };
    /* the same in the list of all recordings, where the range has dates */
    const auto fits_all = [&](const char *label, const char *picture) {
        views->setCurrentRow(1); pick(5); pick(12, Qt::ShiftModifier); QCoreApplication::processEvents(); QCoreApplication::processEvents(); QLabel *l = nullptr; for (QLabel *x : w->findChildren<QLabel *>()) if (x->text() == QString::fromUtf8(label)) l = x;
        CHECK(l && l->isVisible() && l->width() >= l->sizeHint().width() && !plan->text().trimmed().isEmpty() && plan->width() >= plan->sizeHint().width() && w->width() == width && w->minimumSizeHint().width() <= width);
        for (QDateTimeEdit *x : { static_cast<QDateTimeEdit *>(from_day), static_cast<QDateTimeEdit *>(to_day), static_cast<QDateTimeEdit *>(from), static_cast<QDateTimeEdit *>(to) }) CHECK(x->isVisible() && x->width() >= x->sizeHint().width());
        w->grab().save(dir + picture); views->setCurrentRow(6); CHECK(!l || l->text() != QString::fromUtf8(label)); pick(5); pick(12, Qt::ShiftModifier);
    };
    set.setValue("join/manual", 4); set.setValue("join/manual_minutes", 30); { QEvent e(QEvent::LanguageChange); QCoreApplication::sendEvent(w, &e); }
    views->setCurrentRow(6); pick(5); pick(12, Qt::ShiftModifier);
    fits(QString::fromUtf8("Her 30 dakikal\xC4\xB1k dilim i\xC3\xA7in bir video"), QString::fromUtf8("Yakla\xC5\x9F\xC4\xB1k 60 dakikal\xC4\xB1k videolar"), QString::fromUtf8("4 kay\xC4\xB1ttan 2 video \xC3\xA7\xC4\xB1kacak, en uzunu 2 dk  -  Ayr\xC4\xB1 klip olarak kalacak kay\xC4\xB1t: 4")); w->grab().save(dir + "/window-tr.png"); fits_all("Tarih ve saat aral\xC4\xB1\xC4\x9F\xC4\xB1", "/all-tr.png");
    button(w, QString::fromUtf8("T\xC3\xBCm\xC3\xBCn\xC3\xBC iptal"))->click();
    CHECK(wait([&] { return awake == ES_CONTINUOUS; }));
    CHECK(!button(w, QString::fromUtf8("T\xC3\xBCm\xC3\xBCn\xC3\xBC iptal"))->isEnabled() && !now->isVisible());
    const auto day_name = [&](QLocale::Language l) { return QLocale(l).toString(QDate::currentDate().addDays(-4), QLocale::LongFormat); };
    languages->show(); click(languages, english); QCoreApplication::processEvents(); CHECK(w->windowTitle() == "SD card recordings" && recordings->text() == "SD card recordings" && views->item(6)->text().startsWith(day_name(QLocale::English) + "\n") && rows->headerData(2, Qt::Horizontal).toString() == "Length");
    fits("One video for each slot of 30 minutes", "Videos of about 60 minutes", "4 recordings will make 2 videos, the longest 2 min  -  Kept as separate clips: 4"); w->grab().save(dir + "/window-en.png"); fits_all("Date and time range", "/all-en.png");
    languages->show(); click(languages, zh); pause(100);
    CHECK(w->windowTitle() == QString::fromUtf8("SD \xE5\x8D\xA1\xE5\xBD\x95\xE5\x83\x8F"));
    CHECK(views->item(6)->text().startsWith(day_name(QLocale::Chinese) + "\n"));
    CHECK(!w->testAttribute(Qt::WA_QuitOnClose));
    fits(QString::fromUtf8("\xE6\xAF\x8F\xE4\xB8\xAA 30 \xE5\x88\x86\xE9\x92\x9F\xE6\x97\xB6\xE6\xAE\xB5\xE5\x90\x88\xE5\xB9\xB6\xE4\xB8\xBA\xE4\xB8\x80\xE4\xB8\xAA\xE8\xA7\x86\xE9\xA2\x91"), QString::fromUtf8("\xE7\xBA\xA6 60 \xE5\x88\x86\xE9\x92\x9F\xE7\x9A\x84\xE8\xA7\x86\xE9\xA2\x91"), QString::fromUtf8("4 \xE4\xB8\xAA\xE5\xBD\x95\xE5\x83\x8F\xE5\xB0\x86\xE5\x90\x88\xE5\xB9\xB6\xE4\xB8\xBA 2 \xE4\xB8\xAA\xE8\xA7\x86\xE9\xA2\x91\xEF\xBC\x8C\xE6\x9C\x80\xE9\x95\xBF 2 \xE5\x88\x86\xE9\x92\x9F  -  \xE4\xBF\x9D\xE7\x95\x99\xE4\xB8\xBA\xE5\x8D\x95\xE7\x8B\xAC\xE7\x89\x87\xE6\xAE\xB5\xE7\x9A\x84\xE5\xBD\x95\xE5\x83\x8F\xEF\xBC\x9A" "4 \xE4\xB8\xAA")); w->grab().save(dir + "/window-zh.png"); fits_all("\xE6\x97\xA5\xE6\x9C\x9F\xE5\x92\x8C\xE6\x97\xB6\xE9\x97\xB4\xE8\x8C\x83\xE5\x9B\xB4", "/all-zh.png");
    join->setCurrentIndex(0); emit join->activated(0);
    /* one folder for the camera: the next recording goes there, those from before are still known */
    { QComboBox *folders = w->findChild<QComboBox *>("folders"); CHECK(folders && folders->count() == 2 && folders->currentIndex() == 0); if (!folders) return 1;
      CHECK(text(20, 3).isEmpty()); const QString top = dir + "/clips/" + name + " [some.model 123456789]/", file = d + '_' + text(20, 1).replace(':', '-') + f.fileName().right(19); const auto known = [&] { return views->item(6)->text().section('\n', 1); }; const QString was = known();
      folders->setCurrentIndex(1); emit folders->activated(1); CHECK(known() == was); pick(20); go->click();
      CHECK(wait([&] { return QFile::exists(top + file) && !text(20, 3).isEmpty() && !now->isVisible(); }) && known() != was);
      const QString more = known(); folders->setCurrentIndex(0); emit folders->activated(0); w->hide(); w->show(); CHECK(known() == more && !QFile::exists(top + d + '/' + file)); }
    cams->setCurrentRow(2); CHECK(views->count() == 2 && rows->rowCount() == 0);
    /* what was downloaded is there without the camera: of one that is not connected, and of one that is not in the app any more */
    {
        languages->show(); click(languages, turkish); QCoreApplication::processEvents();
        const int minutes = QDateTime(QDate(2020, 1, 2), QTime(3, 0)).offsetFromUtc() / 60; const QString zone = QString::asprintf("%c%02d%02d", minutes < 0 ? '-' : '+', qAbs(minutes) / 60, qAbs(minutes) % 60);
        const QString mine = dir + "/clips/Zeta_i_ [some.model 555]/2020-01-02_03-04-05" + zone + "-555.mp4", old = dir + "/clips/" + QString::fromUtf8("Kap\xC4\xB1") + " [old.model 4242]/2020-01-02/2020-01-02_03-04-05" + zone + ".mp4";
        for (const QString &n : { mine, old }) { QDir().mkpath(QFileInfo(n).path()); QFile v(n); CHECK(v.open(QIODevice::WriteOnly)); v.write("x"); }
        w->hide(); w->show(); CHECK(cams->count() == 5);
        cams->setCurrentRow(3); CHECK(views->count() == 3 && rows->rowCount() == 1 && text(0, 3) == saved_text && text(0, 2).isEmpty() && connect_button->isVisible() && !now->isVisible());
        QAbstractButton *include = button(w, "Bu kameray"), *forget = button(w, "Listeden"); CHECK(include && forget && !forget->isVisible()); if (!include || !forget) return 1;
        CHECK(include->isChecked()); include->click(); cams->setCurrentRow(2); CHECK(include->isChecked()); cams->setCurrentRow(3); CHECK(!include->isChecked()); include->click();     /* its setting is there too */
        cams->setCurrentRow(4); CHECK(cams->item(4)->text() == QString::fromUtf8("Kap\xC4\xB1\nArt\xC4\xB1k uygulamada yok") && rows->rowCount() == 1 && text(0, 3) == saved_text && forget->isVisible() && !connect_button->isVisible());
        CHECK(now->isVisible() && now->text() == QString::fromUtf8("Bu kamera art\xC4\xB1k uygulamada g\xC3\xB6r\xC3\xBCnm\xC3\xBCyor. Listede, daha \xC3\xB6nce ondan indirilen kay\xC4\xB1tlar var."));
        QCoreApplication::processEvents(); CHECK(cams->geometry().bottom() < table->mapTo(w, QPoint()).y() && cams->visualItemRect(cams->item(4)).bottom() < cams->viewport()->height());     /* a second row of cards has room */
        w->grab().save(dir + "/window-past.png");
        QString said; const auto say = [&](const QString &text) { said.clear(); soon([&said, text] { for (QWidget *q : QApplication::topLevelWidgets()) if (q->objectName().startsWith("ask_")) { for (QLabel *l : q->findChildren<QLabel *>("qt_msgbox_label")) said = l->text(); if (QAbstractButton *b = button(q, text)) b->click(); else q->close(); return true; } return false; }); };
        pick(0); say(QString::fromUtf8("\xC4\xB0ptal")); del->click(); CHECK(said.contains(QString::fromUtf8("Bunlar\xC4\xB1n 1 tanesi kameran\xC4\xB1n listesinde yok")) && QFile::exists(old));
        say(QString::fromUtf8("\xC4\xB0ptal")); forget->click(); CHECK(said.startsWith(QString::fromUtf8("Kap\xC4\xB1 art\xC4\xB1k uygulamada g\xC3\xB6r\xC3\xBCnm\xC3\xBCyor.")) && cams->count() == 5);
        say("Listeden"); forget->click(); CHECK(cams->count() == 4 && QFile::exists(old) && !forget->isVisible()); w->hide(); w->show(); CHECK(cams->count() == 4);
        /* from a card, for the camera that is not connected */
        cams->setCurrentRow(3); QAbstractButton *import = button(w, "Karttan"); CHECK(import && import->isEnabled()); if (!import) return 1;
        const QString card = dir + "/card"; const qint64 first = QDateTime(QDate(2020, 1, 2), QTime(3, 0, 5)).toSecsSinceEpoch();
        for (int i = 0; i < 3; i++) { const qint64 t = first + i * 60; const QString n = card + "/MIJIA_RECORD_VIDEO/2020010203/" + QString("0%1M05S_%2.mp4").arg(i).arg(t); QDir().mkpath(QFileInfo(n).path()); QFile v(n); CHECK(v.open(QIODevice::WriteOnly)); v.write(plainMp4(i)); }
        const auto choose = [&](const QString &folder, const QString &answer) { soon([folder] { for (QWidget *q : QApplication::topLevelWidgets()) if (QFileDialog *f = qobject_cast<QFileDialog *>(q)) { f->findChild<QLineEdit *>("fileNameEdit")->setText(folder); QMetaObject::invokeMethod(f, "accept"); return !f->isVisible(); } return false; });
            soon([&said, answer] { for (QWidget *q : QApplication::topLevelWidgets()) if (q->objectName() == "ask_import") { CHECK(static_cast<QMessageBox *>(q)->textFormat() == Qt::PlainText); for (QLabel *l : q->findChildren<QLabel *>("qt_msgbox_label")) said = l->text(); q->grab().save("ask-import.png"); if (QAbstractButton *b = button(q, answer)) b->click(); else q->close(); return true; } return false; }); import->click(); };
        const auto zeta = [&] { return QDir(dir + "/clips/Zeta_i_ [some.model 555]").entryList({ "2020*" }).size() - 1; };      /* the folder of the day */
        said.clear(); choose(dir + "/config", "Kapat"); CHECK(said.startsWith(QString::fromUtf8("Orada kay\xC4\xB1t bulunamad\xC4\xB1.")));
        said.clear(); choose(card, QString::fromUtf8("\xC4\xB0ptal")); CHECK(said.contains(QString::fromUtf8("Kartta 3 kay\xC4\xB1t bulundu (2020-01-02 ile 2020-01-02 aras\xC4\xB1).")) && said.contains(QString::fromUtf8("Bunlar\xC4\xB1n 3 tanesi (0,0 GB)")) && said.contains("Zeta<i>") && said.contains("Kartta hi") && said.contains(QString::fromUtf8("ait olup olmad\xC4\xB1\xC4\x9F\xC4\xB1 bilinmiyor")) && zeta() == 0 && rows->rowCount() == 1);
        said.clear(); choose(card, QString::fromUtf8("\xC4\xB0\xC3\xA7" "e aktar")); CHECK(wait([&] { return rows->rowCount() == 4; }) && wait([&] { return import->isEnabled(); }) && now->text() == QString::fromUtf8("Karttan i\xC3\xA7" "e aktar\xC4\xB1ld\xC4\xB1: Zeta<i>, 3 / 3") && zeta() == 1 && !error->isVisible()); w->grab().save(dir + "/window-import.png"); w->hide(); w->show(); CHECK(!now->isVisible()); cams->setCurrentRow(3);
        for (int i = 0; i < 4; i++) CHECK(text(i, 3) == saved_text);
        said.clear(); choose(card, "Kapat"); CHECK(said.contains(QString::fromUtf8("Hepsi zaten bilgisayarda.")));
        /* a card with very many recordings, when there is not enough memory for them: that is said, and not that there are none */
        {
            const QString many = dir + "/card-many"; QDir().mkpath(many); const auto le = [](quint32 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<const char *>(&v), 4); };
            for (int i = 0; i < 25; i++) { QByteArray d = box("ftyp", "iso5" + n4({ 0 })) + box("moov", "index"); for (int k = 0; k < 10000; k++) d += box("uuid", QByteArray("mike_index\0\0\0\0\0\0", 16) + le(0) + le(quint32(1600000000 + i * 10000 + k)) + le(0x13C) + le(quint32(d.size())) + le(57) + QByteArray(12, 0)) + 'x';
                QFile v(many + QString("/video_%1_0_10_20200913122640_20200913122640.mp4").arg(i, 4, 10, QChar('0'))); CHECK(v.open(QIODevice::WriteOnly) && v.write(d) == d.size()); }
            std::unique_ptr<LowMemory> low; bool warns = false;
            soon([&] { for (QWidget *q : QApplication::topLevelWidgets()) if (QFileDialog *f = qobject_cast<QFileDialog *>(q)) { f->findChild<QLineEdit *>("fileNameEdit")->setText(many); QMetaObject::invokeMethod(f, "accept"); if (f->isVisible()) return false; low.reset(new LowMemory(8 << 20)); return true; } return false; });
            said.clear(); soon([&] { for (QWidget *q : QApplication::topLevelWidgets()) if (q->objectName() == "ask_import") { low.reset(); for (QLabel *l : q->findChildren<QLabel *>("qt_msgbox_label")) said = l->text(); warns = static_cast<QMessageBox *>(q)->icon() == QMessageBox::Warning; QAbstractButton *b = button(q, "Kapat"); CHECK(b && q->findChildren<QAbstractButton *>().size() == 1); if (b) b->click(); return true; } return false; });
            import->click(); CHECK(said == QString::fromUtf8("Kart okunamad\xC4\xB1: bellek yetersiz") && warns); CHECK(QDir(many).removeRecursively());
        }
        /* one of two recordings does not fit into memory: the other one comes, and the reason is told */
        {
            const QString large = dir + "/card-large"; QDir().mkpath(large); const auto le = [](quint32 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<const char *>(&v), 4); }; const QByteArray whole = fragmentMp4(1); const int head = whole.indexOf("moof") - 4; const quint32 size = 48 << 20;
            const auto mark = [&](quint32 start, quint32 at) { return box("uuid", QByteArray("mike_index\0\0\0\0\0\0", 16) + le(0) + le(start) + le(0x13C) + le(at) + le(quint32(56 + whole.size() - head)) + QByteArray(12, 0)) + whole.mid(head); };
            { QFile v(large + "/video_0000_0_10_20200913122640_20200913122740.mp4"); CHECK(v.open(QIODevice::WriteOnly) && v.write(whole.left(head) + mark(1600000000, quint32(head)))); }
            { QFile v(large + "/video_0001_0_10_20200913122740_20200913122840.mp4"); const QByteArray begin = box("ftyp", "iso5" + n4({ 0 })); CHECK(v.open(QIODevice::WriteOnly) && v.write(begin + n4({ size }) + "moov") && v.seek(begin.size() + qint64(size)) && v.write(mark(1600000060, quint32(begin.size()) + size))); }
            { const LowMemory low(32 << 20); choose(large, QString::fromUtf8("\xC4\xB0\xC3\xA7" "e aktar")); CHECK(wait([&] { return import->isEnabled(); })); }
            CHECK(now->text().endsWith("Zeta<i>, 1 / 2") && error->isVisible() && error->text().endsWith(QString::fromUtf8(": 1 (bellek yetersiz)")) && !error->text().contains("durdu"));
            CHECK(QDir(large).removeRecursively()); for (const QString &day : QDir(dir + "/clips/Zeta_i_ [some.model 555]").entryList({ "2020-09-1*" })) CHECK(QDir(dir + "/clips/Zeta_i_ [some.model 555]/" + day).removeRecursively()); w->hide(); w->show(); cams->setCurrentRow(3);
        }
        /* the card of another camera */
        { const QString n = dir + "/clips/other.model [other.model 987]/2020-01-02_03-01-30" + zone + ".mp4"; QDir().mkpath(QFileInfo(n).path()); QFile v(n); CHECK(v.open(QIODevice::WriteOnly)); v.close(); w->hide(); w->show(); cams->setCurrentRow(2); CHECK(rows->rowCount() == 1);
          said.clear(); choose(card, QString::fromUtf8("\xC4\xB0ptal")); CHECK(said.contains(QString::fromUtf8("Dikkat: Kart bu kameran\xC4\xB1n de\xC4\x9Fil, Zeta<i> kameras\xC4\xB1n\xC4\xB1n gibi g\xC3\xB6r\xC3\xBCn\xC3\xBCyor.")) && rows->rowCount() == 1); QFile::copy("ask-import.png", dir + "/ask-import.png"); CHECK(QDir(QFileInfo(n).path()).removeRecursively()); }
        CHECK(QDir(dir + "/clips/Zeta_i_ [some.model 555]/2020-01-02").removeRecursively());
        CHECK(QFile::remove(mine)); w->hide(); w->show(); CHECK(!now->isVisible()); cams->setCurrentRow(3); CHECK(views->count() == 2 && rows->rowCount() == 0); cams->setCurrentRow(2);
    }
    /* a camera that is not playing is opened from the window */
    languages->show(); click(languages, turkish); QCoreApplication::processEvents();
    cams->setCurrentRow(3);
    CHECK(connect_button->isVisible() && connect_button->isEnabled() && cell.plays == 0);
    /* it follows the main window: nothing to connect while the video is there, and nothing to press while it is on its way */
    { cell.show(); cell.hide(); const auto card = [&] { return cams->item(3)->text().section('\n', 1); }; const int was = cell.con.state; const QString idle = card(); CHECK(idle == QString::fromUtf8("Ba\xC4\x9Fl\xC4\xB1 de\xC4\x9Fil"));
      cell.con.state = 10; CHECK(wait([&] { return !connect_button->isVisible(); }) && card() == "Liste bekleniyor" && !error->isVisible()); w->grab().save(dir + "/window-list.png");
      for (int state : { 6, 7, 9 }) { cell.con.state = 2; CHECK(wait([&] { return connect_button->isVisible() && connect_button->isEnabled() && card() == idle; })); cell.con.state = state; CHECK(wait([&] { return connect_button->isVisible() && !connect_button->isEnabled(); }) && card() == QString::fromUtf8("Ba\xC4\x9Flan\xC4\xB1yor...")); }
      cell.con.state = was; CHECK(wait([&] { return connect_button->isEnabled() && card() == idle; })); }
    connect_button->click(); CHECK(cell.plays == 1 && !connect_button->isEnabled());
    QCoreApplication::processEvents(); w->grab().save(dir + "/window-connect.png");
    void *dev3[3] = { const_cast<char *>("555"), nullptr, const_cast<char *>("some.model") }, *s3 = x_open(dev3, nullptr);
    CHECK(x_rdt_send(s3, &six, 4) == 0 && wait([&] { return views->count() == 7 && !connect_button->isVisible(); }) && views->currentRow() == 2);
    pause(2200); CHECK(x_close(s3) == 7);           /* the state is looked at every 2 s */
    /* and by a download from its list */
    CHECK(wait([&] { return connect_button->isVisible(); })); cell.con.state = 5; CHECK(wait([&] { return connect_button->isEnabled(); }));
    /* it wants its PIN code: that is trouble when a download waits for it. One that is offline is nothing unusual */
    connect_button->click(); CHECK(cell.plays == 1 && error->isVisible() && error->text().contains("PIN")); pause(2500); CHECK(unmarked());
    cell.con.state = 10; CHECK(wait([&] { return !error->isVisible(); })); cell.con.state = 5; CHECK(wait([&] { return error->isVisible(); }));       /* the video is there after all */
    views->setCurrentRow(6); pick(rows->rowCount() - 1); go->click(); CHECK(cell.plays == 1 && wait([&] { return marked("Zeta<i>: Kamera PIN"); }) && !recordings->toolTip().contains("<i>")); cell.con.state = 11; CHECK(wait([&] { return unmarked(); }));
    cell.con.state = 2; connect_button->click();
    CHECK(cell.plays == 2 && !connect_button->isEnabled() && now->isVisible() && now->text().endsWith(": Zeta<i>"));
    /* a preview that is not there yet can be cancelled */
    pick(0); CHECK(play->text() == QString::fromUtf8("\xC3\x96nizle")); play->click(); CHECK(play->isEnabled() && play->text() == QString::fromUtf8("\xC4\xB0ptal") && picture->text() == QString::fromUtf8("Ba\xC4\x9Flan\xC4\xB1yor..."));
    play->click(); CHECK(play->text() == QString::fromUtf8("\xC3\x96nizle"));
    pause(2500); CHECK(marked("Zeta<i>: Kamera PIN")); cell.con.state = 11; CHECK(wait([&] { return unmarked(); }));     /* still, until it is connected */ w->grab().save(dir + "/window-waiting.png");
    /* next check time and "Check now" for a camera that is not playing */
    {
        QLabel *next_check = w->findChild<QLabel *>("next_check"); QPushButton *check_now = w->findChild<QPushButton *>("check_now");
        CHECK(next_check && check_now && !next_check->isVisible() && !check_now->isVisible());
        if (next_check && check_now) {
            FakeCell check_cam("888", "CheckCam", 11); check_cam.show(); check_cam.hide();
            CHECK(wait([&] { return cams->count() == 5; }));
            int row8 = -1; for (int i = 0; i < cams->count(); i++) if (cams->item(i)->data(Qt::UserRole).toByteArray() == "888") row8 = i;
            CHECK(row8 >= 0); if (row8 >= 0) cams->setCurrentRow(row8);
            QComboBox *mode = nullptr; for (QComboBox *b : w->findChildren<QComboBox *>()) if (b->count() == 3) mode = b;
            QAbstractButton *auto_open = button(w, QString::fromUtf8("Oynat\xC4\xB1lmayan")), *include = button(w, "Bu kameray");
            CHECK(mode && auto_open && include && !next_check->isVisible() && !check_now->isVisible());
            if (mode && auto_open && include) {
                mode->setCurrentIndex(1); emit mode->activated(1); auto_open->click();
                CHECK(wait([&] { return error->isVisible() && error->text().contains("CheckCam") && next_check->isVisible() && check_now->isVisible(); }));
                const auto check_lang = [&](const QString &prefix, const QString &btn, const char *shot) {
                    QCoreApplication::processEvents(); QCoreApplication::processEvents();
                    CHECK(next_check->isVisible() && next_check->text().startsWith(prefix) && next_check->text().size() == prefix.size() + 5);
                    CHECK(check_now->isVisible() && check_now->isEnabled() && check_now->text() == btn);
                    CHECK(next_check->width() >= next_check->sizeHint().width() && check_now->width() >= check_now->sizeHint().width() && w->width() == width);
                    w->grab().save(dir + shot);
                };
                check_lang("Sonraki denetim: ", QString::fromUtf8("\xC5\x9Eimdi denetle"), "/window-nextcheck-tr.png");
                languages->show(); click(languages, english); QCoreApplication::processEvents();
                check_lang("Next check: ", "Check now", "/window-nextcheck-en.png");
                languages->show(); click(languages, zh); pause(100);
                check_lang(QString::fromUtf8("\xE4\xB8\x8B\xE6\xAC\xA1\xE6\xA3\x80\xE6\x9F\xA5\xEF\xBC\x9A"), QString::fromUtf8("\xE7\xAB\x8B\xE5\x8D\xB3\xE6\xA3\x80\xE6\x9F\xA5"), "/window-nextcheck-zh.png");
                languages->show(); click(languages, turkish); QCoreApplication::processEvents();
                include->click(); CHECK(!next_check->isVisible() && !check_now->isVisible());
                include->click(); CHECK(next_check->isVisible() && check_now->isVisible());
                check_cam.con.state = 2; check_now->click();
                CHECK(check_cam.plays == 1 && !next_check->isVisible() && !check_now->isVisible());
                auto_open->click(); mode->setCurrentIndex(0); emit mode->activated(0);
            }
        }
    }
    /* a non-selected connected camera also includes saved recordings that are no longer on its SD card */
    {
        const int off = QDateTime(QDate(2020, 1, 2), QTime(3, 1, 30)).offsetFromUtc() / 60;
        const QString z = QString::asprintf("%c%02d%02d", off < 0 ? '-' : '+', qAbs(off) / 60, qAbs(off) % 60);
        const QString extra = dir + "/clips/other.model [other.model 987]/2020-01-02_03-01-30" + z + "-987.mp4";
        QDir().mkpath(QFileInfo(extra).path()); { QFile v(extra); CHECK(v.open(QIODevice::WriteOnly)); }
        w->hide(); w->show();
        int row2 = -1; for (int i = 0; i < cams->count(); i++) if (cams->item(i)->data(Qt::UserRole).toByteArray() == "987") row2 = i;
        CHECK(row2 > 0 && cams->currentRow() == 0 && x_rdt_send(s2, &six, 4) == 0);
        if (row2 > 0) {
            CHECK(wait([&] { return cams->item(row2)->text() == QString::fromUtf8("other.model\n301 kay\xC4\xB1t"); }));
            cams->setCurrentRow(row2);
            CHECK(views->item(1)->text() == QString::fromUtf8("T\xC3\xBCm kay\xC4\xB1tlar\n1 / 301 indirildi"));
            CHECK(QDir(QFileInfo(extra).path()).removeRecursively());
            w->hide(); w->show();
            CHECK(cams->item(row2)->text() == QString::fromUtf8("other.model\n300 kay\xC4\xB1t"));
        }
    }
    wait([&] { return minute.elapsed() > 66000; }, 66000); CHECK(minute.elapsed() > 66000 && last.stops == 0 && x_close(s5) == 7);
    void **late = reinterpret_cast<void **>(GetProcAddress(GetModuleHandleA("libmiss.dll"), "fake_late")); CHECK(late != nullptr); if (late) *late = s; app_bytes = 0;
    CHECK(x_close(s2) == 7 && x_close(s) == 7);
    CHECK(app_bytes == 0);                          /* the app would take it for a list */
    QMetaObject::invokeMethod(&app, "aboutToQuit"); pause(100);
    { QFile q(dir + "/config/XiaomiCameraViewerPatch/queue.txt"); CHECK(q.open(QIODevice::ReadOnly)); const QByteArray left = q.readAll(); CHECK(left.startsWith("555 ") && left.count('\n') == 1); }
    pause(300);
    printf("%d checks, %d failed\n", checks, fails);
    fflush(stdout);
    return fails != 0;
}
