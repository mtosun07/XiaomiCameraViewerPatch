#include "settings_window.h"
#include "compare_window.h"
#include "connect.h"
#include "owned.h"
#include "report.h"
#include "style.h"
#include "text.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTimer>
#include <algorithm>
#include <functional>

typedef CameraSettings CS;

static const char STYLE[] =
    "QSpinBox{background:#ffffff;border:1px solid #cccccc;border-radius:4px;padding:4px 6px}"
    "QComboBox:disabled,QSpinBox:disabled,QTimeEdit:disabled{color:#7f7f7f;background:#f2f2f2}"
    "QCheckBox:disabled{color:#7f7f7f}"
    "QScrollArea,QWidget#page{background:#ffffff;border:0}"
    "QLabel#title{font-weight:bold}"
    "QLabel#group{color:#008770;font-weight:bold;border:0;border-bottom:1px solid #cccccc;padding:10px 0 4px 0}"
    "QLabel#fixed,QLabel#note[kind=\"quiet\"]{color:#7f7f7f}"
    "QLabel#note[kind=\"bad\"],QLabel#trial[kind=\"bad\"]{color:#c62828}"
    "QLabel#applied,QLabel#copied{color:#008770}"
    "QPlainTextEdit{background:#ffffff;border:1px solid #cccccc;border-radius:4px}";
static const int CARD_WIDTH = 196, CONTROL_WIDTH = 190;
static const int LOCK_SECONDS = 30;                             /* the longest time that a control is locked for a change on its way */
static const int COMMIT_MS = 1200;                              /* after a click on an arrow: the next one may follow */
#ifndef LOOK_MS
#define LOOK_MS 1000                                            /* shorter in the tests */
#endif
static const int LINES = 5;                                     /* of changes that are told one by one */

/* ---- the texts ---- */

enum Group { Image, Recording, Itself, Useless, Groups };        /* the last one: what the user says that it does nothing */
struct Name { const char *setting; Group group; QString (*text)(); };

/* In the order of the window. The space on the card is one line for three settings. */
static const Name NAMES[] = {
    { "night_vision", Image, [] { return T("Night vision"); } },
    { "time_stamp", Image, [] { return T("Time stamp"); } },
    { "flip", Image, [] { return T("Flip image"); } },
    { "hdr", Image, [] { return T("HDR"); } },
    { "wdr", Image, [] { return T("WDR"); } },
    { "low_light_colour", Image, [] { return T("Colour in low light"); } },
    { "card_recording", Recording, [] { return T("Recording to the SD card"); } },
    { "tracking", Recording, [] { return T("Motion tracking"); } },
    { "human_tracking", Recording, [] { return T("Person tracking"); } },
    { "motion_detection", Recording, [] { return T("Motion detection"); } },
    { "motion_interval", Recording, [] { return T("Time between two alarms (minutes)"); } },
    { "motion_sensitivity", Recording, [] { return T("Motion sensitivity"); } },
    { "motion_from", Recording, [] { return T("Motion detection from"); } },
    { "motion_to", Recording, [] { return T("Motion detection until"); } },
    { "power", Itself, [] { return T("Camera on"); } },
    { "status_light", Itself, [] { return T("Status light"); } },
    { "card_status", Itself, [] { return T("SD card"); } },
    { "card_total", Itself, [] { return T("Space on the SD card"); } },
    { "card_ejected_notice", Itself, [] { return T("Notice that the SD card was ejected"); } },
};

static QString nameOf(const QString &setting)
{
    for (const Name &n : NAMES) if (setting == QLatin1String(n.setting)) return n.text();
    return setting;
}
static QString nameOf(const Setting &s) { return nameOf(s.lock == Setting::Useless || s.lock == Setting::Unlisted ? s.origin : s.name); }

static QString word(const QString &w)
{
    static const struct { const char *word; QString (*text)(); } words[] = {
        { "auto", [] { return T("Automatic"); } }, { "on", [] { return T("On"); } }, { "off", [] { return T("Off"); } },
        { "auto_colour", [] { return T("Automatic, in colour"); } }, { "on_colour", [] { return T("On, in colour"); } }, { "smart_colour", [] { return T("Automatic, smart colour"); } }, { "black_white", [] { return T("Black and white"); } }, { "full_colour", [] { return T("In colour"); } },
        { "never", [] { return T("Never"); } }, { "motion", [] { return T("Only when something moves"); } }, { "always", [] { return T("Always"); } },
        { "low", [] { return T("Low"); } }, { "medium", [] { return T("Medium"); } }, { "high", [] { return T("High"); } },
        { "normal", [] { return T("In order"); } }, { "missing", [] { return T("No card"); } }, { "full", [] { return T("Full"); } }, { "broken", [] { return T("Damaged"); } },
        { "formatting", [] { return T("Being formatted"); } }, { "ejected", [] { return T("Ejected"); } }, { "repairing", [] { return T("Being repaired"); } }, { "ejecting", [] { return T("Being ejected"); } },
        { "uninitialized", [] { return T("Not formatted"); } }, { "too_small", [] { return T("Too small"); } }, { "file_error", [] { return T("File error"); } }, { "incompatible", [] { return T("Not compatible"); } },
    };
    for (const auto &x : words) if (w == QLatin1String(x.word)) return x.text();
    return w;
}

static QString valueText(const QString &setting, const QVariant &v)
{
    if (!v.isValid()) return T("unknown");
    if (v.type() == QVariant::Bool) return v.toBool() ? T("On") : T("Off");
    if (setting == "flip") return v.toString() + QChar(0xB0);
    if (setting == "card_status" && v.type() == QVariant::LongLong) return T("Code %1, its meaning is not known").arg(v.toString());
    return v.type() == QVariant::String ? word(v.toString()) : v.toString();
}

/* What the camera has sent. The number stands beside a word, because the word can be wrong. */
static QString rawText(const Setting &s, const QJsonValue &raw)
{
    if (raw.isUndefined()) return T("unknown");
    const QVariant v = s.obscure() ? QVariant() : s.fromCamera(raw);
    if (!v.isValid()) return T("Value %1, its meaning is not known").arg(Setting::rawText(raw));
    return valueText(s.name, v) + (s.type == Setting::Choice && s.name != "flip" ? " (" + Setting::rawText(raw) + ")" : QString());
}

/* The names of these numbers are those of the MIoT cloud. Its own text is never shown. */
static QString problemText(CS::Problem p, int code)
{
    if (p == CS::NoAnswer) return T("there was no answer");
    if (p == CS::NotTaken) return T("the camera has kept another value");
    if (p == CS::NotRead) return T("the value that the camera has could not be read");
    if (p == CS::NotStored) return T("the old value could not be saved on this computer");
    if (p == CS::Unreachable) return T("the camera has gone offline");
    switch (code) {
    case -704030023: case -4002: return T("the camera does not allow this change (%1)").arg(code);
    case -704220043: case -4005: return T("the camera does not accept this value (%1)").arg(code);
    case -704053036: case -704083036: return T("the camera did not answer in time (%1)").arg(code);
    case -704053100: return T("this is not possible in the current state of the camera (%1)").arg(code);
    case -704030992: return T("there were too many requests (%1)").arg(code);
    case -704042011: return T("the camera is offline (%1)").arg(code);
    }
    return T("the camera did not accept it (%1)").arg(code);
}

QString setting_name(const QString &setting) { return nameOf(setting); }
QString setting_name(const Setting &s) { return nameOf(s); }
QString setting_word(const QString &w) { return word(w); }
QString setting_value_text(const QString &setting, const QVariant &v) { return valueText(setting, v); }
QString setting_raw_text(const Setting &s, const QJsonValue &raw) { return rawText(s, raw); }
QString setting_problem_text(CS::Problem p, int code) { return problemText(p, code); }

static QString minute(const QDateTime &t) { return t.toString("yyyy-MM-dd HH:mm"); }

/* The cameras count in units of 1024 bytes. */
static QString gigabytes(const QVariant &v)
{
    const QLocale l = text_turkish() ? QLocale(QLocale::Turkish) : QLocale(QLocale::English);
    return v.isValid() ? l.toString(v.toLongLong() / 1048576.0, 'f', 1) : QString(QChar(0x2013));
}

/* ---- changes that were applied ---- */

static QVector<CS::Applied> g_applied;                          /* until the window has shown them and is closed */
static int g_told;                                              /* so many of them were told outside of the window */
static QVector<std::function<QString()>> g_notes;               /* the same for what else has happened, in the language of the moment */
static int g_notesTold;

static bool inFront(const QWidget *w) { return w && w->isVisible() && !w->isMinimized() && w->isActiveWindow(); }

static QString cameraName(Library *library, const QByteArray &did)
{
    for (const dl_camera &c : library->cameras()) if (did == c.did) return Library::cameraName(c);
    return QString::fromUtf8(did);
}

static QString corrected() { return " (" + T("with your own correction") + ")"; }
static QString corrected(const CameraSettings *settings, const QByteArray &did, const QString &setting)
{
    const Model *m = settings->model(did);
    const Setting *s = m ? m->find(setting) : nullptr;
    return s && s->corrected ? corrected() : QString();
}

/* What has happened since the last look. */
static void collect(Library *library, CameraSettings *settings)
{
    g_applied += settings->takeApplied();
    for (const QByteArray &did : settings->takeUnfinished()) g_notes << [=] { return T("%1: a trial was not finished. The old value was not set again.").arg(cameraName(library, did)); };
    for (const Corrections::News &n : settings->takeCorrected()) g_notes << [=] { return nameOf(n.name) + " (" + n.model + "): " + T("Your correction is part of the definition now."); };
    for (const CS::Dropped &d : settings->takeDropped()) {
        const Model *m = settings->model(d.did);
        const Setting *s = m ? m->find(d.name) : nullptr;
        const QString name = s && s->name == s->id() ? s->origin : d.name;
        g_notes << [=] { return T("%1: the change was cancelled, because the setting has another meaning now.").arg(cameraName(library, d.did) + " - " + nameOf(name)); };
    }
}

static QStringList notes(int from)
{
    QStringList l;
    for (const std::function<QString()> &n : g_notes.mid(from)) l << n();
    return l;
}

/* The last ones first. */
static QString appliedText(Library *library, const CameraSettings *settings, int from)
{
    QStringList l;
    for (int i = g_applied.size() - 1; i >= from && l.size() < LINES; i--)
        l << T("Applied: %1").arg(cameraName(library, g_applied[i].did) + " - " + nameOf(g_applied[i].name) + ": " + valueText(g_applied[i].name, g_applied[i].value) + corrected(settings, g_applied[i].did, g_applied[i].name));
    const int more = g_applied.size() - from - l.size();
    if (more > 0) l << T("and %1 more").arg(more);
    return l.join('\n');
}

QString settings_news(Library *library, CameraSettings *settings, const QWidget *window)
{
    collect(library, settings);
    if (inFront(window)) settings_told();
    QStringList l = notes(g_notesTold);
    const QString applied = appliedText(library, settings, g_told);
    if (!applied.isEmpty()) l << applied;
    return l.join('\n');
}

void settings_told() { g_told = g_applied.size(); g_notesTold = g_notes.size(); }

/* ---- the window ---- */

class SettingsWindow : public QDialog {
public:
    SettingsWindow(Library *library, CameraSettings *settings) : QDialog(nullptr, Qt::Window | Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint), m_library(library), m_settings(settings)
    {
        setObjectName("camera_settings");
        setStyleSheet(QString(WINDOW_STYLE) + STYLE);
        setAttribute(Qt::WA_QuitOnClose, false);                /* the app ends with its own window */
        resize(940, 700);
        setMinimumWidth(860);

        QGridLayout *g = new QGridLayout(this);
        g->setSpacing(8);
        g->addWidget(m_cameras = new QListWidget, 0, 0, 3, 1);
        m_cameras->setObjectName("cameras");
        m_cameras->setFixedWidth(210);
        m_cameras->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_cameras->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_cameras->setTextElideMode(Qt::ElideRight);
        g->addWidget(m_title = label("title"), 0, 1);
        QVBoxLayout *topButtons = new QVBoxLayout;
        topButtons->setSpacing(4);
        topButtons->addWidget(m_read = new QPushButton);
        topButtons->addWidget(m_report = new QPushButton);
        g->addLayout(topButtons, 0, 2, 2, 1, Qt::AlignTop);
        g->addWidget(m_when = label("hint"), 1, 1);
        QVBoxLayout *right = new QVBoxLayout;
        QHBoxLayout *notice = new QHBoxLayout, *own = new QHBoxLayout;
        notice->addWidget(m_notice = label("notice"), 1);
        notice->addWidget(m_understand = new QPushButton, 0, Qt::AlignTop);
        own->addWidget(m_corrections = label("corrections"), 1);
        own->addWidget(m_undo = new QPushButton);
        right->addLayout(notice);
        right->addLayout(own);
        right->addWidget(m_area = new QScrollArea, 1);
        g->addLayout(right, 2, 1, 1, 2);
        m_area->setWidgetResizable(true);
        m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_area->setFrameShape(QFrame::NoFrame);
        QHBoxLayout *line = new QHBoxLayout;
        line->addWidget(m_waiting = label("waiting"), 1);
        line->addWidget(m_cancel = new QPushButton);
        g->addLayout(line, 3, 0, 1, 3);
        g->addWidget(m_applied = label("applied"), 4, 0, 1, 3);
        g->addWidget(m_notes = label("notes"), 5, 0, 1, 3);
        g->addWidget(m_passed = label("passed"), 6, 0, 1, 3);
        g->addWidget(m_error = label("error"), 7, 0, 1, 3);
        g->addWidget(m_hint = label("hint"), 8, 0, 1, 3);
        g->setColumnStretch(1, 1);
        g->setRowStretch(2, 1);
        m_read->setObjectName("read");
        m_report->setObjectName("report");
        m_cancel->setObjectName("cancel_waiting");
        m_understand->setObjectName("understand");
        m_undo->setObjectName("undo_all");
        for (QPushButton *b : { m_read, m_report, m_cancel, m_understand, m_undo }) b->setAutoDefault(false);

        connect(m_cameras, &QListWidget::currentRowChanged, this, [this](int) { if (!m_building) choose(); });
        connect(m_read, &QPushButton::clicked, this, [this] { ask(); refresh(); });
        connect(m_report, &QPushButton::clicked, this, [this] { openReport(); });
        connect(m_cancel, &QPushButton::clicked, this, [this] {
            if (const Model *m = m_settings->model(m_did)) for (const Setting &s : m->settings) if (m_settings->change(m_did, s.name).state == CS::Waiting) m_settings->cancel(m_did, s.name);
            refresh();
        });
        connect(m_understand, &QPushButton::clicked, this, [this] { if (const QWidget *c = cell_find(m_did)) m_settings->understand(cell_model(c)); refresh(); });
        connect(m_undo, &QPushButton::clicked, this, [this] {
            const QString model = modelName();
            if (!sure(T("Take back all of your corrections for this model? Nothing is changed in the cameras."), T("Undo all"))) return;
            m_settings->uncorrect(model);
            refresh();
        });
        QTimer *t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this] { if (isVisible() && !isMinimized() && (m_settings->version() != m_version || m_looked.elapsed() >= LOOK_MS)) refresh(); });
        t->start(LOOK_MS / 5);                                  /* news of a change is shown at once, the state of the cameras less often */
        texts();
    }

protected:
    void changeEvent(QEvent *e) override
    {
        if (e->type() == QEvent::LanguageChange) { commit(); texts(); if (isVisible()) build(); }
        QDialog::changeEvent(e);
    }
    void showEvent(QShowEvent *e) override
    {
        if (!e->spontaneous()) {
            m_passed->clear();
            m_did.clear();                                      /* so that the camera is asked again */
            refresh();
        }
        QDialog::showEvent(e);
    }
    void hideEvent(QHideEvent *e) override
    {
        if (!e->spontaneous()) { commit(); g_applied.remove(0, g_told); g_told = 0; g_notes = g_notes.mid(g_notesTold); g_notesTold = 0; }
        QDialog::hideEvent(e);
    }
    /* The wheel moves the page. It never changes a setting by accident. */
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Wheel) { e->ignore(); return true; }
        return QDialog::eventFilter(o, e);
    }

private:
    struct Row {
        Setting setting;
        QWidget *line = nullptr;
        QLabel *name = nullptr, *fixed = nullptr, *note = nullptr;
        QWidget *control = nullptr;
        QPushButton *again = nullptr, *cancel = nullptr;
        QPushButton *compare = nullptr;
        QLabel *trial = nullptr;
        QPushButton *back = nullptr, *keep = nullptr;           /* of a trial */
        QPushButton *original = nullptr, *mine = nullptr;       /* of a correction that cannot be used as it is */
        QTimer *timer = nullptr;                                /* a number or a time that is not passed on yet */
        QVariant shown;
        QDateTime sent;                                         /* since then a change is on its way; else invalid */
        bool set = false;                                       /* shown has been put into the control */
    };

    static QLabel *label(const char *name)
    {
        QLabel *l = new QLabel;
        l->setObjectName(name);
        l->setTextFormat(Qt::PlainText);                        /* a name is never taken for HTML */
        l->setWordWrap(true);
        return l;
    }

    void texts()
    {
        setWindowTitle(T("Camera settings"));
        m_report->setText(T("Report..."));
        m_cancel->setText(T("Cancel the waiting changes"));
        m_understand->setText(T("I understand"));
        m_undo->setText(T("Undo all"));
        m_hint->setText(T("Changes are sent at once. Click a setting with the right mouse button to apply it to all cameras."));
        m_passed->clear();
    }

    QString name(const QByteArray &did) const { return cameraName(m_library, did); }

    static QString stateText(const QByteArray &did)
    {
        const CS::Reach r = CS::reach(did);
        const QWidget *cell = cell_find(did);
        const int state = cell ? cell_state(cell) : 0;
        return r == CS::Offline ? T("Offline") : r != CS::Online ? T("State not known yet") : state == CellSleeping ? T("Asleep") : state == CellPlaying ? T("Online, live video is open") : T("Online");
    }

    QString modelName() const { const QWidget *c = cell_find(m_did); return c ? cell_model(c) : QString(); }

    /* false also if the window has gone meanwhile: then nothing of it may be touched. */
    bool sure(const QString &question, const QString &yes)
    {
        const Owned<QMessageBox> ask(new QMessageBox(QMessageBox::Question, T("Camera settings"), question, QMessageBox::NoButton, this));
        ask->setObjectName("ask");
        ask->setTextFormat(Qt::PlainText);
        const QPushButton *b = ask->addButton(yes, QMessageBox::AcceptRole);
        ask->setDefaultButton(ask->addButton(T("Cancel"), QMessageBox::RejectRole));
        ask->exec();
        return ask && ask->clickedButton() == b;
    }

    int count(const QByteArray &did, CS::State state) const
    {
        int n = 0;
        if (const Model *m = m_settings->model(did)) for (const Setting &s : m->settings) n += m_settings->change(did, s.name).state == state;
        return n;
    }

    /* ---- the cameras ---- */

    void list()
    {
        QList<QByteArray> ids;
        for (const dl_camera &c : m_library->cameras()) if (cell_find(c.did)) ids << c.did;
        m_building = true;
        if (ids != m_ids) {
            const QByteArray was = m_cameras->currentItem() ? m_cameras->currentItem()->data(Qt::UserRole).toByteArray() : m_last;
            m_ids = ids;
            m_cameras->clear();
            for (const QByteArray &did : ids) { QListWidgetItem *i = new QListWidgetItem(m_cameras); i->setData(Qt::UserRole, did); }
            m_cameras->setCurrentRow(ids.isEmpty() ? -1 : qMax(0, ids.indexOf(was)));
        }
        for (int i = 0; i < ids.size(); i++) {
            QStringList l = { name(ids[i]), stateText(ids[i]) };
            const int waiting = count(ids[i], CS::Waiting) + count(ids[i], CS::Sending), failed = count(ids[i], CS::Failed);
            QStringList c;
            if (waiting) c << QString(QChar(0x25CF)) + ' ' + T("%1 waiting").arg(waiting);
            if (failed) c << T("%1 not applied").arg(failed);
            if (m_settings->tried(ids[i])) c << T("Trial under way");
            if (!c.isEmpty()) l << c.join(", ");
            QListWidgetItem *item = m_cameras->item(i);
            if (item->text() == l.join('\n')) continue;
            item->setText(l.join('\n'));
            item->setToolTip("<p style='white-space:pre'>" + item->text().toHtmlEscaped() + "</p>");
            item->setSizeHint(QSize(CARD_WIDTH, l.size() * m_cameras->fontMetrics().lineSpacing() + 24));
        }
        m_building = false;
    }

    void choose()
    {
        commit();
        const QListWidgetItem *i = m_cameras->currentItem();
        m_did = i ? i->data(Qt::UserRole).toByteArray() : QByteArray();
        if (!m_did.isEmpty()) m_last = m_did;
        m_online = false;
        m_asked = QDateTime();
        build();
    }

    void ask() { if (m_settings->read(m_did)) m_asked = CS::clock(); }

    /* ---- the settings of a camera ---- */

    void build()
    {
        for (const Row &r : m_rows) if (r.timer) r.timer->stop();
        m_rows.clear();
        QWidget *page = new QWidget;
        page->setObjectName("page");
        QVBoxLayout *v = new QVBoxLayout(page);
        v->setContentsMargins(0, 0, 8, 0);
        v->setSpacing(4);
        const Model *m = m_settings->model(m_did);
        const QString titles[Groups] = { T("Image"), T("Recording and detection"), T("Camera"), T("Not working") };
        for (int group = 0; m && group < Groups; group++) {
            bool first = true;
            for (const Name &n : NAMES) {
                const Setting *s = m->find(n.setting);
                if (!s || n.group != group) continue;
                if (first) { QLabel *l = label("group"); l->setText(titles[group]); l->setIndent(0); v->addWidget(l); }
                first = false;
                add(v, *s, n.text());
            }
            if (group == Useless) for (const Setting &s : m->settings) {
                if (s.lock != Setting::Useless && s.lock != Setting::Unlisted) continue;
                if (first) { QLabel *l = label("group"); l->setText(titles[group]); l->setIndent(0); v->addWidget(l); }
                first = false;
                add(v, s, nameOf(s));
            }
        }
        if (!m) {
            QLabel *l = label("none");
            l->setText(m_did.isEmpty() ? T("No camera yet") : T("There are no settings for this model."));
            v->addWidget(l);
        }
        v->addStretch();
        m_area->setWidget(page);                                /* deletes the one before */
        /* The column is as wide as the longest name of any model, so it is the same for every camera. It is measured in the
         * page: elsewhere the names have the font of the app, not that of the window. */
        QLabel *any = label("name");
        any->setParent(page);
        any->setWordWrap(false);
        int width = 0;
        for (const Name &n : NAMES) { any->setText(n.text()); width = qMax(width, any->sizeHint().width()); }
        delete any;
        for (const Row &r : m_rows) r.name->setFixedWidth(width);
        refresh();
    }

    void add(QVBoxLayout *v, const Setting &s, const QString &text)
    {
        Row r;
        r.setting = s;
        r.line = new QWidget;
        r.line->setObjectName("row_" + s.name);
        QGridLayout *g = new QGridLayout(r.line);                /* the note is below the control, where it has room */
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(2);
        g->setColumnStretch(2, 1);
        g->addWidget(r.name = label("name"), 0, 0);
        r.name->setWordWrap(false);
        r.name->setText(text);
        const QString name = s.name;
        const bool comparable = !s.readOnly && (!s.origin.startsWith("card_") || s.origin == "card_recording");
        if (!s.writable()) {
            g->addWidget(r.fixed = label("fixed"), 0, 1);
            r.fixed->setWordWrap(false);
            r.fixed->setMinimumWidth(CONTROL_WIDTH);
            if (comparable) g->addWidget(r.note = label("note"), 1, 1, 1, 4);
            else g->addWidget(r.note = label("note"), 0, 2);
        } else {
            r.control = control(s);
            r.control->setObjectName("control");
            r.control->setMinimumWidth(CONTROL_WIDTH);
            r.control->setAccessibleName(text);
            r.control->installEventFilter(this);
            r.control->setContextMenuPolicy(Qt::NoContextMenu);  /* that of the row comes up instead */
            for (QLineEdit *e : r.control->findChildren<QLineEdit *>()) e->setContextMenuPolicy(Qt::NoContextMenu);
            g->addWidget(r.control, 0, 1);
        }
        if (comparable) {
            const bool locked = s.lock != Setting::Free && s.lock != Setting::Doubtful;
            r.compare = new QPushButton(locked ? T("Compare again") : T("Compare..."));
            r.compare->setObjectName("compare");
            r.compare->setAutoDefault(false);
            r.compare->hide();
            g->addWidget(r.compare, 0, 2, Qt::AlignLeft);
            const QString id = s.id();
            connect(r.compare, &QPushButton::clicked, this, [this, id] { openCompare(id); });
        }
        if (r.control || s.recorded()) {
            r.line->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(r.line, &QWidget::customContextMenuRequested, this, [this, name](const QPoint &p) { if (Row *r = row(name)) menu(name, r->line->mapToGlobal(p)); });
        }
        /* Below that: what became of a trial, and what can be done about it or about a correction. */
        g->addWidget(r.trial = label("trial"), 2, 1, 1, 4);
        QHBoxLayout *below = new QHBoxLayout;
        below->setSpacing(8);
        const auto button = [&](QPushButton *&b, const char *object, const QString &text) { below->addWidget(b = new QPushButton(text)); b->setObjectName(object); b->setAutoDefault(false); b->hide(); };
        button(r.back, "back", T("Go back to the old value"));
        button(r.keep, "keep", T("Keep it"));
        button(r.original, "original", s.lock == Setting::Outdated ? T("Use the new definition") : T("Back to the original definition"));
        button(r.mine, "mine", T("Keep my correction"));
        below->addStretch();
        g->addLayout(below, 3, 1, 1, 4);
        r.trial->hide();
        const QString id = s.id();
        connect(r.back, &QPushButton::clicked, this, [this, name] { m_settings->goBack(m_did, name); refresh(); });
        connect(r.keep, &QPushButton::clicked, this, [this, name] { m_settings->keep(m_did, name); refresh(); });
        connect(r.original, &QPushButton::clicked, this, [this, id] { m_settings->uncorrect(modelName(), id); refresh(); });
        connect(r.mine, &QPushButton::clicked, this, [this, id] { m_passed->setText(m_settings->keepCorrection(modelName(), id) ? QString() : T("Your correction does not fit the new definition.")); refresh(); });
        if (s.writable()) {
            g->addWidget(r.note = label("note"), 1, 1, 1, 4);
            g->addWidget(r.again = new QPushButton(T("Try again")), 0, 3);
            g->addWidget(r.cancel = new QPushButton(T("Cancel")), 0, 4);
            r.again->setObjectName("again");
            r.cancel->setObjectName("cancel");
            for (QPushButton *b : { r.again, r.cancel }) { b->setAutoDefault(false); b->hide(); }
            connect(r.again, &QPushButton::clicked, this, [this, name] { const CS::Change c = m_settings->change(m_did, name); if (c.value.isValid()) m_settings->want(m_did, name, c.value); refresh(); });
            connect(r.cancel, &QPushButton::clicked, this, [this, name] { m_settings->cancel(m_did, name); refresh(); });
            if (s.type == Setting::Number || s.type == Setting::Time) {
                r.timer = new QTimer(r.line);
                r.timer->setSingleShot(true);
                r.timer->setInterval(COMMIT_MS);
                connect(r.timer, &QTimer::timeout, this, [this, name] { if (Row *r = row(name)) commit(*r); });
            }
        }
        v->addWidget(r.line);
        if (s.name == "power") {
            QLabel *l = label("hint");
            l->setText(T("This turns the camera itself on or off. While it is off, it neither films nor records to its SD card. The menu entry “%1” is something else: it only closes the live video in the app.").arg(T("Close all cameras")));
            v->addWidget(l);
        }
        m_rows << r;
    }

    QWidget *control(const Setting &s)
    {
        const QString name = s.name;
        if (s.type == Setting::Bool) {
            QCheckBox *b = new QCheckBox;
            connect(b, &QCheckBox::clicked, this, [this, name] { if (Row *r = row(name)) want(*r, !r->shown.toBool()); });      /* a value that is not known becomes "on" */
            return b;
        }
        if (s.type == Setting::Choice) {
            QComboBox *b = new QComboBox;
            b->setSizeAdjustPolicy(QComboBox::AdjustToContents);
            QVector<QPair<QString, qint64>> choices = s.choices;
            static const QStringList order = { "auto", "auto_colour", "smart_colour", "on", "on_colour", "off", "black_white", "full_colour", "always", "motion", "never", "low", "medium", "high" };     /* the same for every model */
            std::stable_sort(choices.begin(), choices.end(), [](const QPair<QString, qint64> &x, const QPair<QString, qint64> &y) { return order.indexOf(x.first) < order.indexOf(y.first); });
            for (const auto &c : choices) b->addItem(valueText(s.name, c.first), c.first);
            b->setCurrentIndex(-1);
            connect(b, QOverload<int>::of(&QComboBox::activated), this, [this, name, b](int i) { if (Row *r = row(name)) want(*r, b->itemData(i)); });
            return b;
        }
        QAbstractSpinBox *box;
        if (s.type == Setting::Number) {
            QSpinBox *b = new QSpinBox;
            b->setRange(int(s.from), int(s.to));
            connect(b, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, name](int) { later(name); });
            box = b;
        } else {
            QTimeEdit *b = new QTimeEdit;
            b->setDisplayFormat("HH:mm:ss");                    /* all of what the camera has */
            connect(b, &QTimeEdit::timeChanged, this, [this, name](const QTime &) { later(name); });
            box = b;
        }
        box->setKeyboardTracking(false);                        /* what is typed counts when it is complete */
        connect(box, &QAbstractSpinBox::editingFinished, this, [this, name] {
            Row *r = row(name);
            if (!r || !r->timer->isActive()) return;
            if (r->setting.standing == Setting::Untested) r->timer->start(0);       /* a question may come up, and not in the middle of a key press */
            else commit(*r);
        });
        return box;
    }

    Row *row(const QString &name)
    {
        for (Row &r : m_rows) if (r.setting.name == name) return &r;
        return nullptr;
    }

    /* The row can be another one after the question, or the window can be gone. */
    void want(Row &r, const QVariant &value)
    {
        const QString name = r.setting.name;
        const QByteArray did = m_did;
        const QPointer<QWidget> here(this);
        if (r.timer) r.timer->stop();
        const bool yes = !m_settings->risky(did, name) || sure(T("The camera may stop filming or recording. Change it all the same?"), T("Change it"));
        if (!here) return;
        m_passed->clear();
        if (yes && did == m_did) m_settings->want(did, name, value);
        refresh();
    }

    void later(const QString &name) { Row *r = row(name); if (r && !m_filling) r->timer->start(COMMIT_MS); }

    static QVariant entered(const Row &r)
    {
        if (const QSpinBox *b = qobject_cast<QSpinBox *>(r.control)) return b->value();
        return static_cast<QTimeEdit *>(r.control)->time().toString("HH:mm:ss");
    }
    void commit(Row &r)
    {
        r.timer->stop();
        const QVariant v = r.setting.checked(entered(r));
        if (v.isValid() && v != r.shown) want(r, v);
        else refresh();
    }
    void commit()                                               /* before the rows go away */
    {
        for (Row &r : m_rows) if (r.timer) {
            if (QLineEdit *e = r.control->findChild<QLineEdit *>()) if (e->isModified()) static_cast<QAbstractSpinBox *>(r.control)->interpretText();
            if (!r.timer->isActive()) continue;
            r.timer->stop();
            const QVariant v = r.setting.checked(entered(r));
            if (r.setting.standing == Setting::Untested) continue;      /* somebody has to look at what a trial does */
            if (v.isValid() && v != r.shown) m_settings->want(m_did, r.setting.name, v);
        }
    }

    /* An open list, or what is being typed, is not disturbed. */
    static bool busy(const Row &r)
    {
        if (const QComboBox *b = qobject_cast<QComboBox *>(r.control)) return b->view()->isVisible();
        if (!r.timer) return false;
        const QLineEdit *e = r.control->findChild<QLineEdit *>();
        return r.timer->isActive() || (e && e->isModified());
    }

    void fill(Row &r, const QVariant &v)
    {
        if (busy(r)) return;
        const bool known = v.isValid();
        if (QCheckBox *b = qobject_cast<QCheckBox *>(r.control)) {      /* also after a click that led to nothing */
            b->setTristate(!known);
            b->setCheckState(!known ? Qt::PartiallyChecked : v.toBool() ? Qt::Checked : Qt::Unchecked);
            b->setText(known ? valueText(r.setting.name, v) : QString());
        } else if (QComboBox *b = qobject_cast<QComboBox *>(r.control)) b->setCurrentIndex(known ? b->findData(v) : -1);
        else if (!r.set || r.shown != v || (known && entered(r) != v)) {
            m_filling = true;
            const QString none = known ? QString() : QString(QChar(0x2013));        /* shown for the lowest value */
            if (QSpinBox *b = qobject_cast<QSpinBox *>(r.control)) {
                b->setSpecialValueText(none);
                b->setMinimum(int(r.setting.from) - !known);
                b->setValue(known ? v.toInt() : b->minimum());
            } else {
                QTimeEdit *t = static_cast<QTimeEdit *>(r.control);
                t->setSpecialValueText(none);
                t->setTime(known ? QTime::fromString(v.toString(), "HH:mm:ss") : QTime(0, 0));
            }
            m_filling = false;
        }
        r.shown = v;
        r.set = true;
    }

    static void say(QLabel *l, const QString &text) { l->setText(text); l->setVisible(!text.isEmpty()); }

    static void say(QLabel *l, const QString &text, const char *kind)
    {
        say(l, text);
        if (l->property("kind").toByteArray() == kind) return;
        l->setProperty("kind", QByteArray(kind));
        l->style()->unpolish(l);
        l->style()->polish(l);
    }
    static void note(Row &r, const QString &text, const char *kind) { say(r.note, text, kind); }

    /* When most of what is shown was read. The others tell their own time. */
    QString usualTime() const
    {
        QMap<QString, int> times;
        for (const Row &r : m_rows) { const CS::Known k = m_settings->known(m_did, r.setting.name); if (k.value.isValid()) times[minute(k.read)]++; }
        QString best;
        for (QMap<QString, int>::const_iterator t = times.constBegin(); t != times.constEnd(); ++t) if (best.isEmpty() || *t >= times[best]) best = t.key();
        return best;
    }

    /* Where the meaning of a setting comes from, if it is not known from real cameras; and what is wrong with it. */
    static QStringList marks(const Setting &s)
    {
        QStringList l;
        if (s.untested && s.standing == Setting::Untested) l << T("Untested");
        if (s.corrected && s.lock != Setting::Useless && s.lock != Setting::Unlisted) l << T("Your own correction");
        if (s.standing == Setting::Compared) l << T("Compared with the Mi Home app by you");
        switch (s.lock) {
        case Setting::Free: break;
        case Setting::Doubtful: l << (s.doubt ? T("The catalogue contradicts itself here. Compare this setting with the Mi Home app first.") : T("With a wrong value the recording would stop without a word. Compare this setting with the Mi Home app first.")); break;
        case Setting::Useless: l << T("You have found that it does nothing"); break;
        case Setting::Unlisted: l << T("You have found that it is another setting, which is not listed here"); break;
        case Setting::Invalid: l << T("Your correction of this setting cannot be used, so the setting cannot be changed."); break;
        case Setting::Clash: l << T("After a correction two settings have the same name, so neither of them can be changed."); break;
        case Setting::Outdated: l << T("This version has another definition of this setting. Choose which one to use."); break;
        }
        return l;
    }
    static QString sentences(QStringList l) { for (QString &s : l) if (s.endsWith('.')) s.chop(1); return l.join(". "); }

    void showTrial(Row &r, CS::Reach reach)
    {
        const Setting &s = r.setting;
        const CS::Trial t = m_settings->trial(m_did, s.name);
        const bool there = !t.before.isUndefined() && t.state != CS::Trial::Running;
        const QString before = T("Before the trial: %1.").arg(rawText(s, t.before));
        const QJsonValue now = m_settings->known(m_did, s.name).raw;
        QStringList l;
        bool bad = t.off || t.recording;
        switch (t.state) {
        case CS::Trial::None: case CS::Trial::Running: break;
        case CS::Trial::Done:
            if (!now.isUndefined() && now != t.tried) { l << T("The camera has another value by now.") << T("Tried: %1.").arg(rawText(s, t.tried)) << before; break; }      /* changed with the Mi Home app, for example */
            l << T("The camera has taken the value. This does not show that its meaning is right: look at the picture or at the Mi Home app.");
            break;
        case CS::Trial::Failed:
            bad = true;
            l << (t.back ? T("The old value was not set again: %1.") : T("Not applied: %1.")).arg(problemText(t.problem, t.code));
            if (t.back) l << T("Set it back in the Mi Home app. It was: %1.").arg(rawText(s, t.before));
            else if (there) l << before;
            break;
        case CS::Trial::Unfinished:
            bad = true;
            l << T("%1: a trial was not finished. The old value was not set again.").arg(nameOf(s));
            if (t.tried != t.before) l << T("Tried: %1.").arg(rawText(s, t.tried));
            l << before;
            break;
        }
        if (t.off) l << T("The camera has stopped filming.");
        if (t.recording) l << T("The recording to the SD card has changed.");
        QStringList also;
        const Model *m = m_settings->model(m_did);
        for (const QString &n : t.also) if (const Setting *x = m ? m->find(n) : nullptr) also << nameOf(*x);
        if (!also.isEmpty()) l << T("Also changed: %1.").arg(also.join(", "));
        if (t.seconds >= 0) l << T("The old value is set again in %1 seconds.").arg(t.seconds);
        say(r.trial, l.join(' '), bad ? "bad" : "");
        r.back->setVisible(there);
        r.keep->setVisible(there);
        r.back->setEnabled(m_settings->available() && reach == CS::Online && !m_running);
        r.original->setVisible(s.lock == Setting::Invalid || s.lock == Setting::Clash || s.lock == Setting::Outdated || s.lock == Setting::Useless || s.lock == Setting::Unlisted);
        r.mine->setVisible(s.lock == Setting::Outdated);
        if (r.compare) {
            const bool showBtn = (s.untested && s.standing == Setting::Untested) || s.lock != Setting::Free;
            r.compare->setVisible(showBtn);
            r.compare->setEnabled(m_settings->available() && !m_running);
        }
    }

    void show(Row &r, const QString &usual, CS::Reach reach)
    {
        const QString name = r.setting.name;
        showTrial(r, reach);
        const CS::Known k = m_settings->known(m_did, name);
        const bool known = k.value.isValid();
        const QString own = known && minute(k.read) != usual ? T("Read: %1").arg(minute(k.read)) : QString();
        r.name->setToolTip(known ? T("Read: %1").arg(minute(k.read)) : T("Not read yet"));
        if (r.fixed) {
            const auto space = [this](const char *s) { return gigabytes(m_settings->known(m_did, s).value); };
            const Setting &s = r.setting;
            if (!s.plain()) {
                const bool space = name == "card_total";
                r.fixed->setText(k.code ? T("The camera did not give this setting (%1)").arg(k.code) : k.raw.isUndefined() ? T("Not read yet") : !s.lists(k.raw) ? T("Unexpected value") : space ? T("The unit is not known") : s.obscure() ? rawText(s, k.raw) : known ? valueText(name, k.value) : rawText(s, k.raw));
                QStringList l = marks(s);
                if (s.readOnly && !name.startsWith("card_")) l << T("Cannot be changed here");
                if (!own.isEmpty()) l << own;
                note(r, sentences(l), "quiet");
                return;
            }
            r.fixed->setText(!known ? T("Not read yet") : name == "card_total" ? T("%1 GB free, %2 GB used, %3 GB in all").arg(space("card_free"), space("card_used"), space("card_total")) : valueText(name, k.value));
            QStringList l;
            if (name != "card_total" && !name.startsWith("card_")) l << T("Cannot be changed here");
            if (!own.isEmpty()) l << own;
            note(r, l.join(". "), "quiet");
            return;
        }
        const CS::Change c = m_settings->change(m_did, name);
        fill(r, c.state == CS::Settled ? k.value : c.value);
        /* The next change of a setting has to wait for the result of the last one. If that takes too long, for example because
         * the camera goes offline, it is free again: then only the last change counts. */
        if (c.state != CS::Sending) r.sent = QDateTime();
        else if (!r.sent.isValid()) r.sent = CS::clock();
        const bool locked = r.sent.isValid() && reach == CS::Online && r.sent.secsTo(CS::clock()) < LOCK_SECONDS;
        const bool untested = r.setting.standing == Setting::Untested;
        const bool sendable = !untested || (reach == CS::Online && !k.code && r.setting.lists(k.raw) && m_understood);     /* a trial needs an old value to go back to */
        const bool enabled = m_settings->available() && !locked && !m_trying && sendable;
        if (!enabled && r.control->hasFocus()) m_area->setFocus();      /* or the next key would change the setting below */
        r.control->setEnabled(enabled);
        const QString before = T("The camera has: %1").arg(known ? valueText(name, k.value) + " (" + minute(k.read) + ")" : T("unknown"));
        const QString dot = QString(QChar(0x25CF)) + ' ';
        switch (c.state) {
        case CS::Settled:
            if (r.setting.plain()) note(r, known ? own : T("Not read yet"), "quiet");
            else {
                QStringList l = marks(r.setting);
                if (k.code) l << T("The camera did not give this setting (%1)").arg(k.code);
                else if (k.raw.isUndefined()) l << T("Not read yet");
                else if (!known) l << (r.setting.lists(k.raw) ? rawText(r.setting, k.raw) : T("Unexpected value"));
                if (!own.isEmpty()) l << own;
                note(r, sentences(l), "quiet");
            }
            break;
        case CS::Sending: note(r, T("Being applied...") + ' ' + before, "quiet"); break;
        case CS::Waiting: note(r, dot + (reach != CS::Online ? r.setting.plain() ? T("Waits until the camera is online.") : T("Waits until the camera is online, but only while the app is open.") : c.problem ? T("Is tried again: %1.").arg(problemText(c.problem, c.code)) : T("Waits to be sent.")) + ' ' + before, "waiting"); break;
        case CS::Failed:  note(r, T("Not applied: %1.").arg(problemText(c.problem, c.code)) + ' ' + before, "bad"); break;
        }
        r.again->setVisible(c.state == CS::Failed);
        r.cancel->setVisible(c.state == CS::Waiting || c.state == CS::Failed);
    }

    void refresh()
    {
        if (m_refreshing) return;
        m_refreshing = true;
        m_looked.start();
        m_version = m_settings->version();
        list();
        const QListWidgetItem *i = m_cameras->currentItem();
        const QByteArray did = i ? i->data(Qt::UserRole).toByteArray() : QByteArray();
        m_refreshing = false;
        if (did != m_did || !m_area->widget()) { choose(); return; }

        const Model *m = m_settings->model(m_did);
        if (m && m_rows.isEmpty()) { build(); return; }         /* the app has told the model only now */
        if (m) for (const Row &r : m_rows) { const Setting *s = m->property(r.setting.id()); if (!s || !s->same(r.setting)) { build(); return; } }      /* after a correction */
        const CS::Reach reach = m_did.isEmpty() ? CS::Gone : CS::reach(m_did);
        const bool online = reach == CS::Online;
        if (m && online && !m_online) ask();                    /* it was chosen, or it is back */
        m_online = online;
        const bool available = m_settings->available(), reading = m_settings->reading(m_did);

        const QWidget *cell = cell_find(m_did);
        const QString between = QString("  %1  ").arg(QChar(0xB7));
        say(m_title, cell ? name(m_did) + between + cell_model(cell) + between + stateText(m_did) : QString());
        const QString usual = usualTime();
        say(m_when, !m ? QString() : usual.isEmpty() ? T("Not read yet") : T("Last read: %1").arg(usual));
        m_read->setText(reading ? T("Reading...") : T("Read again"));
        m_read->setVisible(m);
        m_read->setEnabled(available && online && !reading);
        m_report->setVisible(m);
        m_report->setEnabled(m && report_has_content(reportInput(m_did)));
        const QString model = modelName();
        bool untested = false;
        if (m) for (const Setting &s : m->settings) untested = untested || s.untested;
        m_understood = !untested || CS::understood(model);
        m_trying = m_settings->trying(m_did);
        m_running = false;
        for (const Row &r : m_rows) m_running = m_running || m_settings->trial(m_did, r.setting.name).state == CS::Trial::Running;
        say(m_notice, m_understood ? QString() : T("The settings of this model come from a public catalogue and were never tested. Some of them may do something else than their name says."));
        m_understand->setVisible(!m_understood);
        const int corrections = m ? m_settings->corrections().count(model) : 0;
        say(m_corrections, corrections ? T("Corrections: %1").arg(corrections) : QString());
        m_undo->setVisible(corrections);
        for (Row &r : m_rows) show(r, usual, reach);

        const int waiting = m ? count(m_did, CS::Waiting) : 0;
        say(m_waiting, !waiting ? QString() : online ? T("Waiting changes: %1").arg(waiting) : T("Waiting changes: %1. They are applied once the camera is online.").arg(waiting));
        m_cancel->setVisible(waiting);

        if (inFront(this)) { collect(m_library, m_settings); settings_told(); }
        say(m_applied, appliedText(m_library, m_settings, 0));
        say(m_notes, notes(0).join('\n'));
        say(m_passed, m_passed->text());
        QDateTime last;
        if (m) for (const Setting &s : m->settings) last = qMax(last, m_settings->known(m_did, s.name).read);
        if (last.isValid() && last >= m_asked) m_asked = QDateTime();
        say(m_error, !available ? T("The settings cannot be read or changed with this version of the app.") : m_asked.isValid() && !reading && online ? T("The settings could not be read.") : QString());
        m_hint->setVisible(m && available);
    }

    /* ---- all cameras ---- */

    ReportInput reportInput(const QByteArray &did) const
    {
        ReportInput in;
        const QWidget *cell = cell_find(did);
        if (!cell) return in;
        const QString model = cell_model(cell);
        const Model *orig = m_settings->corrections().original(model);
        const Model *cur = m_settings->model(did);
        if (!orig || !cur) return in;
        in.model = model;
        in.original = *orig;
        in.current = *cur;
        for (const Setting &s : orig->settings) {
            const QString id = s.id();
            const Setting *c = cur->property(id);
            if (!c) continue;
            ReportObservation obs;
            const CS::Known k = m_settings->known(did, c->name);
            obs.readCode = k.code;
            const CS::Trial t = m_settings->trial(did, c->name);
            const CS::Change ch = m_settings->change(did, c->name);
            if (t.problem == CS::Refused && t.code) obs.writeCode = t.code;
            else if (ch.problem == CS::Refused && ch.code) obs.writeCode = ch.code;
            if (!k.code && !k.raw.isUndefined() && !s.lists(k.raw)) obs.unexpected = k.raw;
            else {
                const QJsonValue u = m_settings->unlisted(did, id);
                if (!u.isUndefined()) obs.unexpected = u;
            }
            if (obs.readCode || obs.writeCode || !obs.unexpected.isUndefined()) in.observations.insert(id, obs);
        }
        return in;
    }

    void openReport()
    {
        const QString text = report_settings(reportInput(m_did));
        if (text.isEmpty()) return;
        const Owned<QDialog> dlg(new QDialog(this, Qt::Window | Qt::WindowCloseButtonHint));
        dlg->setObjectName("report_window");
        dlg->setWindowTitle(T("Settings report"));
        dlg->setStyleSheet(QString(WINDOW_STYLE) + STYLE);
        dlg->setAttribute(Qt::WA_QuitOnClose, false);
        dlg->setMinimumWidth(620);
        dlg->resize(680, 440);
        QVBoxLayout *v = new QVBoxLayout(dlg.get());
        v->setSpacing(8);
        QLabel *info = label("report_info");
        info->setText(T("This is all that is copied. It holds no names, IDs or times, and nothing is sent."));
        v->addWidget(info);
        QPlainTextEdit *edit = new QPlainTextEdit;
        edit->setObjectName("report_text");
        edit->setReadOnly(true);
        edit->setPlainText(text);
        v->addWidget(edit, 1);
        QLabel *url = label("report_url");
        url->setTextInteractionFlags(Qt::TextSelectableByMouse);
        url->setText(T("Form: %1").arg(report_form_url()));
        v->addWidget(url);
        QLabel *copied = label("copied");
        copied->hide();
        v->addWidget(copied);
        QHBoxLayout *buttons = new QHBoxLayout;
        QPushButton *copy = new QPushButton(T("Copy"));
        QPushButton *close = new QPushButton(T("Close"));
        copy->setObjectName("report_copy");
        close->setObjectName("report_close");
        copy->setAutoDefault(false);
        close->setAutoDefault(false);
        buttons->addStretch();
        buttons->addWidget(copy);
        buttons->addWidget(close);
        v->addLayout(buttons);
        connect(copy, &QPushButton::clicked, dlg.get(), [text, copied] {
            if (QClipboard *cb = QApplication::clipboard()) cb->setText(text);
            copied->setText(T("Copied to the clipboard."));
            copied->show();
        });
        connect(close, &QPushButton::clicked, dlg.get(), &QDialog::accept);
        dlg->exec();
    }

    void openCompare(const QString &property)
    {
        if (m_did.isEmpty() || !m_settings->available() || m_running) return;
        commit();
        const Owned<QDialog> dlg(compare_window(m_library, m_settings, m_did, property, this));
        dlg->exec();
        if (dlg) refresh();
    }

    void menu(const QString &name, const QPoint &where)
    {
        Row *r = row(name);
        if (!r) return;
        const QPointer<QWidget> here(this);
        if (r->timer && r->timer->isActive()) commit(*r);
        if (!here || !(r = row(name))) return;
        const QVariant value = r->shown;
        const QString id = r->setting.id(), model = modelName();
        const bool comparable = !r->setting.readOnly && (!r->setting.origin.startsWith("card_") || r->setting.origin == "card_recording");
        const Owned<QMenu> m(new QMenu(this));
        m->setObjectName("setting_menu");
        QAction *all = r->control ? m->addAction(T("Apply to all cameras")) : nullptr;
        if (all) all->setEnabled(value.isValid() && m_settings->available() && r->setting.standing != Setting::Untested);
        QAction *compare = comparable ? m->addAction(T("Compare with the Mi Home app...")) : nullptr;
        if (compare) compare->setEnabled(m_settings->available() && !m_running);
        const QAction *original = r->setting.recorded() ? m->addAction(T("Back to the original definition")) : nullptr;
        const QAction *chosen = m->exec(where);
        if (!m || !chosen) return;
        if (chosen == all) applyToAll(name, value);
        else if (chosen == compare) openCompare(id);
        else if (chosen == original) { m_settings->uncorrect(model, id); refresh(); }
    }

    /* The camera that is shown has the value already, or is about to get it. Where nobody has compared the setting, it can only be
     * tried, and only by somebody who looks at that camera. */
    void applyToAll(const QString &setting, const QVariant &value)
    {
        QStringList to, without;
        for (const QByteArray &did : m_ids) {
            if (did == m_did) {
                if (m_settings->change(did, setting).state == CS::Failed) m_settings->want(did, setting, value);
                continue;
            }
            const Model *m = m_settings->model(did);
            const Setting *s = m ? m->find(setting) : nullptr;
            const bool good = s && s->standing != Setting::Untested && m_settings->want(did, setting, value);
            (good ? to : without) << name(did) + (good ? corrected(m_settings, did, setting) : QString());
        }
        QStringList l;
        const QString what = nameOf(setting) + ": " + valueText(setting, value) + corrected(m_settings, m_did, setting);
        l << (to.isEmpty() ? T("%1 - there is no other camera that can have this.").arg(what) : T("%1 - is also applied to: %2").arg(what, to.join(", ")));
        if (!without.isEmpty()) l << T("Left out, because the setting or this value does not exist there or cannot be changed: %1").arg(without.join(", "));
        m_passed->setText(l.join('\n'));
        refresh();
    }

    Library *m_library;
    CameraSettings *m_settings;
    QListWidget *m_cameras;
    QLabel *m_title, *m_when, *m_notice, *m_corrections, *m_waiting, *m_applied, *m_notes, *m_passed, *m_error, *m_hint;
    QPushButton *m_read, *m_report, *m_cancel, *m_understand, *m_undo;
    QScrollArea *m_area;
    QList<QByteArray> m_ids;
    QByteArray m_did, m_last;                                   /* the camera that is shown; the same after the window was closed */
    QVector<Row> m_rows;
    QElapsedTimer m_looked;                                     /* since the last refresh() */
    int m_version = -1;                                         /* of the settings, at that time */
    QDateTime m_asked;                                          /* invalid: there is an answer */
    bool m_understood = false, m_trying = false, m_running = false;      /* of the camera that is shown */
    bool m_online = false, m_building = false, m_filling = false, m_refreshing = false;
};

QWidget *settings_window(Library *library, CameraSettings *settings) { return new SettingsWindow(library, settings); }
