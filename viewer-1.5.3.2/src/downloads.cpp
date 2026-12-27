#include "downloads.h"
#include "open_file.h"
#include "preview.h"
#include "style.h"
#include "text.h"
#include <QAbstractTableModel>
#include <QApplication>
#include <QHideEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QStorageInfo>
#include <QThread>
#include <QTimeEdit>
#include <QDateEdit>
#include <QCalendarWidget>
#include <QTimer>
#include <QTreeView>
#include <algorithm>
#include <functional>
#include <new>

static Library *g_library;
static Connector *g_connector;

static const QColor RED(0xc6, 0x28, 0x28), GREEN(0x00, 0x87, 0x70), GREY(0x7f, 0x7f, 0x7f);

static bool inFront(const QWidget *w) { return w->isVisible() && !w->isMinimized() && w->isActiveWindow(); }

static const int CARD_WIDTH = 196, CARD_HEIGHT = 54;        /* of a camera, with the space around it */

static QLocale text_locale() { return text_turkish() ? QLocale(QLocale::Turkish) : T("Download") == QLatin1String("Download") ? QLocale(QLocale::English) : QLocale(QLocale::Chinese); }
static QDateTime at(DWORD start) { return QDateTime::fromSecsSinceEpoch(start); }
static QString megabytes(DWORD bytes) { return text_locale().toString(bytes / 1048576.0, 'f', 1); }

/* ---- the table of recordings ---- */

struct Row { QByteArray did; dl_clip clip; };
inline bool operator==(const Row &a, const Row &b) { return a.clip.start == b.clip.start && a.did == b.did; }

/* The status is asked for when a row is painted, so it needs no update of the rows. */
class Clips : public QAbstractTableModel {
public:
    enum { Camera, Recording, Length, Status, Columns };
    using QAbstractTableModel::QAbstractTableModel;
    std::function<QString(const Row &, QColor *)> status;
    std::function<QString(const QByteArray &)> cameraName;
    bool dates = false;                                     /* the rows are not all of one day */

    const QVector<Row> &rows() const { return m_rows; }
    void setRows(const QVector<Row> &rows) { beginResetModel(); m_rows = rows; endResetModel(); }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override { return parent.isValid() ? 0 : m_rows.size(); }
    int columnCount(const QModelIndex & = QModelIndex()) const override { return Columns; }
    QVariant headerData(int section, Qt::Orientation o, int role) const override
    {
        if (o != Qt::Horizontal || role != Qt::DisplayRole) return QVariant();
        return section == Camera ? T("Camera") : section == Recording ? T("Recorded at") : section == Length ? T("Length") : T("Status");
    }
    QVariant data(const QModelIndex &i, int role) const override
    {
        if (!i.isValid() || i.row() >= m_rows.size()) return QVariant();
        const Row &r = m_rows[i.row()];
        if (i.column() == Status && (role == Qt::DisplayRole || role == Qt::ToolTipRole || role == Qt::ForegroundRole)) {
            QColor color;
            const QString s = status(r, &color);
            if (role == Qt::ForegroundRole) return color.isValid() ? QVariant(color) : QVariant();
            return s;
        }
        if (role != Qt::DisplayRole) return QVariant();
        switch (i.column()) {
        case Camera:    return cameraName(r.did);
        case Recording: return at(r.clip.start).toString(dates ? "yyyy-MM-dd  HH:mm:ss" : "HH:mm:ss");
        default:        if (!r.clip.seconds) return QVariant();     /* not known */
                        return QString("%1:%2").arg(r.clip.seconds / 60).arg(r.clip.seconds % 60, 2, 10, QChar('0'));
        }
    }

private:
    QVector<Row> m_rows;
};

/* ---- the window ---- */

/* The app looks for files of its own in the current folder, which a file dialog of Windows can change. */
struct SameFolder { const QString was = QDir::currentPath(); ~SameFolder() { QDir::setCurrent(was); } };

class Window : public QDialog {
public:
    Window() : QDialog(nullptr, Qt::Window | Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint)
    {
        setObjectName("sd_downloads");
        setStyleSheet(WINDOW_STYLE);
        setAttribute(Qt::WA_QuitOnClose, false);            /* the app ends with its own window */
        resize(1160, 700);

        QGridLayout *g = new QGridLayout(this);
        g->setSpacing(8);
        g->addWidget(m_cameraLabel = new QLabel, 0, 0, Qt::AlignTop);
        QHBoxLayout *topRow = new QHBoxLayout;
        topRow->addWidget(m_camera = new QListWidget, 1);
        QVBoxLayout *cameraActions = new QVBoxLayout;
        cameraActions->setSpacing(4);
        QHBoxLayout *cameraButtons = new QHBoxLayout;
        cameraButtons->setSpacing(6);
        cameraButtons->addStretch();
        cameraButtons->addWidget(m_checkNow = new QPushButton);
        cameraButtons->addWidget(m_connect = new QPushButton);
        cameraButtons->addWidget(m_remove = new QPushButton);     /* not shown together with Connect */
        cameraActions->addLayout(cameraButtons);
        cameraActions->addWidget(m_nextCheck = new QLabel, 0, Qt::AlignRight);
        cameraActions->addStretch();
        topRow->addLayout(cameraActions);
        g->addLayout(topRow, 0, 1, 1, 3);
        m_checkNow->setObjectName("check_now");
        m_nextCheck->setObjectName("next_check");
        m_cameraLabel->setMargin(4);
        m_camera->setObjectName("cameras");
        m_camera->setFlow(QListView::LeftToRight);
        m_camera->setWrapping(true);
        m_camera->setResizeMode(QListView::Adjust);
        m_camera->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_camera->setTextElideMode(Qt::ElideRight);
        m_camera->viewport()->installEventFilter(this);

        QHBoxLayout *row = new QHBoxLayout;
        row->addWidget(m_views = new QListWidget);
        row->addWidget(m_table = new QTreeView, 1);
        row->addWidget(m_preview = new Preview, 0, Qt::AlignTop);
        g->addLayout(row, 1, 0, 1, 4);
        m_views->setObjectName("views");
        m_views->setFixedWidth(210);
        m_views->addItems(QStringList() << "" << "");       /* the queue and all recordings are always there */
        m_views->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_views->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_model = new Clips(this);
        m_model->status = [this](const Row &r, QColor *c) { return clipStatus(r, c); };
        m_model->cameraName = [this](const QByteArray &did) { return m_names.value(did, QString::fromUtf8(did)); };
        m_table->setModel(m_model);
        m_table->setRootIsDecorated(false);
        m_table->setUniformRowHeights(true);
        m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_table->header()->setSectionsMovable(false);
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        m_camera->setContextMenuPolicy(Qt::CustomContextMenu);
        m_table->setColumnWidth(Clips::Camera, 140);
        m_table->setColumnWidth(Clips::Recording, 160);
        m_table->setColumnWidth(Clips::Length, 70);

        g->addWidget(m_selectHint = new QLabel, 2, 0, 1, 4);
        m_selectHint->setObjectName("hint");
        row = new QHBoxLayout;
        row->addWidget(m_all = new QPushButton);
        row->addWidget(m_new = new QPushButton);
        row->addWidget(m_none = new QPushButton);
        row->addStretch();
        row->addWidget(m_delete = new QPushButton);
        row->addSpacing(16);
        row->addWidget(m_joinLabel = new QLabel);
        row->addWidget(m_join = new QComboBox);
        row->addWidget(m_download = new QPushButton);
        m_download->setObjectName("primary");
        m_download->setMinimumWidth(120);                   /* room for a count */
        g->addLayout(row, 3, 0, 1, 4);
        row = new QHBoxLayout;
        row->addWidget(m_rangeLabel = new QLabel);
        row->addWidget(m_fromDay = new QDateEdit);
        row->addWidget(m_from = new QTimeEdit(QTime(12, 0)));
        row->addWidget(new QLabel(QString(QChar(0x2013))));
        row->addWidget(m_toDay = new QDateEdit);
        row->addWidget(m_to = new QTimeEdit(QTime(13, 0)));
        row->addWidget(m_range = new QPushButton);
        row->addStretch();
        row->addWidget(m_plan = new QLabel);
        g->addLayout(row, 4, 0, 1, 4);
        m_plan->setObjectName("plan");

        row = new QHBoxLayout;
        row->addWidget(m_progress = new QProgressBar, 1);
        row->addWidget(m_retry = new QPushButton);
        row->addWidget(m_cancelSome = new QPushButton);
        row->addWidget(m_cancel = new QPushButton);
        QVBoxLayout *column = new QVBoxLayout;
        column->addLayout(row);
        column->addWidget(m_now = new QLabel);
        column->addWidget(m_error = new QLabel);
        m_now->setObjectName("now");
        m_error->setObjectName("error");
        for (QLabel *l : { m_now, m_error }) { l->setTextFormat(Qt::PlainText); l->setWordWrap(true); }
        g->addLayout(column, 5, 0, 1, 4);

        g->addWidget(m_folderLabel = new QLabel, 6, 0);
        row = new QHBoxLayout;
        row->addWidget(m_folder = new QLineEdit, 1);
        row->addWidget(m_folders = new QComboBox);
        row->addWidget(m_import = new QPushButton);
        g->addLayout(row, 6, 1);
        g->addWidget(m_change = new QPushButton, 6, 2);
        g->addWidget(m_open = new QPushButton, 6, 3);
        m_folder->setReadOnly(true);                        /* unlike a label, a long path does not widen the window */

        QFrame *line = new QFrame;
        line->setFrameShape(QFrame::HLine);
        g->addWidget(line, 7, 0, 1, 4);

        row = new QHBoxLayout;
        row->addWidget(m_autoLabel = new QLabel);
        row->addWidget(m_mode = new QComboBox);
        row->addWidget(m_time = new QTimeEdit);
        row->addSpacing(16);
        row->addWidget(m_autoJoinLabel = new QLabel);
        row->addWidget(m_autoJoin = new QComboBox);
        row->addStretch();
        row->addWidget(m_awake = new QCheckBox);
        g->addLayout(row, 8, 0, 1, 4);
        row = new QHBoxLayout;
        row->addWidget(m_older = new QCheckBox);
        row->addWidget(m_include = new QCheckBox);
        row->addWidget(m_autoOpen = new QCheckBox);
        row->addStretch();
        g->addLayout(row, 9, 0, 1, 4);
        g->addWidget(m_hint = new QLabel, 10, 0, 1, 4);
        m_hint->setObjectName("hint");
        m_hint->setWordWrap(true);
        g->setColumnStretch(1, 1);
        g->setRowStretch(1, 1);
        for (QPushButton *b : findChildren<QPushButton *>()) b->setAutoDefault(false);

        m_join->setObjectName("join");
        m_autoJoin->setObjectName("auto_join");
        m_folders->setObjectName("folders");
        m_folders->addItems(QStringList() << "" << "");
        m_folders->setCurrentIndex(g_library->oneFolder());
        for (int i = JoinNone; i <= JoinLength; i++) { m_join->addItem(QString()); if (i <= JoinMinutes) m_autoJoin->addItem(QString()); }
        for (QComboBox *b : { m_join, m_autoJoin, m_folders }) b->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        m_mode->addItems(QStringList() << "" << "" << "");
        m_mode->setCurrentIndex(g_library->autoMode());
        m_from->setObjectName("range_from");
        m_to->setObjectName("range_to");
        m_fromDay->setObjectName("range_from_day");
        m_toDay->setObjectName("range_to_day");
        m_range->setObjectName("range");
        for (QDateEdit *d : { m_fromDay, m_toDay }) {
            d->setDisplayFormat("yyyy-MM-dd");              /* as in the list */
            d->setCalendarPopup(true);
            d->setKeyboardTracking(false);                  /* the other one follows when a date is complete */
        }
        for (QTimeEdit *t : { m_time, m_from, m_to }) t->setDisplayFormat("HH:mm");
        m_time->setTime(g_library->autoTime());
        m_older->setChecked(g_library->autoOlder());
        m_autoOpen->setChecked(g_library->autoOpen());
        m_awake->setChecked(g_library->keepAwake());

        connect(m_camera, &QListWidget::currentRowChanged, this, [this](int) { if (!m_building) rebuild(); });
        connect(m_views, &QListWidget::currentRowChanged, this, [this](int) { if (!m_building) { showRows(false); updateButtons(); showPreview(); } });
        connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { updateButtons(); showPreview(); });
        connect(m_table, &QTreeView::doubleClicked, this, [this](const QModelIndex &i) { activate(m_model->rows()[i.row()]); });
        connect(m_table, &QTreeView::customContextMenuRequested, this, [this](const QPoint &p) { if (m_table->indexAt(p).isValid()) clipMenu(m_table->viewport()->mapToGlobal(p)); });
        connect(m_camera, &QListWidget::customContextMenuRequested, this, [this](const QPoint &p) { if (const QListWidgetItem *i = m_camera->itemAt(p)) cameraMenu(i->data(Qt::UserRole).toByteArray(), m_camera->viewport()->mapToGlobal(p)); });
        /* These can be disabled by what they do. Qt would give the focus to the next box then, and select the text in it. */
        for (QPushButton *b : { m_download, m_delete, m_retry, m_cancelSome, m_cancel, m_none, m_checkNow }) connect(b, &QPushButton::clicked, this, [this] { m_table->setFocus(); });
        connect(m_delete, &QPushButton::clicked, this, [this] { remove(); });
        connect(m_retry, &QPushButton::clicked, this, [this] { retry(); });
        connect(m_cancelSome, &QPushButton::clicked, this, [this] { cancelSelected(); });
        connect(m_awake, &QCheckBox::clicked, this, [](bool on) { g_library->setKeepAwake(on); });
        connect(m_all, &QPushButton::clicked, this, [this] { m_table->setFocus(); m_table->selectAll(); });
        connect(m_new, &QPushButton::clicked, this, [this] { m_table->setFocus(); select([this](const Row &r) { return !have(r); }); });
        connect(m_range, &QPushButton::clicked, this, [this] {
            Library::Offsets offsets = { -1, false, 0 };
            const QDateTime from(m_fromDay->date(), m_from->time(), Qt::UTC), to(m_toDay->date(), m_to->time(), Qt::UTC);
            const bool all = m_views->currentRow() == AllView;
            m_table->setFocus();
            select([&](const Row &r) { return all ? Library::inPeriod(r.clip, from, to, offsets) : Library::inHours(r.clip, m_from->time(), m_to->time(), offsets); });
            showSelection();
        });
        connect(m_fromDay, &QDateEdit::dateChanged, this, [this](const QDate &d) { if (m_toDay->date() < d) m_toDay->setDate(d); });
        connect(m_toDay, &QDateEdit::dateChanged, this, [this](const QDate &d) { if (m_fromDay->date() > d) m_fromDay->setDate(d); });
        connect(m_none, &QPushButton::clicked, this, [this] { m_table->clearSelection(); });
        connect(m_download, &QPushButton::clicked, this, [this] { download(); });
        connect(m_cancel, &QPushButton::clicked, this, [this] { g_library->cancelAll(); refresh(); });
        connect(m_change, &QPushButton::clicked, this, [this] {
            const SameFolder same;
            const QString d = QFileDialog::getExistingDirectory(this, T("Folder"), g_library->folder());
            if (d.isEmpty()) return;
            g_library->setFolder(d);
            texts();
            rebuild();
        });
        connect(m_folders, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { g_library->setOneFolder(i == 1); refresh(); });
        connect(m_open, &QPushButton::clicked, this, [this] {
            QDir().mkpath(g_library->folder());
            show(g_library->folder());
        });
        connect(m_join, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { choosePeriod(false, i); });
        connect(m_autoJoin, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { choosePeriod(true, i); });
        connect(m_mode, QOverload<int>::of(&QComboBox::activated), this, [this](int) { storeAuto(); });
        connect(m_time, &QTimeEdit::editingFinished, this, [this] { storeAuto(); });
        connect(m_older, &QCheckBox::clicked, this, [this] { storeAuto(); });
        connect(m_connect, &QPushButton::clicked, this, [this] { g_connector->open(m_did, QDateTime::currentDateTime(), true); refresh(); });
        connect(m_checkNow, &QPushButton::clicked, this, [this] { g_connector->checkNow(m_did, QDateTime::currentDateTime()); refresh(); });
        connect(m_import, &QPushButton::clicked, this, [this] { importCard(); });
        connect(m_remove, &QPushButton::clicked, this, [this] { removeCamera(); });
        connect(m_autoOpen, &QCheckBox::clicked, this, [this](bool on) { g_library->setAutoOpen(on); refresh(); });
        connect(m_include, &QCheckBox::clicked, this, [this](bool on) { g_library->setAutoCamera(m_did, on); refresh(); });

        QTimer *t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this] { if (isVisible() && (version() != m_version || (inFront(this) && !m_inFront))) refresh(); });
        t->start(500);
        connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { m_preview->say(QString()); Library::clearPreviews(); });
        texts();
    }

    static QStringList trouble(Library *library, const Connector *connector, const QWidget *window)
    {
        const QHash<QByteArray, Connector::Reason> blocked = connector->blocked();
        const Trouble t = library->trouble(blocked.keys().toSet(), QDateTime::currentDateTime());
        QStringList lines;
        if (!t.any()) return lines;
        QHash<QByteArray, QString> names;
        for (const dl_camera &c : library->cameras()) names.insert(c.did, Library::cameraName(c));
        const bool told = window && inFront(window);
        if (!t.folder.isEmpty()) lines << badFolder(t.folder);
        if (t.paused) lines << paused(t.paused);
        for (const QByteArray &did : t.cameras) lines << names.value(did, QString::fromUtf8(did)) + ": " + notOpened(blocked[did]);
        if (told) return lines;
        if (!t.failed.isEmpty()) lines << failedLine(t.failed[0], names.value(t.failed[0].did, QString::fromUtf8(t.failed[0].did)), t.failed.size());
        if (t.join) lines << notJoined(t.join);
        if (t.exported) lines << notWritten(t.exported);
        if (t.missing) lines << notCome(t.missing);
        return lines;
    }

protected:
    void changeEvent(QEvent *e) override
    {
        if (e->type() == QEvent::LanguageChange) { texts(); if (isVisible()) rebuild(); }
        QDialog::changeEvent(e);
    }
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Resize && o == m_camera->viewport()) cardRows();
        return QDialog::eventFilter(o, e);
    }
    void hideEvent(QHideEvent *e) override
    {
        if (e->spontaneous()) m_preview->pause(); else closePreview();
        QDialog::hideEvent(e);
    }
    void showEvent(QShowEvent *e) override
    {
        if (!e->spontaneous()) {                            /* not when it was only minimized */
            g_library->lookAgain();
            m_notDeleted = false;
            m_missed.clear();
            if (m_importSeen) g_library->forgetImport();
            if (m_exportSeen) g_library->forgetExport();
            m_did.clear();
            m_list = 0;
            refresh();
        }
        QDialog::showEvent(e);
    }

private:
    /* The entries on the left: the queue, all recordings, and one for each day. */
    enum { QueueView, AllView, FirstDay };
    struct Day { QDate date; int first, last; };            /* indexes into m_clips */

    static LONG version() { return dl_version() + g_connector->version() + g_library->version(); }

    void texts()
    {
        setWindowTitle(T("SD card recordings"));
        m_selectHint->setText(T("Select with a click, by dragging, or with Shift and Ctrl. A double click downloads a recording, or plays it when it is there."));
        m_all->setText(T("Select all"));
        m_new->setText(T("Select not downloaded"));
        m_none->setText(T("Clear selection"));
        rangeLabel();
        m_range->setText(T("Select"));
        for (QDateEdit *d : { m_fromDay, m_toDay }) { d->setLocale(text_locale()); d->calendarWidget()->setLocale(text_locale()); }
        m_cancel->setText(T("Cancel all"));
        m_cancelSome->setText(T("Cancel selected"));
        m_retry->setText(T("Retry failed"));
        m_delete->setText(T("Delete"));
        m_awake->setText(T("Keep the computer awake while downloading"));
        m_preview->texts();
        m_folderLabel->setText(T("Folder"));
        m_folder->setText(QDir::toNativeSeparators(g_library->folder()));
        m_folder->setToolTip(m_folder->text());
        m_folder->setCursorPosition(0);
        m_folders->setItemText(0, T("A folder for each day"));
        m_folders->setItemText(1, T("One folder for each camera"));
        m_folders->setToolTip(T("For new downloads. Recordings that are here already stay where they are. On a FAT32 drive, another folder begins after 15,000 files."));
        m_change->setText(T("Change..."));
        m_open->setText(T("Open folder"));
        m_autoLabel->setText(T("Automatic download"));
        m_mode->setItemText(AutoOff, T("Off"));
        m_mode->setItemText(AutoAlways, T("As soon as recorded"));
        m_mode->setItemText(AutoDaily, T("Every day at"));
        m_older->setText(T("Older recordings too"));
        m_include->setText(T("Include this camera"));
        m_autoOpen->setText(T("Open cameras that are not playing"));
        m_connect->setText(T("Connect"));
        m_checkNow->setText(T("Check now"));
        m_remove->setText(T("Remove from list"));
        m_import->setText(T("Import from card..."));
        m_import->setToolTip(T("Copies the recordings from the SD card of the selected camera, when the card is in a card reader."));
        m_joinLabel->setText(T("Save as"));
        m_autoJoinLabel->setText(T("Save as"));
        joinTexts();
        m_hint->setText(T("For a download, a camera that is not playing is opened in the main window and closed again afterwards."));
        emit m_model->headerDataChanged(Qt::Horizontal, 0, Clips::Columns - 1);
        updateButtons();
        autoControls();
    }

    void joinTexts()
    {
        for (QComboBox *b : { m_join, m_autoJoin }) {
            const JoinChoice how = g_library->joinChoice(b == m_autoJoin);
            b->setItemText(JoinNone, T("Separate clips"));
            b->setItemText(JoinHour, T("One video for each hour"));
            b->setItemText(JoinDay, T("One video for each day"));
            b->setItemText(JoinMonth, T("One video for each month"));
            b->setItemText(JoinMinutes, how.period == JoinMinutes ? T("One video for each slot of %1 minutes").arg(how.minutes) : T("Another length..."));
            if (b == m_join) {
                b->setItemText(JoinAll, T("One video for the whole selection"));
                b->setItemText(JoinLength, T("Videos of about 60 minutes"));
            }
            b->setCurrentIndex(how.period);
            b->setToolTip(T("Clips are joined, never split. Once a joined video is ready, the clips that were downloaded for it are removed."));
        }
    }

    void choosePeriod(bool automatic, int index)
    {
        JoinChoice how = g_library->joinChoice(automatic);
        bool ok = true;
        if (index == JoinMinutes) {
            const int n = QInputDialog::getInt(this, T("Save as"), T("Minutes in each slot"), how.period == JoinMinutes ? how.minutes : 30, 2, 60 * 24 * 31, 1, &ok, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
            if (ok) how.minutes = n;
        }
        if (ok) { how.period = JoinPeriod(index); g_library->setJoinChoice(automatic, how); }
        joinTexts();
        updateButtons();
    }

    void autoControls()
    {
        for (QWidget *w : { static_cast<QWidget *>(m_autoJoinLabel), static_cast<QWidget *>(m_autoJoin) }) w->setVisible(m_mode->currentIndex() != AutoOff);
        m_time->setVisible(m_mode->currentIndex() == AutoDaily);
        m_older->setVisible(m_mode->currentIndex() != AutoOff);
        m_autoOpen->setVisible(m_mode->currentIndex() != AutoOff);
        m_include->setVisible(m_mode->currentIndex() != AutoOff && !m_did.isEmpty());
    }

    void storeAuto()
    {
        g_library->setAuto(AutoMode(m_mode->currentIndex()), m_time->time(), m_older->isChecked());
        autoControls();
        refresh();
    }

    /* ---- an SD card in a card reader ---- */

    static QString gigabytes(qint64 bytes) { return text_locale().toString(bytes / 1073741824.0, 'f', 1); }

    void importCard()
    {
        const QVector<dl_camera> cams = cameras();
        const dl_camera *c = current(cams);
        if (!c || g_library->importState().running) return;
        const SameFolder same;
        const QStringList drives = Library::cardDrives();
        const QString from = drives.size() == 1 ? drives[0] : QFileDialog::getExistingDirectory(this, T("Import from card..."), drives.value(0));
        if (from.isEmpty()) return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        Card card = { QString(), {}, 0, ERROR_NOT_ENOUGH_MEMORY };      /* that stays if the thread cannot begin */
        QThread *reading = QThread::create([&card, from] { card = Library::readCard(from); });      /* some seconds for a card with large files; the cameras go on meanwhile */
        reading->start();
        while (!reading->wait(20)) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        delete reading;
        QVector<CardClip> clips;
        CardOwner owner = CardUnknown;
        QString other;
        try {
            clips = g_library->notHere(*c, card);
            owner = g_library->cardOwner(*c, card);
            if (owner == CardDiffers) for (const dl_camera &k : cams) if (other.isEmpty() && g_library->cardOwner(k, card) == CardMatches) other = Library::cameraName(k);
        } catch (const std::bad_alloc &) {
            clips.clear();
            card = Card{ QString(), {}, 0, ERROR_NOT_ENOUGH_MEMORY };
        }
        QApplication::restoreOverrideCursor();

        QStringList text;
        qint64 size = 0;
        for (const CardClip &k : clips) size += k.size;
        if (card.error) text << T("The card could not be read: %1").arg(reason(card.error));
        else if (card.clips.isEmpty()) text << T("No recordings were found there. Choose the card, or its folder MIJIA_RECORD_VIDEO.");
        else {
            const QString day = "yyyy-MM-dd";
            text << T("%1 recordings were found on the card, %2 to %3.").arg(card.clips.size()).arg(at(card.clips.first().start).toString(day), at(card.clips.last().start).toString(day));
            if (clips.isEmpty()) text << T("All of them are here already.");
            else {
                text << T("%1 of them (%2 GB) are not here yet and are copied to the folder of %3. Nothing on the card is changed.").arg(clips.size()).arg(gigabytes(size), Library::cameraName(*c));
                text << (owner == CardMatches ? T("The card belongs to this camera: its recordings match.")
                         : owner == CardUnknown ? T("It is not known whether the card belongs to this camera. Go on only if you are sure.")
                         : other.isEmpty() ? T("Caution: the card seems to belong to another camera. Its recordings do not match.")
                                           : T("Caution: the card seems to belong to %1, not to this camera.").arg(other));
            }
        }
        if (card.others) text << T("Other videos, which are left out: %1").arg(card.others);
        bool possible = !clips.isEmpty();
        if (possible) {
            if (!g_library->folderThere()) { refresh(); return; }
            const QStorageInfo disk(g_library->folder());
            const qint64 missing = size + Library::spareRoom - disk.bytesAvailable();
            if (disk.isValid() && missing > 0) { text << T("There is not enough space in the folder: %1 GB more are needed.").arg(gigabytes(missing)); possible = false; }
        }
        QMessageBox ask(possible && owner == CardMatches ? QMessageBox::Question : possible || card.error ? QMessageBox::Warning : QMessageBox::Information, T("Import from card..."), text.join("\n\n"), QMessageBox::NoButton, this);
        ask.setObjectName("ask_import");
        ask.setTextFormat(Qt::PlainText);                       /* it has names of cameras */
        QPushButton *yes = possible ? ask.addButton(T("Import"), QMessageBox::AcceptRole) : nullptr;
        QPushButton *no = ask.addButton(possible ? T("Cancel") : T("Close"), QMessageBox::RejectRole);
        ask.setDefaultButton(possible && owner == CardMatches ? yes : no);
        ask.exec();
        if (possible && ask.clickedButton() == yes) g_library->importCard(*c, card);
        refresh();
    }

    /* ---- what is shown ---- */

    /* Also those that the app does not show any more, at the end. */
    QVector<dl_camera> cameras()
    {
        const QVector<dl_camera> past = g_library->pastCameras();
        m_past.clear();
        for (const dl_camera &c : past) m_past.insert(c.did);
        return g_library->cameras() + past;
    }

    void removeCamera()
    {
        const QByteArray did = m_did;
        if (!m_past.contains(did)) return;
        QMessageBox ask(QMessageBox::Question, T("Remove from list"), T("%1 is no longer shown in the app. Remove it from this list too? The files that were downloaded from it stay in the folder.").arg(m_names.value(did)), QMessageBox::NoButton, this);
        ask.setObjectName("ask_remove");
        QPushButton *yes = ask.addButton(T("Remove from list"), QMessageBox::AcceptRole);
        ask.setDefaultButton(ask.addButton(T("Cancel"), QMessageBox::RejectRole));
        ask.exec();
        if (ask.clickedButton() != yes) return;
        closePreview();
        g_library->removePast(did);
        refresh();
    }

    /* As high as the cards need, up to three rows of them. */
    void cardRows()
    {
        const int in_row = qMax(1, m_camera->viewport()->width() / CARD_WIDTH);
        const int rows = qBound(1, (m_camera->count() + in_row - 1) / in_row, 3);
        m_camera->setFixedHeight(rows * CARD_HEIGHT);
    }

    const dl_camera *current(const QVector<dl_camera> &cams) const
    {
        const QByteArray did = m_camera->currentItem() ? m_camera->currentItem()->data(Qt::UserRole).toByteArray() : QByteArray();
        for (const dl_camera &c : cams) if (did == c.did) return &c;
        return nullptr;
    }

    /* Something changed in the background: the lists only when they did, the states always. */
    void refresh()
    {
        if (m_deleting) return;
        m_version = version();
        const QVector<dl_camera> cams = cameras();
        QStringList ids;
        for (const dl_camera &c : cams) { ids << c.did; m_names[c.did] = Library::cameraName(c); }
        if (ids != m_ids) {
            m_ids = ids;
            m_building = true;
            m_camera->clear();
            for (const dl_camera &c : cams) {
                QListWidgetItem *i = new QListWidgetItem(m_camera);
                i->setData(Qt::UserRole, QByteArray(c.did));
                i->setSizeHint(QSize(CARD_WIDTH, CARD_HEIGHT));
                if (m_did == c.did) m_camera->setCurrentItem(i);
            }
            if (!m_camera->currentItem()) m_camera->setCurrentRow(0);
            m_building = false;
            cardRows();
        }
        const dl_camera *c = current(cams);
        /* what was imported may not be in the list yet */
        const int imported = g_library->importState().done;
        const bool more = imported != m_imported && g_library->importState().did == m_did;
        m_imported = imported;
        /* On a full card the number of recordings stays the same, so it does not tell whether the list changed. */
        if (QByteArray(c ? c->did : "") != m_did || (c && c->list != m_list) || more) { rebuild(); return; }
        states(c);
    }

    void rebuild()
    {
        const QVector<dl_camera> cams = cameras();
        const dl_camera *c = current(cams);
        const bool same = QByteArray(c ? c->did : "") == m_did;
        const int view = m_views->currentRow();
        const QDate day = view >= FirstDay && view - FirstDay < m_days.size() ? m_days[view - FirstDay].date : QDate();
        const bool had_days = !m_days.isEmpty();

        m_did = c ? QByteArray(c->did) : QByteArray();
        m_list = c ? c->list : 0;
        m_unlisted.clear();
        m_clips = c ? g_library->recordings(*c, &m_unlisted) : QVector<dl_clip>();
        m_saved.clear();
        m_inVideo.clear();
        m_damaged.clear();
        if (c) here(*c);
        m_days.clear();
        for (int i = m_clips.size() - 1; i >= 0; i--) {     /* newest day first */
            const QDate d = at(m_clips[i].start).date();
            if (m_days.isEmpty() || m_days.last().date != d) m_days.append(Day{ d, i, i });
            else m_days.last().first = i;
        }

        m_building = true;
        const int scroll = m_views->verticalScrollBar()->value();
        while (m_views->count() > FirstDay + m_days.size()) delete m_views->takeItem(m_views->count() - 1);
        while (m_views->count() < FirstDay + m_days.size()) m_views->addItem(QString());
        int row = m_days.isEmpty() ? AllView : FirstDay;    /* the newest day, until another one is chosen */
        if (same && (view == QueueView || (view == AllView && had_days))) row = view;
        if (same) for (int i = 0; i < m_days.size(); i++) if (m_days[i].date == day) row = FirstDay + i;
        if ((!same || !had_days) && !m_days.isEmpty()) for (QDateEdit *d : { m_fromDay, m_toDay }) d->setDate(m_days.first().date);
        m_views->setCurrentRow(row);
        m_views->doItemsLayout();
        if (same) m_views->verticalScrollBar()->setValue(scroll); else m_views->scrollToItem(m_views->currentItem());
        m_building = false;

        m_include->setChecked(g_library->autoCamera(m_did));
        autoControls();
        g_library->refreshJobs();
        showRows(same);
        states(c);
    }

    /* The rows of the view. With keep, the selection and the place stay on the same recordings. */
    void showRows(bool keep)
    {
        const int view = m_views->currentRow();
        QVector<Row> rows;
        if (view == QueueView) rows = queueRows();
        else if (view == AllView) rows = clipRows(0, m_clips.size() - 1);
        else if (view >= FirstDay && view - FirstDay < m_days.size()) rows = clipRows(m_days[view - FirstDay].first, m_days[view - FirstDay].last);
        m_model->dates = view < FirstDay;
        m_table->setColumnHidden(Clips::Camera, view != QueueView);
        m_fromDay->setVisible(view == AllView);             /* a day in the list has its date already */
        m_toDay->setVisible(view == AllView);
        rangeLabel();
        if (keep && std::equal(rows.cbegin(), rows.cend(), m_model->rows().cbegin(), m_model->rows().cend())) return;    /* the == of QVector does not compile with versions after Visual Studio 2022 */

        QSet<QPair<QByteArray, DWORD>> selected;
        const Row *top = nullptr;
        Row first = {}, current = {};
        if (keep) {
            if (m_table->currentIndex().isValid()) current = m_model->rows()[m_table->currentIndex().row()];
            for (const Row &r : selection()) selected.insert(qMakePair(r.did, r.clip.start));
            const QModelIndex i = m_table->indexAt(QPoint(1, 1));
            if (i.isValid() && i.row() > 0) { first = m_model->rows()[i.row()]; top = &first; }
        }
        m_model->setRows(rows);
        if (!selected.isEmpty()) select([&](const Row &r) { return selected.contains(qMakePair(r.did, r.clip.start)); });
        /* the place that the arrow keys and Shift start from */
        const int c = current.clip.start ? rows.indexOf(current) : -1;
        if (c >= 0) m_table->selectionModel()->setCurrentIndex(m_model->index(c, 0), QItemSelectionModel::NoUpdate);
        const int i = top ? rows.indexOf(*top) : -1;
        if (i >= 0) m_table->scrollTo(m_model->index(i, Clips::Recording), QAbstractItemView::PositionAtTop);
        else m_table->scrollToTop();
    }

    QVector<Row> clipRows(int first, int last) const
    {
        QVector<Row> rows;
        rows.reserve(last - first + 1);
        for (int i = last; i >= first; i--) rows << Row{ m_did, m_clips[i] };
        return rows;
    }

    /* What is coming in, what waits in the order of its turn, then what is over, the latest first. */
    QVector<Row> queueRows() const
    {
        QVector<dl_job> jobs;
        for (const dl_job &j : g_library->jobs()) if (g_library->inBatch(j) && j.state != DL_CANCELLED) jobs << j;
        const auto group = [](const dl_job &j) { return j.state == DL_ACTIVE ? 0 : j.state == DL_QUEUED ? j.first ? 1 : 2 : j.state == DL_FAILED ? 3 : 4; };
        std::sort(jobs.begin(), jobs.end(), [&](const dl_job &a, const dl_job &b) {
            const int x = group(a), y = group(b);
            return x != y ? x < y : x > 2 ? a.id > b.id : a.id < b.id;
        });
        QVector<Row> rows;
        rows.reserve(jobs.size());
        for (const dl_job &j : jobs) rows << Row{ j.did, j.clip };
        return rows;
    }

    /* ---- selection ---- */

    QVector<Row> selection() const
    {
        const QVector<Row> &rows = m_model->rows();
        QVector<bool> on(rows.size());
        for (const QItemSelectionRange &r : m_table->selectionModel()->selection())
            for (int i = r.top(); i <= r.bottom() && i < on.size(); i++) on[i] = true;
        QVector<Row> v;
        for (int i = 0; i < rows.size(); i++) if (on[i]) v << rows[i];
        return v;
    }

    void select(const std::function<bool(const Row &)> &wanted)
    {
        const QVector<Row> &rows = m_model->rows();
        QItemSelection s;
        for (int i = 0; i < rows.size(); i++) {
            if (!wanted(rows[i])) continue;
            const int from = i;
            while (i + 1 < rows.size() && wanted(rows[i + 1])) i++;
            s.append(QItemSelectionRange(m_model->index(from, 0), m_model->index(i, Clips::Columns - 1)));
        }
        m_table->selectionModel()->select(s, QItemSelectionModel::ClearAndSelect);
    }

    void rangeLabel() { m_rangeLabel->setText(m_views->currentRow() == AllView ? T("Date and time range") : T("Time range")); }

    /* The first selected row at the top of the list, and the place that the arrow keys and Shift start from. */
    void showSelection()
    {
        int first = -1;
        for (const QItemSelectionRange &r : m_table->selectionModel()->selection()) if (first < 0 || r.top() < first) first = r.top();
        if (first < 0) return;
        m_table->selectionModel()->setCurrentIndex(m_model->index(first, 0), QItemSelectionModel::NoUpdate);
        m_table->scrollTo(m_model->index(first, Clips::Recording), QAbstractItemView::PositionAtTop);
    }

    /* The files that a joined video is made of at once, in a place that the user chooses: when all of the selection is here. */
    QVector<dl_clip> toExport(const QVector<Row> &rows) const
    {
        QVector<dl_clip> v;
        if (m_views->currentRow() == QueueView || g_library->joinChoice(false).period == JoinNone) return v;
        for (const Row &r : rows) {
            if (damaged(r)) continue;
            if (coming(r) || !have(r) || (g_library->inJoin(ClipKey(r.did, r.clip.start)))) return QVector<dl_clip>();
            v << r.clip;                                    /* one that is only in a joined video is taken out of that */
        }
        return v;
    }

    void updateButtons()
    {
        const bool queue = m_views->currentRow() == QueueView, joins = !queue && g_library->joinChoice(false).period != JoinNone;
        int n = 0, waiting = 0, there = 0;                  /* n: what would really be downloaded */
        QVector<dl_clip> clips;
        for (const Row &r : selection()) {
            const bool joined = r.did == m_did && m_inVideo.contains(r.clip.start);
            const bool waits = joins && g_library->inJoin(ClipKey(r.did, r.clip.start));
            if (joins && !unlisted(r)) clips << r.clip;     /* without the length of a clip, what comes of it cannot be told */
            if (coming(r)) waiting++;
            else if (queue ? over(r) : have(r)) there += !joined;
            else if (!queue && !waits) n++;
        }
        JoinPlan plan = {};
        bool known = true;
        const QVector<dl_clip> files = toExport(selection());
        if (!files.isEmpty()) plan = Library::exportPlan(files, g_library->joinChoice(false), &known);
        else if (!clips.isEmpty()) {
            const QVector<dl_camera> cams = cameras();
            if (const dl_camera *c = current(cams)) plan = g_library->planned(*c, clips, g_library->joinChoice(false));
        }
        const bool only_join = !n && plan.videos;
        m_plan->setVisible(joins);
        m_plan->setText(planText(plan, known, g_library->joinChoice(false).period));
        m_cancelSome->setEnabled(waiting);
        m_delete->setEnabled(there);
        m_download->setText(only_join ? T("Join (%1)").arg(plan.clips) : n ? T("Download (%1)").arg(n) : T("Download"));
        m_download->setEnabled(n || only_join);
        m_join->setEnabled(!queue);
        for (QWidget *w : { static_cast<QWidget *>(m_all), static_cast<QWidget *>(m_new), static_cast<QWidget *>(m_fromDay), static_cast<QWidget *>(m_toDay), static_cast<QWidget *>(m_from), static_cast<QWidget *>(m_to), static_cast<QWidget *>(m_range) }) w->setEnabled(!queue && !m_model->rows().isEmpty());
        m_none->setEnabled(m_table->selectionModel()->hasSelection());
    }

    /* Never empty: the line keeps its height, so the table does not move under the mouse. */
    static QString planText(const JoinPlan &p, bool known, JoinPeriod period)
    {
        const qint64 minutes = qMax(qint64(1), (p.seconds + 30) / 60);
        QStringList s;
        if (!known && period == JoinLength) return T("The recordings will make videos of about 60 minutes");
        if (!known && p.videos) s << (p.videos == 1 ? T("%1 recordings will make one video").arg(p.clips) : T("%1 recordings will make %2 videos").arg(p.clips).arg(p.videos));
        else if (p.videos == 1) s << T("%1 recordings will make one video of %2 min").arg(p.clips).arg(minutes);
        else if (p.videos) s << T("%1 recordings will make %2 videos, the longest %3 min").arg(p.clips).arg(p.videos).arg(minutes);
        if (p.alone) s << T("Kept as separate clips: %1").arg(p.alone);
        return s.isEmpty() ? QString(" ") : s.join("  -  ");
    }

    void download() { download(selection(), g_library->joinChoice(false)); }
    void download(QVector<Row> rows, const JoinChoice &how = JoinChoice{ JoinNone, 0 })
    {
        const QVector<dl_camera> cams = cameras();
        const dl_camera *c = current(cams);
        if (!c || m_views->currentRow() == QueueView) return;
        m_notDeleted = false;
        g_library->forgetImport();
        g_library->forgetExport();
        const QVector<dl_clip> files = how.period == JoinNone ? QVector<dl_clip>() : toExport(rows);
        if (!files.isEmpty()) { exportJoined(*c, files, how); return; }
        if (!g_library->folderThere()) { refresh(); return; }          /* the choice stays for the next try */
        g_library->refreshJobs();
        int added = 0;
        if (how.period == JoinNone) {
            QSet<ClipKey> wanted;
            for (const Row &r : rows) wanted.insert(ClipKey(r.did, r.clip.start));
            g_library->keepAlone(wanted);
            std::reverse(rows.begin(), rows.end());         /* the oldest first: the camera deletes them first */
            for (const Row &r : rows) if (!have(r)) added += g_library->add(*c, r.clip);
        } else {
            QVector<dl_clip> clips;
            for (const Row &r : rows) if (!unlisted(r)) clips << r.clip;
            added = g_library->join(*c, clips, how);
        }
        m_table->clearSelection();
        g_library->storeQueue();
        if (added) want(QSet<QByteArray>() << m_did);
        refresh();
    }

    void exportJoined(const dl_camera &c, const QVector<dl_clip> &clips, const JoinChoice &how)
    {
        const QSet<DWORD> again = g_library->outside(c, clips);     /* these come from the camera once more */
        if (!again.isEmpty()) {
            QSet<DWORD> gone = again;
            const QVector<dl_clip> card = g_library->clips(c.did);
            for (const dl_clip &k : card) gone.remove(k.start);
            if (!gone.isEmpty()) {
                QMessageBox m(QMessageBox::Warning, T("Save as"), (card.isEmpty() ? T("%1 of the recordings are only in a joined video that does not say where they are in it, so they have to be downloaded again. Connect the camera first.")
                                                                                 : T("%1 of the recordings are only in a joined video that does not say where they are in it, and they are not on the camera's SD card any more. Leave them out of the selection.")).arg(gone.size()), QMessageBox::NoButton, this);
                m.setObjectName("ask_outside");
                m.addButton(T("Close"), QMessageBox::RejectRole);
                m.exec();
                return;
            }
            if (!g_library->folderThere()) { refresh(); return; }
        }
        const SameFolder same;
        bool known;
        const JoinPlan plan = Library::exportPlan(clips, how, &known);
        const auto range = std::minmax_element(clips.cbegin(), clips.cend(), [](const dl_clip &a, const dl_clip &b) { return a.start < b.start; });
        const QString folder = g_library->exportFolder(c, *range.first);
        if (plan.videos == 1 && (known || how.period != JoinLength)) {
            QVector<dl_clip> v = clips;                         /* the ones of that video, for its name: another can stay alone */
            bool k;
            std::sort(v.begin(), v.end(), [](const dl_clip &a, const dl_clip &b) { return a.start < b.start; });
            while (Library::exportPlan(v.mid(1), how, &k).clips == plan.clips) v.removeFirst();
            while (Library::exportPlan(v.mid(0, v.size() - 1), how, &k).clips == plan.clips) v.removeLast();
            QFileDialog d(this, T("Save as"), folder, T("Videos") + " (*.mp4)");
            d.setAcceptMode(QFileDialog::AcceptSave);
            d.setDefaultSuffix("mp4");
            d.selectFile(Library::freeName(folder, Library::exportName(c, v.first(), v.last())));
            while (d.exec() == QDialog::Accepted) {
                if (g_library->exportJoined(c, clips, how, d.selectedFiles().value(0), false)) { m_table->clearSelection(); break; }
                QMessageBox m(QMessageBox::Warning, T("Save as"), T("The recordings are read from that file. Choose another name."), QMessageBox::NoButton, this);
                m.setObjectName("ask_other");
                m.addButton(T("Close"), QMessageBox::RejectRole);
                m.exec();
            }
        } else {
            const QString d = QFileDialog::getExistingDirectory(this, T("Folder for the joined videos"), folder);
            if (!d.isEmpty() && g_library->exportJoined(c, clips, how, d, true)) m_table->clearSelection();
        }
        if (g_library->joinState().fetching) want(QSet<QByteArray>() << QByteArray(c.did));
        refresh();
    }

    /* The recording that is shown is here already, in the temporary folder. */
    void keep(const dl_camera &c, const dl_clip &clip)
    {
        if (g_library->folderThere()) {
            g_library->refreshJobs();
            g_library->keepAlone({ ClipKey(c.did, clip.start) });
            if (g_library->add(c, clip)) want(QSet<QByteArray>() << QByteArray(c.did));   /* it could not be copied */
            g_library->storeQueue();
        }
        refresh();
    }

    /* What failed because it is damaged on the card, or was to be saved all the same and did not come. */
    bool canKeep(const Row &r) const
    {
        const dl_job j = g_library->jobs().value(ClipKey(r.did, r.clip.start), dl_job());
        return j.id && j.state == DL_FAILED && (j.error == DL_E_DAMAGED || j.keep) && !have(r);
    }

    void keepDamaged(const QVector<Row> &rows)
    {
        QSet<QByteArray> dids;
        if (g_library->folderThere()) {
            g_library->refreshJobs();
            const QVector<dl_camera> cams = cameras();
            for (const Row &r : rows) for (const dl_camera &c : cams) if (r.did == c.did && canKeep(r) && g_library->addDamaged(c, r.clip)) dids.insert(r.did);
            g_library->storeQueue();
            want(dids);
        }
        refresh();
    }

    using QDialog::show;
    void show(const QString &path, bool in_folder = false)
    {
        if (in_folder ? show_in_folder(path) : open_file(path)) return;
        QMessageBox m(QMessageBox::Warning, in_folder ? T("Show in folder") : T("Open"), T("Windows Explorer did not open it. It is here: %1").arg(QDir::toNativeSeparators(path)), QMessageBox::NoButton, this);
        m.setObjectName("not_opened");
        m.setTextFormat(Qt::PlainText);
        m.addButton(T("Close"), QMessageBox::RejectRole);
        m.exec();
    }

    /* Of the recording alone, or else the joined video that has it; empty if neither is there. */
    static QString fileOf(const dl_camera &c, const dl_clip &clip)
    {
        for (const QString &f : { g_library->path(c, clip), g_library->joinedFile(c, clip.start) }) if (!f.isEmpty() && QFile::exists(f)) return f;
        return QString();
    }

    void activate(const Row r)                              /* a copy: the rows can be replaced meanwhile */
    {
        for (const dl_camera &c : cameras()) {
            if (r.did != c.did) continue;
            const QString file = fileOf(c, r.clip);
            if (!file.isEmpty()) { m_preview->pause(); show(file); }
            else if (have(r)) { g_library->lookAgain(); rebuild(); }    /* moved or deleted since */
            else if (!coming(r)) download(QVector<Row>() << r);
            return;
        }
    }

    void retry()
    {
        if (g_library->folderThere()) want(g_library->retryFailed());
        refresh();
    }

    /* Something is to come from these cameras now. */
    void want(const QSet<QByteArray> &dids)
    {
        for (const dl_camera &c : cameras()) {
            if (!dids.contains(c.did)) continue;
            if (c.connected) g_connector->needed(c.did);
            else g_connector->open(c.did, QDateTime::currentDateTime());
        }
    }

    void cancelSelected()
    {
        QSet<ClipKey> clips;
        for (const Row &r : selection()) if (coming(r)) clips.insert(ClipKey(r.did, r.clip.start));
        g_library->cancel(clips);
        refresh();
    }

    /* The files on this computer. Nothing is deleted from the camera. */
    void closePreview()
    {
        m_preview->say(QString());
        m_previewText.clear();
        m_play = false;
    }

    void remove()
    {
        QStringList files;
        QSet<ClipKey> clips;
        int uncertain = 0;
        const QVector<dl_camera> cams = cameras();
        for (const Row &r : selection()) {
            if (coming(r)) continue;
            for (const dl_camera &c : cams) {
                if (r.did != c.did || !(have(r) || over(r))) continue;
                const QString file = g_library->path(c, r.clip);
                if (QFile::exists(file)) { files << file; clips.insert(ClipKey(r.did, r.clip.start)); uncertain += unlisted(r); }
            }
        }
        if (!files.isEmpty()) {
            const QString text = uncertain ? T("Move %1 downloaded recordings to the Recycle Bin? %2 of them are not in the list of the camera: they may not be on its SD card any more.").arg(files.size()).arg(uncertain)
                                           : T("Move %1 downloaded recordings to the Recycle Bin? They stay on the SD card.").arg(files.size());
            QMessageBox ask(QMessageBox::Question, T("Delete"), text, QMessageBox::NoButton, this);
            ask.setObjectName("ask_delete");
            QPushButton *yes = ask.addButton(T("Delete"), QMessageBox::AcceptRole);
            ask.setDefaultButton(ask.addButton(T("Cancel"), QMessageBox::RejectRole));
            ask.exec();
            if (ask.clickedButton() != yes) return;
            closePreview();                                     /* it keeps its file open */
            g_library->dropFromJoins(clips);
            m_deleting = true;                                  /* Windows may ask something; do not open the file meanwhile */
            m_notDeleted = !recycle_files(files, this);
            m_deleting = false;
            g_library->leaveOut(clips);
            g_library->dropFromJoins(clips);
        }
        g_library->lookAgain();
        rebuild();
        showPreview();
    }

    void clipMenu(const QPoint &where)
    {
        QMenu menu(this);
        menu.setObjectName("clip_menu");
        const auto entry = [&](QPushButton *b) { QAction *a = menu.addAction(b->text(), b, [b] { b->click(); }); a->setEnabled(b->isEnabled()); };
        const QVector<Row> rows = selection();
        if (rows.size() == 1 && (have(rows[0]) || over(rows[0]))) { const Row r = rows[0]; menu.addAction(T("Open"), this, [this, r] { activate(r); }); }
        QString file;
        if (rows.size() == 1) for (const dl_camera &c : cameras()) if (rows[0].did == c.did) file = fileOf(c, rows[0].clip);
        menu.addAction(T("Show in folder"), this, [this, file] { show(file, true); })->setEnabled(!file.isEmpty());
        if (std::any_of(rows.cbegin(), rows.cend(), [this](const Row &r) { return canKeep(r); })) menu.addAction(T("Save anyway"), this, [this, rows] { keepDamaged(rows); });
        entry(m_download);
        entry(m_cancelSome);
        entry(m_delete);
        menu.exec(where);
    }

    void cameraMenu(const QByteArray &did, const QPoint &where)
    {
        QMenu menu(this);
        menu.setObjectName("camera_menu");
        bool any = false;
        for (const dl_job &j : g_library->jobs()) any |= did == j.did && (j.state == DL_QUEUED || j.state == DL_ACTIVE);
        menu.addAction(T("Cancel the downloads of this camera"), this, [this, did] { g_library->cancelCamera(did); refresh(); })->setEnabled(any);
        menu.exec(where);
    }

    /* The recording that is selected alone: its video, or how to get it. */
    void showPreview()
    {
        if (m_deleting) return;
        const QVector<Row> rows = selection();
        QString text, file, button;
        std::function<void()> action;
        if (rows.size() == 1) for (const dl_camera &c : cameras()) {
            const Row r = rows[0];
            if (r.did != c.did) continue;
            const dl_job &j = g_library->previewJob();
            const bool this_one = j.id && r.did == j.did && r.clip.start == j.clip.start;
            file = m_previewRow == r && !m_preview->file().isEmpty() ? m_preview->file() : g_library->previewFile(c, r.clip);
            if (!file.isEmpty()) {
                m_preview->open(file, this_one && m_play);
                m_play = m_play && !this_one;
                const bool here = g_library->saved(c).contains(r.clip.start);
                if (here || coming(r)) m_preview->offer(nullptr, here); else m_preview->offer([this, c, r] { keep(c, r.clip); }, false);
            } else if (this_one && (j.state == DL_QUEUED || j.state == DL_ACTIVE)) {
                text = j.state == DL_ACTIVE ? T("Loading the preview: %1").arg(progress(j)) : c.stuck ? noAnswer(c) : c.connected ? T("Waiting: the camera sends one recording at a time.") : T("Connecting...");
                button = T("Cancel");
                action = [this] { m_play = false; g_library->cancelPreview(); refresh(); };
            } else if (r.did == m_did && m_inVideo.contains(r.clip.start)) text = T("Part of a joined video. A double click opens it.");
            else {
                text = this_one && j.state == DL_FAILED ? failure(j) : T("Not downloaded yet. The preview loads it to a temporary file.");
                button = T("Preview");
                action = [this, c, r] {
                    m_play = true;
                    g_library->preview(c, r.clip);
                    want(QSet<QByteArray>() << r.did);
                    refresh();
                };
            }
            m_previewRow = r;
        }
        if (!file.isEmpty() || (text == m_previewText && m_preview->file().isEmpty() && m_previewRow == m_saidRow)) { if (!file.isEmpty()) m_previewText.clear(); return; }
        m_previewText = text;
        m_saidRow = m_previewRow;
        m_preview->say(text, action, button);
    }

    /* ---- states ---- */

    void here(const dl_camera &c)
    {
        m_saved = g_library->saved(c);
        m_inVideo = g_library->joined(c);
        m_damaged = g_library->damaged(c);
    }
    bool damaged(const Row &r) const { return r.did == m_did && m_damaged.contains(r.clip.start); }
    bool unlisted(const Row &r) const { return r.did == m_did && m_unlisted.contains(r.clip.start); }
    bool have(const Row &r) const { return r.did == m_did && m_saved.contains(r.clip.start); }
    bool coming(const Row &r) const
    {
        const QHash<ClipKey, dl_job>::const_iterator j = g_library->jobs().constFind(ClipKey(r.did, r.clip.start));
        return j != g_library->jobs().constEnd() && (j->state == DL_QUEUED || j->state == DL_ACTIVE);
    }

    bool over(const Row &r) const                           /* downloaded since the app was started */
    {
        const dl_job j = g_library->jobs().value(ClipKey(r.did, r.clip.start), dl_job());
        return j.id && (j.state == DL_DONE || j.state == DL_SKIPPED);
    }

    /* What the main window shows of a camera. Its recordings can only be asked for a moment after its video is there. */
    static int shownState(const QByteArray &did) { const QWidget *cell = cell_find(did); return cell ? cell_state(cell) : 0; }
    static bool onItsWay(int state) { return state == CellAuthing || state == CellConnecting || state == CellWaiting; }

    static QString notOpened(Connector::Reason r)
    {
        switch (r) {
        case Connector::Offline:  return T("The camera is offline");
        case Connector::Asleep:   return T("The camera is asleep. Wake it up in the main window.");
        case Connector::NeedsPin: return T("The camera needs its PIN code. Play it in the main window.");
        default:                  return T("The camera did not connect. Try to play it in the main window.");
        }
    }

    /* In the language of the window, unlike the texts of Windows. */
    static QString reason(int error)
    {
        switch (error) {
        case ERROR_ACCESS_DENIED:       return T("access denied");
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:      return T("the file is in use");
        case ERROR_WRITE_PROTECT:       return T("the drive is write-protected");
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_DRIVE:
        case ERROR_NOT_READY:
        case ERROR_DEVICE_NOT_CONNECTED: return T("the file or folder was not found");
        case ERROR_BAD_NETPATH:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_NETNAME_DELETED:
        case ERROR_BAD_NET_NAME:
        case ERROR_NETWORK_UNREACHABLE: return T("the network connection was lost");
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL:
        case ERROR_DISK_QUOTA_EXCEEDED: return T("the disk is full");
        case ERROR_FILE_CORRUPT:        return T("the file is damaged");
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:         return T("not enough memory");
        default:                        return T("Windows error %1").arg(error);
        }
    }

    static QString failure(const dl_job &j)
    {
        switch (j.error) {
        case DL_E_NO_REPLY:   return T("Failed: the camera did not answer");
        case DL_E_REFUSED:    return T("Failed: the camera did not send a video");
        case DL_E_INCOMPLETE: return T("Failed: the transfer was interrupted");
        case DL_E_DAMAGED:    return T("Failed: the recording is damaged on the card");
        case DL_E_TOO_LARGE:  return T("Failed: the recording is too large");
        case DL_E_TOO_SLOW:   return T("Failed: the transfer took too long");
        default:              return T("Failed: the file could not be written (%1)").arg(reason(int(j.os_error)));
        }
    }

    static QString failedLine(const dl_job &last, const QString &camera, int n = 1) { return QString("%1, %2 - %3").arg(camera, at(last.clip.start).toString("yyyy-MM-dd HH:mm:ss"), failure(last)) + (n > 1 ? "  -  " + T("%1 failed").arg(n) : QString()); }
    static QString badFolder(const QString &folder) { return T("The folder cannot be used: %1").arg(QDir::toNativeSeparators(folder)); }
    static QString noAnswer(const dl_camera &c) { return T("The camera did not answer. It is connected again, but at most every 30 minutes: %1").arg(Library::cameraName(c)); }
    static QString paused(int why) { return why == 2 ? T("The folder cannot be reached. The downloads go on by themselves once it is back.") : T("The disk is full. The downloads go on by themselves once there is space."); }
    static QString notJoined(int error) { return T("A joined video could not be written and is tried again: %1").arg(reason(error)); }
    static QString notWritten(int error) { return T("A joined video could not be written: %1").arg(reason(error)); }
    static QString notCome(int recordings) { return T("A joined video was not written, because recordings did not come from the camera: %1").arg(recordings); }

    /* Failures from the time when the window was closed can belong to an earlier batch, which the window does not count any more. */
    QString missed()
    {
        const Trouble t = g_library->trouble(QSet<QByteArray>(), QDateTime::currentDateTime());
        for (const dl_job &j : t.failed) if (!g_library->inBatch(j)) m_missed.insert(j.id);
        m_inFront = inFront(this);                              /* else again as soon as it is */
        if (m_inFront) g_library->seen();
        int n = 0;
        dl_job last = {};
        for (const dl_job &j : g_library->jobs()) if (m_missed.contains(j.id) && j.state == DL_FAILED) { n++; if (j.id > last.id) last = j; }
        return n ? failedLine(last, m_names.value(last.did, QString::fromUtf8(last.did)), n) : QString();
    }

    static QString progress(const dl_job &j) { return j.size ? QString("%1%").arg(quint64(j.received) * 100 / j.size) : T("Downloading"); }

    QString clipStatus(const Row &r, QColor *color) const
    {
        const dl_job j = g_library->jobs().value(ClipKey(r.did, r.clip.start), dl_job());
        if (j.id) switch (j.state) {
        case DL_QUEUED: *color = GREY; return T("Waiting");
        case DL_ACTIVE: *color = GREEN; return progress(j);
        case DL_FAILED: *color = RED; return failure(j);
        case DL_DONE:
        case DL_SKIPPED:                                    /* the file may be gone, or in another folder */
            if (r.did == m_did && m_views->currentRow() != QueueView) break;
            if (j.error == DL_E_DAMAGED) { *color = RED; return T("Saved, but damaged"); }
            *color = GREEN;
            return T("Downloaded");
        default: break;
        }
        if (!have(r)) return QString();
        if (damaged(r)) { *color = RED; return T("Saved, but damaged"); }
        *color = GREEN;
        return m_inVideo.contains(r.clip.start) ? T("In a joined video") : T("Downloaded");
    }

    void states(const dl_camera *c)
    {
        g_library->refreshJobs();
        if (c) here(*c);
        unsigned waiting = 0, active = 0, over = 0, failed = 0;
        double part = 0;
        dl_job last = {};                                   /* the latest failure */
        QVector<dl_job> now;
        QHash<QByteArray, int> left;                        /* clips to come, of each camera */
        for (const dl_job &j : g_library->jobs()) {
            if (!g_library->inBatch(j)) continue;
            if (j.state == DL_QUEUED) { waiting++; left[j.did]++; }
            else if (j.state == DL_ACTIVE) { active++; left[j.did]++; now << j; if (j.size) part += double(j.received) / j.size; }
            else if (j.state != DL_CANCELLED) { over++; if (j.state == DL_FAILED) { failed++; if (j.id > last.id) last = j; } }
        }
        const unsigned total = waiting + active + over;
        m_progress->setRange(0, 1000);
        m_progress->setValue(total ? int((over - failed + part) * 1000 / total) : 0);
        const QString s = total ? T("%1 of %2 done").arg(over - failed).arg(total) : T("No downloads");
        m_progress->setFormat(failed ? s + "  -  " + T("%1 failed").arg(failed) : s);
        m_retry->setVisible(failed);
        const Library::JoinState join = g_library->joinState();
        m_cancel->setEnabled(waiting + active + unsigned(g_library->waitingForCamera()) + unsigned(join.waiting) + unsigned(join.exports) || join.percent >= 0 || g_library->importState().running);

        /* One line for each camera: what is coming in, or why nothing is. */
        QStringList lines;
        const bool past = m_past.contains(m_did);
        if (past) lines << T("This camera is no longer shown in the app. The list has what was downloaded from it before.");
        std::sort(now.begin(), now.end(), [this](const dl_job &a, const dl_job &b) { return m_names.value(a.did) < m_names.value(b.did); });
        for (const dl_job &j : now) {
            QString l = T("Now: %1").arg(QString("%1, %2").arg(m_names.value(j.did), at(j.clip.start).toString("yyyy-MM-dd HH:mm:ss")));
            if (j.size) l += QString("  -  %1  (%2 / %3 MB)").arg(progress(j), megabytes(j.received), megabytes(j.size));
            lines << l;
        }
        if (!dl_paused()) for (const dl_camera &k : cameras())
            if (!left.contains(k.did)) continue;
            else if (!k.connected) lines << T("Waiting for the connection: %1").arg(Library::cameraName(k));
            else if (k.stuck) lines << noAnswer(k);
        if (join.percent >= 0) lines << T("Joining: %1").arg(QString("%1, %2 - %3  -  %4%").arg(m_names.value(join.did), at(join.first).toString("yyyy-MM-dd HH:mm"), at(join.last).toString(at(join.first).date() == at(join.last).date() ? "HH:mm" : "yyyy-MM-dd HH:mm")).arg(join.percent));
        if (join.waiting) lines << T("Videos to be joined once their clips are here: %1").arg(join.waiting);
        const Library::ExportState &written = g_library->exportState();
        m_exportSeen = isVisible() && !join.exports;
        if (join.fetching) lines << T("Downloaded again for a joined video, and removed afterwards: %1").arg(join.fetching);
        if (join.exports > 1) lines << T("Videos that are still to be written: %1").arg(join.exports - 1);
        if ((written.videos || written.alone) && !join.exports) lines << T("Joined videos written: %1").arg(written.videos) + (written.alone ? "  -  " + T("Kept as separate clips: %1").arg(written.alone) : QString());
        const Library::ImportState &import = g_library->importState();
        if (import.running) lines << T("Importing from the card: %1").arg(QString("%1, %2 / %3  -  %4%").arg(m_names.value(import.did)).arg(import.done).arg(import.total).arg(import.percent));
        m_importSeen = import.total && !import.running;
        if (m_importSeen) lines << T("Imported from the card: %1").arg(QString("%1, %2 / %3").arg(m_names.value(import.did)).arg(import.done).arg(import.total));
        m_import->setEnabled(c && !import.running);
        m_now->setText(lines.join('\n'));
        m_now->setVisible(!lines.isEmpty());

        const QString before = missed();                        /* first: it looks at the folder again */
        QString error;
        if (m_notDeleted) error = T("Some files were not deleted.");
        else if (!g_library->badFolder().isEmpty()) error = badFolder(g_library->badFolder());
        else if (dl_paused() && waiting) error = paused(dl_paused());
        else if (failed) error = failedLine(last, m_names.value(last.did, QString::fromUtf8(last.did)));
        if (!before.isEmpty()) error += (error.isEmpty() ? "" : "\n") + before;
        if (join.error) error += (error.isEmpty() ? "" : "\n") + notJoined(join.error);
        if (written.error) error += (error.isEmpty() ? "" : "\n") + notWritten(written.error);
        if (written.missing) error += (error.isEmpty() ? "" : "\n") + notCome(written.missing);
        QString why;
        const QString failed_ones = import.failed ? T("Recordings on the card that are damaged or could not be copied: %1").arg(import.failed) : QString();
        if (import.error == ERROR_NOT_ENOUGH_MEMORY && import.failed) why = failed_ones + " (" + reason(import.error) + ')';       /* the others were copied */
        else if (import.error) why = import.error < 0 ? T("The card cannot be read any more. The next import goes on from there.") : T("The import has stopped: %1").arg(reason(import.error));
        else why = failed_ones;
        if (!why.isEmpty()) error += (error.isEmpty() ? "" : "\n") + why;
        const Connector::State state = c && !c->connected ? g_connector->state(m_did) : Connector::Idle;
        const int shown = shownState(m_did);
        if (state == Connector::Failed && shown != CellPlaying) error += (error.isEmpty() ? "" : "\n") + Library::cameraName(*c) + ": " + notOpened(g_connector->reason(m_did));
        m_connect->setVisible(c && !c->connected && !past && shown != CellPlaying);     /* there is nothing to connect while its video is there */
        m_remove->setVisible(past);
        m_connect->setEnabled(state != Connector::Opening && !onItsWay(shown));
        const QDateTime next = c && !c->connected && !past && shown != CellPlaying ? g_connector->nextCheck(m_did, QDateTime::currentDateTime()) : QDateTime();
        m_nextCheck->setText(next.isValid() ? T("Next check: %1").arg(next.toString("HH:mm")) : QString());
        m_nextCheck->setVisible(next.isValid());
        m_checkNow->setVisible(next.isValid());
        m_checkNow->setEnabled(next.isValid() && state != Connector::Opening && !onItsWay(shown));
        m_error->setText(error);
        m_error->setVisible(!error.isEmpty());
        const QVector<dl_camera> cams = cameras();
        for (int i = 0; i < m_camera->count(); i++) {
            const QByteArray did = m_camera->item(i)->data(Qt::UserRole).toByteArray();
            for (const dl_camera &k : cams) {
                if (did != k.did) continue;
                QString s = m_past.contains(did) ? T("No longer in the app") : k.connected ? T("%1 recordings").arg(did == m_did ? m_clips.size() : g_library->recordingCount(k)) : shownState(did) == CellPlaying ? T("Waiting for the list") : g_connector->state(did) == Connector::Opening || onItsWay(shownState(did)) ? T("Connecting...") : T("Not connected");
                if (left.contains(did)) s += ", " + T("%1 left").arg(left[did]);
                m_camera->item(i)->setText(Library::cameraName(k) + '\n' + s);
                m_camera->item(i)->setToolTip("<p style='white-space:pre'>" + m_camera->item(i)->text().toHtmlEscaped() + "</p>");     /* a name is never taken for HTML */
            }
        }
        m_cameraLabel->setText(cams.isEmpty() ? T("No camera yet") : T("Camera"));
        m_camera->setVisible(!cams.isEmpty());

        int saved = 0;
        for (int i = 0; i < m_days.size(); i++) {
            int n = 0;
            for (int k = m_days[i].first; k <= m_days[i].last; k++) if (m_saved.contains(m_clips[k].start)) n++;
            saved += n;
            m_views->item(FirstDay + i)->setText(text_locale().toString(m_days[i].date, QLocale::LongFormat) + '\n' + count(n, m_days[i].last - m_days[i].first + 1));
        }
        m_views->item(QueueView)->setText(T("Downloads") + '\n' + s);
        m_views->item(AllView)->setText(T("All recordings") + '\n' + count(saved, m_clips.size()));
        if (m_views->currentRow() == QueueView) showRows(true);
        m_table->viewport()->update();
        updateButtons();
        showPreview();
    }

    static QString count(int n, int of) { return T("%1 of %2 downloaded").arg(n).arg(of); }

    QLabel *m_cameraLabel, *m_selectHint, *m_folderLabel, *m_autoLabel, *m_hint, *m_now, *m_error, *m_joinLabel, *m_autoJoinLabel, *m_plan, *m_rangeLabel, *m_nextCheck;
    QLineEdit *m_folder;
    QComboBox *m_mode, *m_join, *m_autoJoin, *m_folders;
    QListWidget *m_camera, *m_views;
    QTreeView *m_table;
    Clips *m_model;
    Preview *m_preview;
    QPushButton *m_all, *m_new, *m_none, *m_range, *m_download, *m_delete, *m_retry, *m_cancelSome, *m_cancel, *m_change, *m_open, *m_connect, *m_checkNow, *m_remove, *m_import;
    QProgressBar *m_progress;
    QTimeEdit *m_time, *m_from, *m_to;
    QDateEdit *m_fromDay, *m_toDay;
    QCheckBox *m_older, *m_include, *m_autoOpen, *m_awake;
    QString m_previewText;
    QSet<unsigned> m_missed;                                /* jobs that failed while the window was closed */
    bool m_deleting = false, m_notDeleted = false, m_play = false;              /* play: as soon as the preview is there */
    Row m_previewRow = {}, m_saidRow = {};                  /* the recording of the preview area, and of its text */
    LONG m_version = -1;
    int m_imported = 0;
    bool m_importSeen = false;                              /* what came of the import has been shown */
    bool m_exportSeen = false;                              /* the same for the joined videos in a chosen place */
    bool m_building = false, m_inFront = false;
    QStringList m_ids;
    QHash<QByteArray, QString> m_names;
    QByteArray m_did;                                       /* the camera that is shown */
    unsigned m_list = 0;                                    /* and which list of it */
    QVector<dl_clip> m_clips;                               /* oldest first */
    QVector<Day> m_days;                                    /* newest first */
    QSet<QByteArray> m_past;                                /* cameras that the app does not show any more */
    QSet<DWORD> m_unlisted;                                 /* clips that are only here */
    QSet<DWORD> m_saved, m_inVideo, m_damaged;              /* alone or in a joined video; the latter; saved although they are damaged */
};

QStringList downloads_trouble(Library *library, const Connector *connector, const QWidget *window) { return Window::trouble(library, connector, window); }

QWidget *downloads_window(Library *library, Connector *connector)
{
    g_library = library;
    g_connector = connector;
    return new Window;
}
