#include "window.h"
#include "all_cameras.h"
#include "camera_settings.h"
#include "downloads.h"
#include "frame.h"
#include "icons.h"
#include "settings_window.h"
#include "text.h"
#include "titlebar.h"
#include "updates.h"
#include "update_window.h"
#include "view.h"
#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBoxLayout>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>

static const char TURKISH[] = "T\xC3\xBCrk\xC3\xA7" "e";
static HINSTANCE g_module;
static QString fileOf(HINSTANCE module)
{
    WCHAR path[1024];
    const DWORD n = GetModuleFileNameW(module, path, 1024);
    return n && n < 1024 ? QDir::fromNativeSeparators(QString::fromWCharArray(path, int(n))) : QString();
}
static Library *g_library;
static Connector *g_connector;
static bool g_layouts;                                          /* the main window is known, with its rooms */
static AllCameras *g_all;
static CameraSettings *g_settings;
static Updates *g_updates;
static UpdateBar *g_update_bar;

/* ---- the app's own windows ---- */

/* The user menu of the app is two menus, "QMenuMain" and, for its first row, "QMenuLanguage".
 * The row shows the current language in a label of its own. */
class Hook : public QObject {
public:
    explicit Hook(QObject *parent) : QObject(parent) {}

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::LanguageChange && o == qApp) text_app_language_changed();
        else if ((e->type() == QEvent::Polish || e->type() == QEvent::Show) && o->inherits("QMenu")) {
            QMenu *menu = static_cast<QMenu *>(o);
            if (menu->objectName() == QLatin1String("QMenuMain")) extendMain(menu);
            else if (menu->objectName() == QLatin1String("QMenuLanguage")) extendLanguages(menu);
        }
        else if (e->type() == QEvent::Show && o->objectName() == QLatin1String("page_mode_cbx_")) {
            QWidget *views = static_cast<QWidget *>(o);
            if (g_layouts) g_all->addButton(views);
            addButton(views);
            g_update_bar->attach(views);
            g_updates->shown(QDateTime::currentDateTimeUtc());
            g_update_bar->sync(m_update_window);
            frame_watch(views->window());
        }
        else if (e->type() == QEvent::Show && o->isWidgetType() && o->parent() && o->parent()->inherits("QStackedWidget")) extendAbout(static_cast<QWidget *>(o));
        else if (e->type() == QEvent::LanguageChange && o == m_about) aboutText();
        else if (e->type() == QEvent::LanguageChange && o == m_button) { titlebar_button(m_button, T("SD card recordings")); showTrouble(); }
        /* Sent whenever the app shows or hides a widget, also in a cell that is not on the page. */
        if ((e->type() == QEvent::ShowToParent || e->type() == QEvent::HideToParent) && o->objectName() == QLatin1String("record_btn_off_")) g_all->showRecording();
        if (e->type() == QEvent::MouseButtonPress && o->isWidgetType()) {
            g_connector->touched(static_cast<QWidget *>(o), QDateTime::currentDateTime());
            g_all->touched(static_cast<QWidget *>(o));
        }
        return frame_event(o, e) || titlebar_event(o, e) || (g_layouts && view_event(o, e));
    }

public:
    void openSettings()
    {
        g_connector->step(QDateTime::currentDateTime());    /* the window starts with all cameras */
        if (!m_settings_window) m_settings_window = settings_window(g_library, g_settings);
        bring(m_settings_window);
    }

    void openUpdates(bool fromButton)
    {
        g_update_bar->hideFirstNotice();
        if (!m_update_window) m_update_window = update_window(g_updates);
        bring(m_update_window);
        if (fromButton) g_updates->pressed(QDateTime::currentDateTimeUtc());
    }

    void syncUpdates()
    {
        g_update_bar->sync(m_update_window);
        const QString before = g_updates->installedBefore();
        if (!before.isEmpty() && g_all->say(T("Patch %1 is installed").arg(before))) g_updates->installedTold();
        if (!g_updates->broken()) m_broken_told = false;
        else if (!m_broken_told) m_broken_told = g_all->say(update_broken_text(g_updates));
    }

    /* What was changed in the cameras while the window is closed, for example when one is online again. */
    void showSettingsNews()
    {
        const QString news = settings_news(g_library, g_settings, m_settings_window);
        if (!news.isEmpty() && g_all->say(news)) settings_told();
    }

    /* The button gets a red frame and a dot while something needs the user, and tells what. */
    void showTrouble()
    {
        if (!m_button) return;
        QStringList lines = downloads_trouble(g_library, g_connector, m_window);
        for (QString &l : lines) l = l.toHtmlEscaped();             /* a name is never taken for HTML */
        const QString tip = lines.isEmpty() ? QString() : "<p>" + lines.join("</p><p>") + "</p>";
        if (tip == m_button->toolTip()) return;
        if (tip.isEmpty() != m_button->toolTip().isEmpty()) mark(!tip.isEmpty());
        m_button->setToolTip(tip);
    }

private:
    void mark(bool on)
    {
        m_button->setIconSize(QSize(16, 16));
        m_button->setIcon(picture_icon(CardPicture, m_button->devicePixelRatioF(), on));
        m_button->setStyleSheet(QString("QToolButton{color:#ffffff;background:transparent;border:1px solid %1;border-radius:4px;padding:0 10px;font-size:12px}QToolButton:hover{background:#00bc9c}").arg(on ? "#ff5252" : "#00bc9c"));
    }

    /* In the title bar of the main window, where it cannot be overlooked. */
    void addButton(QWidget *views)
    {
        QBoxLayout *line = views->parentWidget() ? qobject_cast<QBoxLayout *>(views->parentWidget()->layout()) : nullptr;
        if (m_button || !line || line->indexOf(views) < 0) return;
        m_button = new QToolButton(views->parentWidget());
        m_button->setObjectName("recordings_button");
        mark(false);
        m_button->setFixedHeight(26);
        m_button->setFocusPolicy(Qt::NoFocus);
        titlebar_button(m_button, T("SD card recordings"));
        connect(m_button.data(), &QToolButton::clicked, this, [this] { open(); });
        line->insertWidget(line->indexOf(views), m_button);
        titlebar_fit(views);
        titlebar_resize_live(views->window());
        showTrouble();
    }

    void extendMain(QMenu *menu)
    {
        m_main = menu;
        if (!m_downloads || m_downloads->parent() != menu) {
            m_downloads = new QAction(menu);
            /* Below "manage files"; the app keeps pointers to its entries, so the place is free. */
            m_layouts = new QAction(menu);
            m_layouts->setVisible(g_layouts);
            m_settings = new QAction(menu);
            const bool settings = bool(g_all->openSettings);
            m_settings->setVisible(settings);
            m_updates = new QAction(menu);
            const QString next = QCoreApplication::translate("FaceMenu", "QMenuManageDevices");
            QAction *before = nullptr;
            for (QAction *a : menu->actions()) if (a->text() == next) before = a;
            if (!before) menu->addSeparator();
            menu->insertAction(before, m_downloads);            /* without the entry below, at the end */
            menu->insertSeparator(before);
            menu->insertAction(before, m_settings);
            menu->insertSeparator(before)->setVisible(settings);
            menu->insertAction(before, m_layouts);
            menu->insertSeparator(before)->setVisible(g_layouts);
            menu->insertAction(before, m_updates);
            if (before) menu->insertSeparator(before);
            connect(m_settings.data(), &QAction::triggered, this, [this] {
                if (m_main) QCoreApplication::postEvent(m_main, new QEvent(QEvent::Leave));
                openSettings();
            });
            connect(m_layouts.data(), &QAction::triggered, this, [this] {
                if (m_main) QCoreApplication::postEvent(m_main, new QEvent(QEvent::Leave));
                QTimer::singleShot(0, this, [] { view_menu(QCursor::pos()); });
            });
            connect(m_updates.data(), &QAction::triggered, this, [this] {
                if (m_main) QCoreApplication::postEvent(m_main, new QEvent(QEvent::Leave));
                openUpdates(false);
            });
            connect(m_downloads.data(), &QAction::triggered, this, [this] {
                /* The app closes the rest of its menu after the pointer has left it. */
                if (m_main) QCoreApplication::postEvent(m_main, new QEvent(QEvent::Leave));
                open();
            });
        }
        m_downloads->setText(T("SD card recordings"));
        m_settings->setText(T("Camera settings"));
        m_layouts->setText(T("Camera layouts"));
        m_updates->setText(T("About the patch and updates"));
        showLanguage();
        if (menu->isVisible()) menu->resize(menu->sizeHint());
    }

    /* The page "About" in the settings of the app (0x467690) has no names, so it is known by its rows: the logo, the
     * version, a button, three links, a button, the copyright. Below them it is told that the app is patched. */
    void extendAbout(QWidget *page)
    {
        QGridLayout *rows = qobject_cast<QGridLayout *>(page->layout());
        if (!rows || page->findChild<QLabel *>("patch_about")) return;
        const auto at = [rows](int row) { QLayoutItem *i = rows->itemAtPosition(row, 0); return i ? i->widget() : nullptr; };
        QLabel *logo = qobject_cast<QLabel *>(at(0));
        const QLabel *version = qobject_cast<QLabel *>(at(4));
        if (!logo || !logo->pixmap() || at(3) != logo || !version || !version->text().contains('.') || !qobject_cast<QPushButton *>(at(5)) || !qobject_cast<QPushButton *>(at(7))) return;
        if (!at(6) || at(6)->findChildren<QLabel *>().size() != 3 || !at(8) || at(8)->findChildren<QLabel *>().size() != 1 || at(9)) return;
        /* The app enlarges a small picture to 160 x 160, puts its links that far apart, and its buttons have tiny texts.
         * Only the look is changed: the texts, the links and what the buttons do stay those of the app. */
        const QPixmap own(":/res/xiaomi/imgs/about_logo.png");
        if (!own.isNull() && own.width() < logo->pixmap()->width()) {
            logo->setPixmap(own);
            logo->setAlignment(Qt::AlignCenter);
            logo->setFixedHeight(own.height());
        }
        if (at(6)->layout()) at(6)->layout()->setSpacing(36);
        for (int row : { 5, 7 }) at(row)->setStyleSheet(at(row)->styleSheet() + "QPushButton{font-size:13px;color:rgb(50,50,50)}");
        at(8)->findChild<QLabel *>()->setStyleSheet("font-size:12px;color:rgb(127,127,127);");

        m_about = new QLabel(page);
        m_about->setObjectName("patch_about");
        m_about->setTextFormat(Qt::RichText);
        m_about->setAlignment(Qt::AlignCenter);
        m_about->setWordWrap(true);
        m_about->setStyleSheet("font-size:13px;color:rgb(50,50,50);");
        m_about->setOpenExternalLinks(false);
        /* The settings are a modal window, and no other one can be used before they are closed. The app waits for them in
         * a loop that only their own button ends (IMIChildWindow2::showDialog). With close() it would go on waiting until
         * the app ends, and then crash (0x464C14). */
        connect(m_about.data(), &QLabel::linkActivated, this, [this] {
            const QPointer<QWidget> settings = m_about ? m_about->window() : nullptr;
            QAbstractButton *x = settings ? settings->findChild<QAbstractButton *>("QPushButtonClose") : nullptr;
            if (!x) return;
            x->click();
            openAfter(settings, 20);
        });
        aboutText();
        rows->addWidget(m_about, 9, 0, 1, 12);
    }
    void openAfter(const QPointer<QWidget> &settings, int tries)
    {
        if (!settings || !settings->isVisible()) openUpdates(false);
        else if (tries) QTimer::singleShot(50, this, [this, settings, tries] { openAfter(settings, tries - 1); });
    }
    void aboutText()
    {
        m_about->setText(T("This app is patched (patch %1).").arg(g_updates->patch()).toHtmlEscaped() + " <a style=\"color:rgb(240,123,32)\" href=\"patch\">" + T("About the patch and updates").toHtmlEscaped() + "</a>");
    }

    void extendLanguages(QMenu *menu)
    {
        if (!m_turkish || m_turkish->parent() != menu) {
            QActionGroup *group = nullptr;
            m_english = nullptr;
            for (QAction *a : menu->actions()) {
                if (a->isSeparator()) continue;
                group = a->actionGroup();
                if (a->text() == QLatin1String("English")) m_english = a;
                /* Sent before the app's own handler runs, which then shows its texts everywhere. */
                connect(a, &QAction::toggled, this, [](bool on) { if (on) text_set_turkish(false); });
            }
            menu->addSeparator();
            m_turkish = new QAction(QString::fromUtf8(TURKISH), menu);
            m_turkish->setCheckable(true);
            if (group) m_turkish->setActionGroup(group);
            menu->addAction(m_turkish);
            connect(m_turkish.data(), &QAction::triggered, this, [this] {
                if (text_turkish()) return;
                text_set_turkish(true);
                /* The app changes to English, the language below the Turkish texts, and refreshes itself. */
                if (m_english) emit m_english->triggered(true);
                showLanguage();
            });
        }
        if (text_turkish()) m_turkish->setChecked(true);
        if (menu->isVisible()) menu->resize(menu->sizeHint());
    }

    void showLanguage()
    {
        if (!m_main || !text_turkish()) return;
        for (QLabel *l : m_main->findChildren<QLabel *>("QLabelSelectedLanguage"))
            if (l->text().endsWith('>')) l->setText(QString::fromUtf8(TURKISH) + " >");
    }

    void open()
    {
        g_connector->step(QDateTime::currentDateTime());    /* the window starts with all cameras */
        if (!m_window) m_window = downloads_window(g_library, g_connector);
        bring(m_window);
    }

    static void bring(QWidget *w)
    {
        w->showNormal();
        w->raise();
        w->activateWindow();
    }

    bool m_broken_told = false;
    QPointer<QMenu> m_main;
    QPointer<QAction> m_downloads, m_settings, m_layouts, m_updates, m_turkish, m_english;
    QPointer<QWidget> m_window, m_settings_window, m_update_window;
    QPointer<QToolButton> m_button;
    QPointer<QLabel> m_about;
};

/* Windows does not go to sleep by itself meanwhile, if the user wants that. The screen may turn off. */
static void keepAwake()
{
    static bool was;
    const bool on = g_library->working(QDateTime::currentDateTime()) && g_library->keepAwake();
    if (on != was) SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED : ES_CONTINUOUS);
    was = on;
}

/* Runs when the app creates its QApplication, before any window exists. */
static void start()
{
    text_init(g_module);
    g_library = new Library;
    g_connector = new Connector(g_library, qApp);
    g_layouts = view_start();
    g_all = new AllCameras(g_connector, qApp);
    g_settings = new CameraSettings(text_file(g_module, L"MODELS"), nullptr, text_file(g_module, L"UNTESTED"));     /* never deleted: a request can still be on its way */
    g_updates = new Updates(UpdateSource::from(text_file(g_module, L"UPDATE")), nullptr);
    g_updates->setPlace({ fileOf(nullptr), fileOf(g_module) });
    Hook *hook = new Hook(qApp);
    g_update_bar = new UpdateBar(g_updates, [hook](bool fromButton) { hook->openUpdates(fromButton); }, qApp);
    qApp->installEventFilter(hook);
    if (g_settings->available()) g_all->openSettings = [hook] { hook->openSettings(); };
    QTimer *t = new QTimer(qApp);
    QObject::connect(t, &QTimer::timeout, qApp, [] { g_library->autoStep(QDateTime::currentDateTime()); });
    t->start(10000);
    t = new QTimer(qApp);
    QObject::connect(t, &QTimer::timeout, qApp, [hook] { const QDateTime now = QDateTime::currentDateTime(); g_connector->step(now); g_library->joinStep(now); g_library->importStep(); keepAwake(); hook->showTrouble(); g_all->showRecording(); hook->showSettingsNews(); g_updates->step(now.toUTC()); hook->syncUpdates(); });
    t->start(2000);
    t = new QTimer(qApp);
    QObject::connect(t, &QTimer::timeout, qApp, [] { g_settings->step(); });
    t->start(500);                                              /* the user waits for the result of a change */
    g_library->loadQueue();
    Library::clearPreviews();
    t = new QTimer(qApp);
    QObject::connect(t, &QTimer::timeout, qApp, [] { g_library->storeQueue(); });
    t->start(60000);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] { g_library->stopImport(); g_library->stopJoin(); g_library->refreshJobs(); g_library->storeQueue(); Library::clearPreviews(); g_settings->stop(); g_updates->stop(); });
}

void window_register(HINSTANCE self)
{
    g_module = self;
    qAddPreRoutine(start);
}

int window_read_name(const void *did, const void *name, const char *expected_did, WCHAR *out, unsigned size)
{
    if (*static_cast<const QString *>(did) != QString::fromUtf8(expected_did)) return 0;
    const QString n = static_cast<const QString *>(name)->left(int(size) - 1);
    out[n.toWCharArray(out)] = 0;
    return !n.isEmpty();
}
