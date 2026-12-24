#include "settings_window.h"
#include "connect.h"
#include "style.h"
#include "text.h"
#include <QCheckBox>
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
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTimer>
#include <algorithm>

typedef CameraSettings CS;

static const char STYLE[] =
    "QSpinBox{background:#ffffff;border:1px solid #cccccc;border-radius:4px;padding:4px 6px}"
    "QComboBox:disabled,QSpinBox:disabled,QTimeEdit:disabled{color:#7f7f7f;background:#f2f2f2}"
    "QCheckBox:disabled{color:#7f7f7f}"
    "QScrollArea,QWidget#page{background:#ffffff;border:0}"
    "QLabel#title{font-weight:bold}"
    "QLabel#group{color:#008770;font-weight:bold;border:0;border-bottom:1px solid #cccccc;padding:10px 0 4px 0}"
    "QLabel#fixed,QLabel#note[kind=\"quiet\"]{color:#7f7f7f}"
    "QLabel#note[kind=\"bad\"]{color:#c62828}"
    "QLabel#applied{color:#008770}";
static const int CARD_WIDTH = 196, CONTROL_WIDTH = 190;
static const int LOCK_SECONDS = 30;                             /* the longest time that a control is locked for a change on its way */
static const int COMMIT_MS = 1200;                              /* after a click on an arrow: the next one may follow */
#ifndef LOOK_MS
#define LOOK_MS 1000                                            /* shorter in the tests */
#endif
static const int LINES = 5;                                     /* of changes that are told one by one */

/* ---- the texts ---- */

enum Group { Image, Recording, Itself, Groups };
struct Name { const char *setting; Group group; QString (*text)(); };

/* In the order of the window. The space on the card is one line for three settings. */
static const Name NAMES[] = {
    { "night_vision", Image, [] { return T("Night vision"); } },
    { "time_stamp", Image, [] { return T("Time stamp"); } },
    { "flip", Image, [] { return T("Flip image"); } },
    { "hdr", Image, [] { return T("HDR"); } },
    { "low_light_colour", Image, [] { return T("Colour in low light"); } },
    { "card_recording", Recording, [] { return T("Recording to the SD card"); } },
    { "tracking", Recording, [] { return T("Motion tracking"); } },
    { "motion_detection", Recording, [] { return T("Motion detection"); } },
    { "motion_interval", Recording, [] { return T("Time between two alarms (minutes)"); } },
    { "motion_sensitivity", Recording, [] { return T("Sensitivity"); } },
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

static QString word(const QString &w)
{
    static const struct { const char *word; QString (*text)(); } words[] = {
        { "auto", [] { return T("Automatic"); } }, { "on", [] { return T("On"); } }, { "off", [] { return T("Off"); } },
        { "never", [] { return T("Never"); } }, { "motion", [] { return T("Only when something moves"); } }, { "always", [] { return T("Always"); } },
        { "low", [] { return T("Low"); } }, { "medium", [] { return T("Medium"); } }, { "high", [] { return T("High"); } },
        { "normal", [] { return T("In order"); } }, { "missing", [] { return T("No card"); } }, { "full", [] { return T("Full"); } }, { "broken", [] { return T("Damaged"); } },
        { "formatting", [] { return T("Being formatted"); } }, { "ejected", [] { return T("Ejected"); } }, { "repairing", [] { return T("Being repaired"); } }, { "ejecting", [] { return T("Being ejected"); } },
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

/* The names of these numbers are those of the MIoT cloud. Its own text is never shown. */
static QString problemText(CS::Problem p, int code)
{
    if (p == CS::NoAnswer) return T("there was no answer");
    if (p == CS::NotTaken) return T("the camera has kept another value");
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

static bool inFront(const QWidget *w) { return w && w->isVisible() && !w->isMinimized() && w->isActiveWindow(); }

static QString cameraName(Library *library, const QByteArray &did)
{
    for (const dl_camera &c : library->cameras()) if (did == c.did) return Library::cameraName(c);
    return QString::fromUtf8(did);
}

/* The last ones first. */
static QString appliedText(Library *library, int from)
{
    QStringList l;
    for (int i = g_applied.size() - 1; i >= from && l.size() < LINES; i--)
        l << T("Applied: %1").arg(cameraName(library, g_applied[i].did) + " - " + nameOf(g_applied[i].name) + ": " + valueText(g_applied[i].name, g_applied[i].value));
    const int more = g_applied.size() - from - l.size();
    if (more > 0) l << T("and %1 more").arg(more);
    return l.join('\n');
}

QString settings_news(Library *library, CameraSettings *settings, const QWidget *window)
{
    g_applied += settings->takeApplied();
    if (inFront(window)) settings_told();
    return appliedText(library, g_told);
}

void settings_told() { g_told = g_applied.size(); }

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
        g->addWidget(m_read = new QPushButton, 0, 2, 2, 1, Qt::AlignTop);
        g->addWidget(m_when = label("hint"), 1, 1);
        g->addWidget(m_area = new QScrollArea, 2, 1, 1, 2);
        m_area->setWidgetResizable(true);
        m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_area->setFrameShape(QFrame::NoFrame);
        QHBoxLayout *line = new QHBoxLayout;
        line->addWidget(m_waiting = label("waiting"), 1);
        line->addWidget(m_cancel = new QPushButton);
        g->addLayout(line, 3, 0, 1, 3);
        g->addWidget(m_applied = label("applied"), 4, 0, 1, 3);
        g->addWidget(m_passed = label("passed"), 5, 0, 1, 3);
        g->addWidget(m_error = label("error"), 6, 0, 1, 3);
        g->addWidget(m_hint = label("hint"), 7, 0, 1, 3);
        g->setColumnStretch(1, 1);
        g->setRowStretch(2, 1);
        m_read->setObjectName("read");
        m_cancel->setObjectName("cancel_waiting");
        for (QPushButton *b : { m_read, m_cancel }) b->setAutoDefault(false);

        connect(m_cameras, &QListWidget::currentRowChanged, this, [this](int) { if (!m_building) choose(); });
        connect(m_read, &QPushButton::clicked, this, [this] { ask(); refresh(); });
        connect(m_cancel, &QPushButton::clicked, this, [this] {
            if (const Model *m = m_settings->model(m_did)) for (const Setting &s : m->settings) if (m_settings->change(m_did, s.name).state == CS::Waiting) m_settings->cancel(m_did, s.name);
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
        if (!e->spontaneous()) { commit(); g_applied.remove(0, g_told); g_told = 0; }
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
        m_cancel->setText(T("Cancel the waiting changes"));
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
        const QString titles[Groups] = { T("Image"), T("Recording and detection"), T("Camera") };
        for (int group = 0; m && group < Groups; group++) {
            bool first = true;
            for (const Name &n : NAMES) {
                const Setting *s = m->find(n.setting);
                if (!s || n.group != group) continue;
                if (first) { QLabel *l = label("group"); l->setText(titles[group]); l->setIndent(0); v->addWidget(l); }
                first = false;
                add(v, *s, n.text());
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
        if (s.readOnly) {
            g->addWidget(r.fixed = label("fixed"), 0, 1);
            r.fixed->setWordWrap(false);
            r.fixed->setMinimumWidth(CONTROL_WIDTH);
            g->addWidget(r.note = label("note"), 0, 2);
        } else {
            r.control = control(s);
            r.control->setObjectName("control");
            r.control->setMinimumWidth(CONTROL_WIDTH);
            r.control->setAccessibleName(text);
            r.control->installEventFilter(this);
            r.control->setContextMenuPolicy(Qt::NoContextMenu);  /* that of the row comes up instead */
            for (QLineEdit *e : r.control->findChildren<QLineEdit *>()) e->setContextMenuPolicy(Qt::NoContextMenu);
            g->addWidget(r.control, 0, 1);
            r.line->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(r.line, &QWidget::customContextMenuRequested, this, [this, name](const QPoint &p) { if (Row *r = row(name)) menu(name, r->line->mapToGlobal(p)); });
        }
        if (!s.readOnly) {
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
                connect(r.timer, &QTimer::timeout, this, [this, name] { if (Row *r = row(name)) commit(*r); refresh(); });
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
            static const QStringList order = { "auto", "on", "off", "always", "motion", "never", "low", "medium", "high" };     /* the same for every model */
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
        connect(box, &QAbstractSpinBox::editingFinished, this, [this, name] { Row *r = row(name); if (r && r->timer->isActive()) { commit(*r); refresh(); } });
        return box;
    }

    Row *row(const QString &name)
    {
        for (Row &r : m_rows) if (r.setting.name == name) return &r;
        return nullptr;
    }

    void want(Row &r, const QVariant &value)
    {
        m_passed->clear();
        m_settings->want(m_did, r.setting.name, value);
        refresh();
    }

    void later(const QString &name) { Row *r = row(name); if (r && !m_filling) r->timer->start(); }

    static QVariant entered(const Row &r)
    {
        if (const QSpinBox *b = qobject_cast<QSpinBox *>(r.control)) return b->value();
        return static_cast<QTimeEdit *>(r.control)->time().toString("HH:mm:ss");
    }
    void commit(Row &r)
    {
        r.timer->stop();
        const QVariant v = r.setting.checked(entered(r));
        if (v.isValid() && v != r.shown) m_settings->want(m_did, r.setting.name, v);
    }
    void commit()                                               /* before the rows go away */
    {
        for (Row &r : m_rows) if (r.timer) {
            if (QLineEdit *e = r.control->findChild<QLineEdit *>()) if (e->isModified()) static_cast<QAbstractSpinBox *>(r.control)->interpretText();
            if (r.timer->isActive()) commit(r);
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

    void note(Row &r, const QString &text, const char *kind)
    {
        say(r.note, text);
        if (r.note->property("kind").toByteArray() == kind) return;
        r.note->setProperty("kind", QByteArray(kind));
        r.note->style()->unpolish(r.note);
        r.note->style()->polish(r.note);
    }

    /* When most of what is shown was read. The others tell their own time. */
    QString usualTime() const
    {
        QMap<QString, int> times;
        for (const Row &r : m_rows) { const CS::Known k = m_settings->known(m_did, r.setting.name); if (k.value.isValid()) times[minute(k.read)]++; }
        QString best;
        for (QMap<QString, int>::const_iterator t = times.constBegin(); t != times.constEnd(); ++t) if (best.isEmpty() || *t >= times[best]) best = t.key();
        return best;
    }

    void show(Row &r, const QString &usual, CS::Reach reach)
    {
        const QString name = r.setting.name;
        const CS::Known k = m_settings->known(m_did, name);
        const bool known = k.value.isValid();
        const QString own = known && minute(k.read) != usual ? T("Read: %1").arg(minute(k.read)) : QString();
        r.name->setToolTip(known ? T("Read: %1").arg(minute(k.read)) : T("Not read yet"));
        if (r.fixed) {
            const auto space = [this](const char *s) { return gigabytes(m_settings->known(m_did, s).value); };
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
        const bool enabled = m_settings->available() && !locked;
        if (!enabled && r.control->hasFocus()) m_area->setFocus();      /* or the next key would change the setting below */
        r.control->setEnabled(enabled);
        const QString before = T("The camera has: %1").arg(known ? valueText(name, k.value) + " (" + minute(k.read) + ")" : T("unknown"));
        const QString dot = QString(QChar(0x25CF)) + ' ';
        switch (c.state) {
        case CS::Settled: note(r, known ? own : T("Not read yet"), "quiet"); break;
        case CS::Sending: note(r, T("Being applied...") + ' ' + before, "quiet"); break;
        case CS::Waiting: note(r, dot + (reach != CS::Online ? T("Waits until the camera is online.") : c.problem ? T("Is tried again: %1.").arg(problemText(c.problem, c.code)) : T("Waits to be sent.")) + ' ' + before, "waiting"); break;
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
        for (Row &r : m_rows) show(r, usual, reach);

        const int waiting = m ? count(m_did, CS::Waiting) : 0;
        say(m_waiting, !waiting ? QString() : online ? T("Waiting changes: %1").arg(waiting) : T("Waiting changes: %1. They are applied once the camera is online.").arg(waiting));
        m_cancel->setVisible(waiting);

        if (inFront(this)) { g_applied += m_settings->takeApplied(); settings_told(); }
        say(m_applied, appliedText(m_library, 0));
        say(m_passed, m_passed->text());
        QDateTime last;
        if (m) for (const Setting &s : m->settings) last = qMax(last, m_settings->known(m_did, s.name).read);
        if (last.isValid() && last >= m_asked) m_asked = QDateTime();
        say(m_error, !available ? T("The settings cannot be read or changed with this version of the app.") : m_asked.isValid() && !reading && online ? T("The settings could not be read.") : QString());
        m_hint->setVisible(m && available);
    }

    /* ---- all cameras ---- */

    void menu(const QString &name, const QPoint &where)
    {
        Row *r = row(name);
        if (!r) return;
        if (r->timer && r->timer->isActive()) { commit(*r); refresh(); }
        const QVariant value = r->shown;
        QMenu m(this);
        m.setObjectName("setting_menu");
        const QAction *all = m.addAction(T("Apply to all cameras"));
        m.actions()[0]->setEnabled(value.isValid() && m_settings->available());
        if (m.exec(where) == all) applyToAll(name, value);
    }

    /* The camera that is shown has the value already, or is about to get it. */
    void applyToAll(const QString &setting, const QVariant &value)
    {
        QStringList to, without;
        for (const QByteArray &did : m_ids) {
            if (did == m_did) {
                if (m_settings->change(did, setting).state == CS::Failed) m_settings->want(did, setting, value);
                continue;
            }
            (m_settings->want(did, setting, value) ? to : without) << name(did);
        }
        QStringList l;
        const QString what = nameOf(setting) + ": " + valueText(setting, value);
        l << (to.isEmpty() ? T("%1 - there is no other camera that can have this.").arg(what) : T("%1 - is also applied to: %2").arg(what, to.join(", ")));
        if (!without.isEmpty()) l << T("Left out, because the setting or this value does not exist there or cannot be changed: %1").arg(without.join(", "));
        m_passed->setText(l.join('\n'));
        refresh();
    }

    Library *m_library;
    CameraSettings *m_settings;
    QListWidget *m_cameras;
    QLabel *m_title, *m_when, *m_waiting, *m_applied, *m_passed, *m_error, *m_hint;
    QPushButton *m_read, *m_cancel;
    QScrollArea *m_area;
    QList<QByteArray> m_ids;
    QByteArray m_did, m_last;                                   /* the camera that is shown; the same after the window was closed */
    QVector<Row> m_rows;
    QElapsedTimer m_looked;                                     /* since the last refresh() */
    int m_version = -1;                                         /* of the settings, at that time */
    QDateTime m_asked;                                          /* invalid: there is an answer */
    bool m_online = false, m_building = false, m_filling = false, m_refreshing = false;
};

QWidget *settings_window(Library *library, CameraSettings *settings) { return new SettingsWindow(library, settings); }
