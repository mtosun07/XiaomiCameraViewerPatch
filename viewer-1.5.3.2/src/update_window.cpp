#include "update_window.h"
#include "open_file.h"
#include "owned.h"
#include "style.h"
#include "text.h"
#include "titlebar.h"
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QHideEvent>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QStyle>
#include <QTimer>

#ifndef LOOK_MS
#define LOOK_MS 200
#endif
#ifndef TOAST_MS
#define TOAST_MS 8000
#endif

static const char UPDATE_STYLE[] =
    "QScrollArea,QWidget#page{background:#ffffff;border:0}"
    "QLabel#installed,QLabel#offer_title_0,QLabel#saved_title,QLabel#installed_title{font-weight:bold}"
    "QLabel#saved_title,QLabel#installed_title,QLabel#status[kind=\"good\"]{color:#008770}"
    "QLabel#status[kind=\"quiet\"],QLabel#terms_note[kind=\"quiet\"],QLabel#offer_newer_0,QLabel#offer_newer_1,QLabel#package_size,QLabel#folder_hint,QLabel#last_check,QLabel#privacy_hint,QLabel#not_xiaomi{color:#7f7f7f}"
    "QLabel#status[kind=\"bad\"],QLabel#terms_note[kind=\"bad\"],QLabel#download_error,QLabel#open_error{color:#c62828}"
    "QCheckBox:disabled,QRadioButton:disabled{color:#7f7f7f}"
    "QComboBox:disabled{color:#7f7f7f;background:#f2f2f2}"
    "QPlainTextEdit{background:#ffffff;border:1px solid #cccccc;border-radius:4px}";

static const char FIRST_NOTICE_STYLE[] =
    "QFrame#update_first_notice{background:#ffffff;border:1px solid #00bc9c;border-radius:4px}"
    "QLabel{color:#323232;background:transparent;font-size:12px}"
    "QPushButton{background:#ffffff;color:#323232;border:1px solid #cccccc;border-radius:4px;padding:4px 12px;font-size:12px}"
    "QPushButton:hover{border-color:#00bc9c}"
    "QPushButton#primary{background:#00bc9c;border-color:#00bc9c;color:#ffffff}";

static QString defaultChooseFolder(QWidget *parent, const QString &title)
{
    const Owned<QFileDialog> dlg(new QFileDialog(parent, title));
    dlg->setObjectName("choose_update_folder");
    dlg->setFileMode(QFileDialog::Directory);
    dlg->setOption(QFileDialog::ShowDirsOnly, true);
    dlg->setAcceptMode(QFileDialog::AcceptOpen);
    if (dlg->exec() != QDialog::Accepted || !dlg) return QString();
    const QStringList files = dlg->selectedFiles();
    return files.isEmpty() ? QString() : files.first();
}

static QDateTime defaultNow() { return QDateTime::currentDateTimeUtc(); }

bool (*update_own_downloads)() = Updates::ownDownloads;
QString (*update_choose_folder)(QWidget *, const QString &) = defaultChooseFolder;
bool (*update_show_package)(const QString &) = show_package;
QDateTime (*update_now)() = defaultNow;

static QLocale textLocale()
{
    const QString lang = text_language();
    return lang == "tr" ? QLocale(QLocale::Turkish) : lang == "zh" ? QLocale(QLocale::Chinese) : QLocale(QLocale::English);
}

static QString megabytes(int bytes)
{
    const double mb = qMax(0.1, bytes / 1048576.0);
    return textLocale().toString(mb, 'f', 1) + " MB";
}

static QByteArray embeddedTerms(const QString &language)
{
    return text_resource(language == "tr" ? L"TERMS_TR" : language == "zh" ? L"TERMS_ZH" : L"TERMS_EN");
}

static bool sameEntry(const UpdateEntry &a, const UpdateEntry &b)
{
    return !a.viewer.isEmpty() && a.viewer == b.viewer && a.patch == b.patch;
}

/* Also with the same agreement and the same file: what was accepted is good for nothing else. */
static bool sameOffer(const UpdateEntry &a, const UpdateEntry &b) { return sameEntry(a, b) && a.terms == b.terms && a.sha256 == b.sha256; }

QString update_broken_text(const Updates *updates)
{
    return T("Do not close the app. Its file libmiss.rec is missing or damaged, perhaps because of a virus scanner, and it does not start without that. In this folder, delete libmiss.rec if it is there, and give libmiss.rec.old that name: %1").arg(QDir::toNativeSeparators(QFileInfo(updates->place().module).path()));
}

static bool inFront(const QWidget *w) { return w && w->isVisible() && !w->isMinimized() && w->isActiveWindow(); }

/* Wheel scrolling should not change the combo box by accident. */
class NoWheel : public QObject {
public:
    explicit NoWheel(QObject *parent) : QObject(parent) {}
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Wheel && !static_cast<QWidget *>(o)->hasFocus()) { e->ignore(); return true; }
        return false;
    }
};

/* As high as its page needs, so that the window is only as high as what it shows. */
class PageArea : public QScrollArea {
public:
    int pageWidth = 0;
    QSize sizeHint() const override { return QSize(pageWidth, widget()->layout()->totalHeightForWidth(pageWidth)); }
    QSize minimumSizeHint() const override { return QSize(0, 0); }
};

/* ---- the window about the patch and its updates ---- */

class UpdatesDialog : public QDialog {
public:
    explicit UpdatesDialog(Updates *updates) : QDialog(nullptr, Qt::Window | Qt::WindowCloseButtonHint), m_updates(updates)
    {
        setObjectName("update_window");
        setStyleSheet(QString(WINDOW_STYLE) + UPDATE_STYLE);
        setAttribute(Qt::WA_QuitOnClose, false);
        setMinimumWidth(560);
        resize(600, 200);

        QVBoxLayout *outer = new QVBoxLayout(this);
        outer->setSpacing(8);

        m_installed = makeLabel("installed");
        outer->addWidget(m_installed);

        m_area = new PageArea;
        m_area->setFrameShape(QFrame::NoFrame);
        m_area->setWidgetResizable(true);
        m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        QWidget *page = new QWidget;
        page->setObjectName("page");
        QVBoxLayout *pv = new QVBoxLayout(page);
        pv->setContentsMargins(0, 0, 0, 0);
        pv->setSpacing(8);

        m_status = makeLabel("status");
        m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pv->addWidget(m_status);

        /* Up to two offers: same Viewer version first, newer Viewer version second. */
        m_offersBox = new QWidget;
        m_offersBox->setObjectName("offers");
        QVBoxLayout *ov = new QVBoxLayout(m_offersBox);
        ov->setContentsMargins(0, 0, 0, 0);
        ov->setSpacing(6);
        m_group = new QButtonGroup(this);
        for (int i = 0; i < 2; i++) {
            OfferRow &r = m_rows[i];
            r.box = new QWidget;
            QVBoxLayout *rv = new QVBoxLayout(r.box);
            rv->setContentsMargins(0, 0, 0, 0);
            rv->setSpacing(3);
            if (i == 0) {
                r.singleTitle = makeLabel("offer_title_0");
                rv->addWidget(r.singleTitle);
            }
            r.radio = new QRadioButton;
            r.radio->setObjectName(QString("offer_radio_%1").arg(i));
            m_group->addButton(r.radio, i);
            rv->addWidget(r.radio);
            r.notes = makeLabel(QString("offer_notes_%1").arg(i));
            r.notes->setContentsMargins(20, 0, 0, 0);
            rv->addWidget(r.notes);
            r.newerHint = makeLabel(QString("offer_newer_%1").arg(i));
            r.newerHint->setContentsMargins(20, 0, 0, 0);
            rv->addWidget(r.newerHint);
            ov->addWidget(r.box);
        }
        connect(m_group, static_cast<void (QButtonGroup::*)(int)>(&QButtonGroup::buttonClicked), this, [this](int idx) {
            if (idx < 0 || idx >= m_offers.size()) return;
            if (!sameEntry(m_offers[idx], m_selected)) {
                m_selected = m_offers[idx];
                m_accept->setChecked(false);
                m_openError->hide();
                refresh();
            }
        });
        pv->addWidget(m_offersBox);

        /* Action area: ready (consent + download), loading (progress + cancel), or saved (open + hash + steps). */
        m_readyBox = new QWidget;
        m_readyBox->setObjectName("ready_box");
        QVBoxLayout *rv = new QVBoxLayout(m_readyBox);
        rv->setContentsMargins(0, 4, 0, 0);
        rv->setSpacing(6);

        m_termsNote = makeLabel("terms_note");
        rv->addWidget(m_termsNote);

        QHBoxLayout *acceptRow = new QHBoxLayout;
        acceptRow->setSpacing(6);
        m_accept = new QCheckBox;
        m_accept->setObjectName("accept_box");
        m_acceptLabel = new QLabel;
        m_acceptLabel->setObjectName("accept_label");
        m_acceptLabel->setTextFormat(Qt::RichText);
        m_acceptLabel->setWordWrap(true);
        m_acceptLabel->setOpenExternalLinks(false);
        acceptRow->addWidget(m_accept, 0, Qt::AlignTop);
        acceptRow->addWidget(m_acceptLabel, 1);
        rv->addLayout(acceptRow);

        QHBoxLayout *dlRow = new QHBoxLayout;
        dlRow->setSpacing(10);
        m_download = new QPushButton;
        m_download->setObjectName("primary");
        m_download->setAutoDefault(false);
        m_onlyDownload = new QPushButton;
        m_onlyDownload->setObjectName("only_download");
        m_onlyDownload->setAutoDefault(false);
        m_size = makeLabel("package_size");
        m_size->setWordWrap(false);
        dlRow->addWidget(m_download);
        dlRow->addWidget(m_onlyDownload);
        dlRow->addWidget(m_size);
        dlRow->addStretch();
        rv->addLayout(dlRow);

        m_folderHint = makeLabel("folder_hint");
        rv->addWidget(m_folderHint);
        pv->addWidget(m_readyBox);

        m_downloadError = makeLabel("download_error");
        m_downloadError->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pv->addWidget(m_downloadError);

        m_loadingBox = new QWidget;
        m_loadingBox->setObjectName("loading_box");
        QHBoxLayout *lv = new QHBoxLayout(m_loadingBox);
        lv->setContentsMargins(0, 4, 0, 0);
        lv->setSpacing(8);
        m_progress = new QProgressBar;
        m_progress->setObjectName("progress");
        m_progress->setRange(0, 100);
        m_progress->setTextVisible(true);
        m_cancel = new QPushButton;
        m_cancel->setObjectName("cancel_download");
        m_cancel->setAutoDefault(false);
        lv->addWidget(m_progress, 1);
        lv->addWidget(m_cancel);
        pv->addWidget(m_loadingBox);

        m_savedBox = new QWidget;
        m_savedBox->setObjectName("saved_box");
        QVBoxLayout *sv = new QVBoxLayout(m_savedBox);
        sv->setContentsMargins(0, 4, 0, 0);
        sv->setSpacing(6);
        QHBoxLayout *sh = new QHBoxLayout;
        m_savedTitle = makeLabel("saved_title");
        m_savedTitle->setWordWrap(false);
        m_openFolder = new QPushButton;
        m_openFolder->setObjectName("open_folder");
        m_openFolder->setAutoDefault(false);
        sh->addWidget(m_savedTitle);
        sh->addStretch();
        sh->addWidget(m_openFolder);
        sv->addLayout(sh);
        m_savedPath = makeLabel("saved_path");
        m_savedPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
        sv->addWidget(m_savedPath);
        m_openError = makeLabel("open_error");
        m_openError->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_openError->hide();
        sv->addWidget(m_openError);
        m_savedHash = makeLabel("saved_hash");
        m_savedHash->setTextInteractionFlags(Qt::TextSelectableByMouse);
        sv->addWidget(m_savedHash);
        m_savedStep = makeLabel("saved_step");
        sv->addWidget(m_savedStep);
        pv->addWidget(m_savedBox);

        m_installedBox = new QWidget;
        m_installedBox->setObjectName("installed_box");
        QVBoxLayout *iv = new QVBoxLayout(m_installedBox);
        iv->setContentsMargins(0, 4, 0, 0);
        iv->setSpacing(6);
        m_installedTitle = makeLabel("installed_title");
        iv->addWidget(m_installedTitle);
        m_installedStep = makeLabel("installed_step");
        iv->addWidget(m_installedStep);
        m_installedHelp = makeLabel("installed_help");
        m_installedHelp->setTextInteractionFlags(Qt::TextSelectableByMouse);
        iv->addWidget(m_installedHelp);
        pv->addWidget(m_installedBox);

        pv->addStretch();
        m_area->setWidget(page);
        outer->addWidget(m_area, 1);

        outer->addWidget(makeLine());

        QHBoxLayout *bottom = new QHBoxLayout;
        bottom->setSpacing(8);
        m_oftenLabel = makeLabel("often_label");
        m_oftenLabel->setWordWrap(false);
        m_often = new QComboBox;
        m_often->setObjectName("often");
        m_often->setFocusPolicy(Qt::StrongFocus);
        m_often->installEventFilter(new NoWheel(m_often));
        for (int i = 0; i < 4; i++) m_often->addItem(QString());
        m_checkNow = new QPushButton;
        m_checkNow->setObjectName("check_now");
        m_checkNow->setAutoDefault(false);
        bottom->addWidget(m_oftenLabel);
        bottom->addWidget(m_often);
        bottom->addStretch();
        bottom->addWidget(m_checkNow);
        outer->addLayout(bottom);

        m_lastCheck = makeLabel("last_check");
        outer->addWidget(m_lastCheck);

        m_privacy = makeLabel("privacy_hint");
        outer->addWidget(m_privacy);

        /* Always there, also without a new version. */
        outer->addWidget(makeLine());
        m_about = makeLabel("about_label");
        m_about->setTextFormat(Qt::RichText);
        m_about->setOpenExternalLinks(false);
        outer->addWidget(m_about);
        m_project = makeLabel("project_page");
        m_project->setTextInteractionFlags(Qt::TextSelectableByMouse);
        outer->addWidget(m_project);
        m_notXiaomi = makeLabel("not_xiaomi");
        outer->addWidget(m_notXiaomi);
        connect(m_about, &QLabel::linkActivated, this, [this](const QString &link) { onLink(link); });

        connect(m_accept, &QCheckBox::toggled, this, [this] { updateDownloadEnabled(); });
        connect(m_acceptLabel, &QLabel::linkActivated, this, [this](const QString &link) { onLink(link); });
        connect(m_download, &QPushButton::clicked, this, [this] { const UpdateEntry *e = selectedOffer(); startDownload(e && m_updates->canInstall(*e)); });
        connect(m_onlyDownload, &QPushButton::clicked, this, [this] { startDownload(false); });
        connect(m_cancel, &QPushButton::clicked, this, [this] { m_updates->cancel(); refresh(); });
        connect(m_openFolder, &QPushButton::clicked, this, [this] { openDownloadedFolder(); });
        connect(m_often, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int index) {
            if (index >= Updates::AtStart && index <= Updates::Off) {
                m_updates->setOften(Updates::Often(index));
                refresh();
            }
        });
        connect(m_checkNow, &QPushButton::clicked, this, [this] {
            m_openError->hide();
            m_updates->checkNow(update_now());
            refresh();
        });

        m_poll = new QTimer(this);
        m_poll->setInterval(LOOK_MS);
        connect(m_poll, &QTimer::timeout, this, [this] {
            if (m_updates->version() != m_seenVersion) refresh();
        });
        m_poll->start();

        refresh();
    }

    void done(int r) override
    {
        m_updates->windowClosed();
        QDialog::done(r);
    }

protected:
    void showEvent(QShowEvent *e) override
    {
        QDialog::showEvent(e);
        if (!e->spontaneous()) {
            m_accept->setChecked(false);                        /* never kept across openings */
            m_openError->hide();
            refresh();
        }
    }

    void hideEvent(QHideEvent *e) override
    {
        QDialog::hideEvent(e);
        if (!e->spontaneous()) m_updates->windowClosed();
    }

    void changeEvent(QEvent *e) override
    {
        if (e->type() == QEvent::LanguageChange) refresh();
        QDialog::changeEvent(e);
    }

private:
    struct OfferRow {
        QWidget *box = nullptr;
        QLabel *singleTitle = nullptr;
        QRadioButton *radio = nullptr;
        QLabel *notes = nullptr;
        QLabel *newerHint = nullptr;
    };

    static QFrame *makeLine()
    {
        QFrame *l = new QFrame;
        l->setFrameShape(QFrame::HLine);
        l->setStyleSheet("QFrame{color:#cccccc}");
        return l;
    }

    static QLabel *makeLabel(const QString &name)
    {
        QLabel *l = new QLabel;
        l->setObjectName(name);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    static void setKind(QLabel *l, const char *kind)
    {
        if (l->property("kind").toString() == QLatin1String(kind)) return;
        l->setProperty("kind", kind);
        l->style()->unpolish(l);
        l->style()->polish(l);
    }

    const UpdateEntry *selectedOffer() const
    {
        for (const UpdateEntry &e : m_offers) if (sameEntry(e, m_selected)) return &e;
        return m_offers.isEmpty() ? nullptr : &m_offers[0];
    }

    Updates::Terms currentTerms(const UpdateEntry &e) const
    {
        const QString lang = text_language();
        return m_updates->terms(e, lang, embeddedTerms(lang));
    }

    void updateDownloadEnabled()
    {
        const UpdateEntry *e = selectedOffer();
        const bool busy = m_updates->download().state == Updates::Loading;
        bool termsOk = false;
        if (e) {
            const Updates::Terms t = currentTerms(*e);
            termsOk = t.state == Updates::TermsLocal || t.state == Updates::TermsReady;
        }
        m_accept->setEnabled(e != nullptr && termsOk && !busy);
        if (!m_accept->isEnabled() && m_accept->isChecked()) m_accept->setChecked(false);
        m_download->setEnabled(m_accept->isEnabled() && m_accept->isChecked());
        m_onlyDownload->setEnabled(m_download->isEnabled());
    }

    void onLink(const QString &link)
    {
        if (link == QLatin1String("license")) {
            showTextDialog(T("MIT License"), QString::fromUtf8(text_resource(L"LICENSE")), "license_dialog");
            return;
        }
        if (link == QLatin1String("installed_terms")) {
            showTextDialog(T("User Agreement"), QString::fromUtf8(embeddedTerms(text_language())), "terms_dialog");
            return;
        }
        if (link == QLatin1String("terms")) {
            const UpdateEntry *e = selectedOffer();
            if (!e) return;
            const QString lang = text_language();
            const QByteArray local = embeddedTerms(lang);
            const Updates::Terms t = m_updates->terms(*e, lang, local);
            if (t.state == Updates::TermsLocal || t.state == Updates::TermsReady) {
                showTextDialog(T("User Agreement"), t.text, "terms_dialog");
            } else if (t.state == Updates::TermsFailed || t.state == Updates::TermsNeeded) {
                m_updates->loadTerms(*e, lang, local);
                refresh();
            }
        }
    }

    static QString linkTo(const char *target, const QString &text) { return QString("<a style=\"color:#008770\" href=\"%1\">%2</a>").arg(QLatin1String(target), text.toHtmlEscaped()); }

    void showTextDialog(const QString &title, const QString &text, const char *name)
    {
        const Owned<QDialog> dlg(new QDialog(this, Qt::Window | Qt::WindowCloseButtonHint));
        dlg->setObjectName(name);
        dlg->setWindowTitle(title);
        dlg->setStyleSheet(QString(WINDOW_STYLE) + "QPlainTextEdit{background:#ffffff;border:1px solid #cccccc;border-radius:4px}");
        dlg->resize(620, 480);
        QVBoxLayout *v = new QVBoxLayout(dlg.get());
        v->setSpacing(8);
        QPlainTextEdit *edit = new QPlainTextEdit;
        edit->setObjectName("document_text");
        edit->setReadOnly(true);
        edit->setPlainText(text);
        v->addWidget(edit, 1);
        QHBoxLayout *buttons = new QHBoxLayout;
        buttons->addStretch();
        QPushButton *close = new QPushButton(T("Close"));
        close->setObjectName("document_close");
        close->setAutoDefault(false);
        buttons->addWidget(close);
        v->addLayout(buttons);
        connect(close, &QPushButton::clicked, dlg.get(), &QDialog::accept);
        dlg->exec();
    }

    void startDownload(bool install)
    {
        const UpdateEntry *e = selectedOffer();
        if (!e || !m_accept->isEnabled() || !m_accept->isChecked()) return;
        const Updates::Terms t = currentTerms(*e);
        if (t.state != Updates::TermsLocal && t.state != Updates::TermsReady) return;
        const UpdateEntry chosen = *e;
        QString folder;
        if (!install && !update_own_downloads()) {
            const QPointer<QWidget> self(this);
            folder = update_choose_folder(this, T("Choose a folder for the update"));
            if (!self || folder.isEmpty()) return;
        }
        m_openError->hide();
        if (install) m_updates->install(chosen, update_now());
        else m_updates->begin(chosen, folder);
        m_accept->setChecked(false);
        refresh();
    }

    /* Follows what is shown. A height that the user has chosen stays until something else is shown. */
    void fitHeight()
    {
        const QMargins m = layout()->contentsMargins();
        m_area->pageWidth = width() - m.left() - m.right();
        for (QWidget *box : { m_rows[0].box, m_rows[1].box, m_offersBox, m_readyBox, m_loadingBox, m_savedBox, m_installedBox, m_area->widget() }) box->layout()->activate();      /* from the inside out: otherwise Qt tells the outer ones later */
        m_area->updateGeometry();
        layout()->invalidate(); layout()->activate();
        const int wanted = qMin(MOST_HEIGHT, layout()->totalHeightForWidth(width()));
        if (wanted == m_wanted) return;
        m_wanted = wanted;
        resize(width(), wanted);
    }

    void openDownloadedFolder()
    {
        const Updates::Download &dl = m_updates->download();
        if (dl.state != Updates::Saved || dl.file.isEmpty()) return;
        if (update_show_package(dl.file)) {
            m_openError->hide();
        } else {
            m_openError->setText(T("Windows Explorer did not open it. It is here: %1").arg(QDir::toNativeSeparators(dl.file)));
            m_openError->show();
        }
        fitHeight();
    }

    QString checkErrorText(Updates::Check c) const
    {
        /* Below stands that the file should not be downloaded by hand either, so no address is given here. */
        if (m_updates->download().state == Updates::SaveNotExpected && (c == Updates::NoConnection || c == Updates::NewFormat)) return T("The version information could not be read");
        switch (c) {
        case Updates::NoConnection: return T("No connection to GitHub. Page of the releases: %1").arg(m_updates->releases());
        case Updates::NotSecure:    return T("No secure connection. Check the date and time of this computer.");
        case Updates::NotReadable:  return T("The version information could not be read");
        case Updates::NotVerified:  return T("The version information could not be verified. Do not download it by hand either, and check again later.");
        case Updates::NewFormat:    return T("This patch cannot read the new version information. Look at the page of the releases: %1").arg(m_updates->releases());
        case Updates::OldInfo:      return T("The version information is older than the one seen before");
        default:                    return QString();
        }
    }

    QString placeFolder() const { return QDir::toNativeSeparators(QFileInfo(m_updates->place().module).path()); }

    QString downloadErrorText(const Updates::Download &dl) const
    {
        if (m_updates->broken()) return update_broken_text(m_updates);
        switch (dl.state) {
        case Updates::SaveNoConnection: return T("No connection to GitHub. Page of the releases: %1").arg(m_updates->releases());
        case Updates::SaveNotSecure:    return T("No secure connection. Check the date and time of this computer.");
        case Updates::SaveNotExpected:  return T("The file is not the expected one and was not saved. Do not download it by hand either, and try again later.");
        case Updates::SaveNoSpace:      return T("There is not enough space on the drive");
        case Updates::SaveNotWritten:   return T("The file could not be written to %1").arg(QDir::toNativeSeparators(dl.file));
        case Updates::NotOffered:       return T("This version is not offered any more. Nothing was installed.");
        case Updates::NotConfirmed:     return T("The version information could not be read again. Nothing was installed.");
        case Updates::InstallAfterStart: return T("An earlier version is still in use. Close the app, open it again, and try once more.");
        case Updates::NotInstalled:     return T("The new version could not be put in the folder of the app, and the old one stays. You can only download it and install it yourself.");
        default:                        return QString();
        }
    }

    void refresh()
    {
        m_seenVersion = m_updates->version();
        const QString lang = text_language();
        setWindowTitle(T("About the patch and updates"));
        m_installed->setText(T("Installed patch: %1 (for Viewer %2)").arg(m_updates->patch(), m_updates->viewer()));

        const Updates::Check chk = m_updates->check();
        const Updates::Download &dl = m_updates->download();
        const bool loading = dl.state == Updates::Loading;
        if (m_wasLoading && !loading) m_accept->setChecked(false);
        m_wasLoading = loading;

        /* Update offers list and keep selection if still present. */
        const UpdateOffers off = m_updates->informed() ? m_updates->offers() : UpdateOffers();
        const QVector<UpdateEntry> entries = off.entries;
        m_offers = entries;
        if (inFront(this) && !m_updates->news().isEmpty()) m_updates->told();

        const UpdateEntry *sel = selectedOffer();
        if (!sel) {
            m_selected = UpdateEntry();
        } else if (!sameOffer(*sel, m_selected)) {
            m_selected = *sel;
            m_accept->setChecked(false);
        }

        /* Status / check error line. */
        const QString chkErr = checkErrorText(chk);
        if (chk == Updates::Checking) {
            m_status->setText(T("Checking..."));
            setKind(m_status, "quiet");
            m_status->show();
        } else if (!chkErr.isEmpty()) {
            m_status->setText(chkErr);
            setKind(m_status, "bad");
            m_status->show();
        } else if (m_updates->informed() && entries.isEmpty() && m_updates->installed().isEmpty() && !m_updates->broken()) {
            m_status->setText(off.listed ? T("This patch is up to date") : T("There is no information for your version of the app"));
            setKind(m_status, off.listed ? "good" : "quiet");
            m_status->show();
        } else {
            m_status->hide();
        }

        /* Offer rows. */
        m_offersBox->setVisible(!entries.isEmpty());
        const bool two = entries.size() > 1;
        for (int i = 0; i < 2; i++) {
            OfferRow &r = m_rows[i];
            if (i >= entries.size()) { r.box->hide(); continue; }
            r.box->show();
            const UpdateEntry &e = entries[i];
            const QString heading = T("New version: %1 (for Viewer %2)").arg(e.patch, e.viewer);
            if (r.singleTitle) {
                r.singleTitle->setVisible(!two);
                r.singleTitle->setText(heading);
            }
            r.radio->setVisible(two);
            r.radio->setText(heading);
            r.radio->setEnabled(!loading);
            if (two) r.radio->setChecked(sameEntry(e, m_selected));
            const QString note = e.notes.value(lang);
            r.notes->setVisible(!note.isEmpty());
            r.notes->setContentsMargins(two ? 20 : 0, 0, 0, 0);
            if (!note.isEmpty()) r.notes->setText(T("New: %1").arg(note));
            const bool newer = e.viewer != m_updates->viewer();
            r.newerHint->setVisible(newer);
            r.newerHint->setContentsMargins(two ? 20 : 0, 0, 0, 0);
            if (newer) r.newerHint->setText(T("After the download, remove the patch, update the app from Xiaomi's official source, and then install this patch."));
        }

        /* Action area: Loading / Saved / Ready. */
        const bool showSaved = dl.state == Updates::Saved && (entries.isEmpty() || sameEntry(dl.entry, m_selected));
        const bool showReady = !loading && !showSaved && sel != nullptr;
        m_loadingBox->setVisible(loading);
        m_savedBox->setVisible(showSaved);
        m_readyBox->setVisible(showReady);

        if (loading) {
            const int pct = dl.size > 0 ? qBound(0, int(100LL * dl.bytes / dl.size), 100) : 0;
            m_progress->setValue(pct);
            m_cancel->setText(T("Cancel"));
        } else if (showSaved) {
            m_savedTitle->setText(T("Downloaded and verified"));
            m_openFolder->setText(T("Open the folder"));
            m_savedPath->setText(QDir::toNativeSeparators(dl.file));
            m_savedHash->setText(T("The install script has to show this value: %1").arg(QString::fromLatin1(dl.entry.module.toHex().toUpper())));
            m_savedStep->setText(dl.entry.viewer == m_updates->viewer()
                ? T("Close the app, extract the ZIP file and follow the steps in INSTALL.txt.")
                : T("After the download, remove the patch, update the app from Xiaomi's official source, and then install this patch."));
        } else if (showReady) {
            const bool direct = m_updates->canInstall(*sel);
            const QByteArray local = embeddedTerms(lang);
            Updates::Terms t = m_updates->terms(*sel, lang, local);
            if (t.state == Updates::TermsNeeded && isVisible()) {        /* nothing is read for a window that is closed */
                m_updates->loadTerms(*sel, lang, local);
                m_seenVersion = m_updates->version();
                t = m_updates->terms(*sel, lang, local);
            }
            if (t.state == Updates::TermsLoading) {
                m_termsNote->setText(T("Reading the User Agreement..."));
                setKind(m_termsNote, "quiet");
                m_termsNote->show();
            } else if (t.state == Updates::TermsFailed) {
                m_termsNote->setText(T("The User Agreement could not be read."));
                setKind(m_termsNote, "bad");
                m_termsNote->show();
            } else {
                m_termsNote->hide();
            }
            m_acceptLabel->setText(T("I accept the %1 and the %2").toHtmlEscaped().arg(linkTo("license", T("MIT License")), linkTo("terms", T("User Agreement"))));
            m_download->setText(direct ? T("Download and install") : T("Download the update"));
            m_onlyDownload->setText(T("Only download"));
            m_onlyDownload->setVisible(direct);
            m_size->setText(megabytes(direct ? sel->direct.size : sel->size));
            m_folderHint->setText(direct ? T("The new version is put in the folder of the app and runs after the next start.")
                : update_own_downloads()
                ? T("The file goes to your Downloads folder. You start the installation yourself.")
                : T("You choose where the file is saved. You start the installation yourself."));
        }
        /* Those after an installation also count if nothing is offered any more. */
        const QString dlErr = !loading && (showReady || dl.install) ? downloadErrorText(dl) : QString();
        m_downloadError->setVisible(!dlErr.isEmpty());
        if (!dlErr.isEmpty()) m_downloadError->setText(dlErr);

        const bool installed = !m_updates->installed().isEmpty();
        m_installedBox->setVisible(installed);
        if (installed) {
            m_installedTitle->setText(T("Patch %1 is installed").arg(m_updates->installed()));
            m_installedStep->setText(T("It runs after you have closed the app and opened it again."));
            m_installedHelp->setText(T("If the app does not open then, delete libmiss.rec in this folder and give libmiss.rec.old that name: %1").arg(placeFolder()));
        }
        updateDownloadEnabled();

        /* Bottom bar. */
        m_oftenLabel->setText(T("Look for new versions"));
        m_often->setItemText(Updates::AtStart, T("At every start"));
        m_often->setItemText(Updates::Daily, T("Once a day"));
        m_often->setItemText(Updates::Weekly, T("Once a week"));
        m_often->setItemText(Updates::Off, T("Off"));
        m_often->setCurrentIndex(int(m_updates->often()));
        m_checkNow->setText(T("Check now"));
        m_checkNow->setEnabled(m_updates->idle());

        QStringList meta;
        const QDateTime last = m_updates->lastCheck();
        if (last.isValid()) meta << T("Last check: %1").arg(last.toLocalTime().toString("yyyy-MM-dd HH:mm"));
        const QDateTime info = m_updates->infoDate();
        if (info.isValid()) meta << T("Version information: %1").arg(info.toLocalTime().toString("yyyy-MM-dd"));
        m_lastCheck->setVisible(!meta.isEmpty());
        if (!meta.isEmpty()) m_lastCheck->setText(meta.join(QString::fromUtf8(" \xC2\xB7 ")));
        m_privacy->setText(T("Checking connects to GitHub, which may collect data under its own terms. Nothing is sent to the developer of the patch, who cannot see who uses it, or how."));

        m_about->setText(T("For the installed patch: %1 and %2").toHtmlEscaped().arg(linkTo("license", T("MIT License")), linkTo("installed_terms", T("User Agreement"))));
        /* Not beside a warning that something there may have been changed. */
        m_project->setVisible(chk != Updates::NotVerified && dl.state != Updates::SaveNotExpected);
        m_project->setText(T("Project page: %1").arg(m_updates->project()));
        m_notXiaomi->setText(T("This patch is not made or supported by Xiaomi."));
        fitHeight();
    }

    static const int MOST_HEIGHT = 560;                         /* longer texts are scrolled */

    Updates *m_updates;
    QLabel *m_installed, *m_status, *m_termsNote, *m_acceptLabel, *m_size, *m_folderHint, *m_downloadError;
    QLabel *m_savedTitle, *m_savedPath, *m_openError, *m_savedHash, *m_savedStep, *m_installedTitle, *m_installedStep, *m_installedHelp, *m_oftenLabel, *m_lastCheck, *m_privacy, *m_about, *m_project, *m_notXiaomi;
    PageArea *m_area;
    QWidget *m_offersBox, *m_readyBox, *m_loadingBox, *m_savedBox, *m_installedBox;
    QButtonGroup *m_group;
    OfferRow m_rows[2];
    QCheckBox *m_accept;
    QPushButton *m_download, *m_onlyDownload, *m_cancel, *m_openFolder, *m_checkNow;
    QProgressBar *m_progress;
    QComboBox *m_often;
    QTimer *m_poll;
    QVector<UpdateEntry> m_offers;
    UpdateEntry m_selected;
    int m_seenVersion = -1, m_wanted = 0;
    bool m_wasLoading = false;
};

QWidget *update_window(Updates *updates) { return new UpdatesDialog(updates); }

/* ---- title bar button, first-start notice and 8-second release toast ---- */

UpdateBar::UpdateBar(Updates *updates, const std::function<void(bool)> &openWindow, QObject *parent)
    : QObject(parent), m_updates(updates), m_open(openWindow)
{
    m_hideToast.setInterval(TOAST_MS);
    m_hideToast.setSingleShot(true);
    connect(&m_hideToast, &QTimer::timeout, this, [this] { if (m_toast) m_toast->hide(); });
}

void UpdateBar::attach(QWidget *views)
{
    if (!views) return;
    if (m_views == views) return;
    m_views = views;
    if (m_mainWindow) m_mainWindow->removeEventFilter(this);
    m_mainWindow = views->window();
    if (m_mainWindow) m_mainWindow->installEventFilter(this);
    titlebar_fit(views);
}

void UpdateBar::hideFirstNotice()
{
    m_noticeDismissed = true;
    if (m_firstNotice) m_firstNotice->hide();
}

void UpdateBar::sync(const QWidget *updateWindow)
{
    if (!m_views) return;
    if (m_updates->available()) ensureButton();
    else removeButton();

    if (m_updates->noticeNeeded() && m_mainWindow && m_mainWindow->isVisible() && !m_mainWindow->isMinimized()) {
        showFirstNotice();
    }

    const QVector<UpdateEntry> entries = m_updates->news();
    if (!entries.isEmpty()) {
        if (inFront(updateWindow)) {
            m_updates->told();
        } else if (m_button && m_button->isVisible() && m_mainWindow && m_mainWindow->isVisible() && !m_mainWindow->isMinimized()) {
            showToast(entries);
            m_updates->told();
        }
    }
}

void UpdateBar::ensureButton()
{
    if (m_button || !m_views) return;
    QWidget *parent = m_views->parentWidget();
    QBoxLayout *line = parent ? qobject_cast<QBoxLayout *>(parent->layout()) : nullptr;
    if (!line || line->indexOf(m_views) < 0) return;

    m_button = new QToolButton(parent);
    m_button->setObjectName("update_button");
    m_button->setStyleSheet("QToolButton{color:#ffffff;background:transparent;border:1px solid #00bc9c;border-radius:4px;padding:0 10px;font-size:12px}QToolButton:hover{background:#00bc9c}");
    m_button->setFixedHeight(26);
    m_button->setFocusPolicy(Qt::NoFocus);
    m_button->installEventFilter(this);
    connect(m_button.data(), &QToolButton::clicked, this, [this] { if (m_open) m_open(true); });

    /* Left of the other buttons of the module (recording count, all cameras, recordings) and views. */
    int at = line->indexOf(m_views);
    for (const char *name : { "recording_count", "all_cameras_button", "recordings_button" }) {
        if (QWidget *w = parent->findChild<QWidget *>(QLatin1String(name), Qt::FindDirectChildrenOnly)) {
            const int idx = line->indexOf(w);
            if (idx >= 0 && idx < at) at = idx;
        }
    }
    line->insertWidget(at, m_button);
    updateButtonText();
    m_button->show();
    titlebar_fit(m_views);
}

void UpdateBar::removeButton()
{
    if (!m_button) return;
    if (m_toast) { m_toast->hide(); m_hideToast.stop(); }
    delete m_button.data();
    if (m_views && m_views->parentWidget() && m_views->parentWidget()->layout()) m_views->parentWidget()->layout()->activate();
}

void UpdateBar::updateButtonText()
{
    if (!m_button) return;
    const QString arrow(QChar(0x2193));
    const QString full = arrow + ' ' + T("Update");
    m_button->setProperty("full_text", full);
    m_button->setProperty("short_text", arrow);
    m_button->setText(full);
    m_button->setToolTip(T("About the patch and updates"));
    if (m_views && m_views->parentWidget()) QCoreApplication::postEvent(m_views->parentWidget(), new QEvent(QEvent::LayoutRequest));
}

void UpdateBar::showFirstNotice()
{
    if (!m_mainWindow) return;
    if (!m_firstNotice) {
        QFrame *box = new QFrame(m_mainWindow, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        box->setObjectName("update_first_notice");
        box->setAttribute(Qt::WA_ShowWithoutActivating);
        box->setStyleSheet(FIRST_NOTICE_STYLE);
        box->installEventFilter(this);
        QVBoxLayout *v = new QVBoxLayout(box);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(8);
        QLabel *text = new QLabel;
        text->setObjectName("first_notice_text");
        text->setTextFormat(Qt::PlainText);
        text->setWordWrap(true);
        v->addWidget(text);
        QHBoxLayout *buttons = new QHBoxLayout;
        buttons->setSpacing(8);
        buttons->addStretch();
        QPushButton *ok = new QPushButton;
        ok->setObjectName("primary");
        ok->setFocusPolicy(Qt::NoFocus);
        QPushButton *change = new QPushButton;
        change->setObjectName("change_often");
        change->setFocusPolicy(Qt::NoFocus);
        buttons->addWidget(ok);
        buttons->addWidget(change);
        v->addLayout(buttons);
        connect(ok, &QPushButton::clicked, this, [this] {
            m_updates->accept();
            hideFirstNotice();
        });
        connect(change, &QPushButton::clicked, this, [this] {
            hideFirstNotice();
            if (m_open) m_open(false);
        });
        m_firstNotice = box;
    }
    updateFirstNoticeText();
    m_updates->noticeShown();
    placeFirstNotice();
    titlebar_notice(m_firstNotice);
}

void UpdateBar::updateFirstNoticeText()
{
    if (!m_firstNotice) return;
    if (QLabel *l = m_firstNotice->findChild<QLabel *>("first_notice_text"))
        l->setText(T("This patch looks for new versions on GitHub whenever the app starts. GitHub may collect data under its own terms; nothing about your cameras or your account is sent. Nothing is sent to the developer of the patch, who cannot see who uses it, or how."));
    if (QPushButton *b = m_firstNotice->findChild<QPushButton *>("primary")) b->setText(T("OK"));
    if (QPushButton *b = m_firstNotice->findChild<QPushButton *>("change_often")) b->setText(T("Change how often"));
    if (m_firstNotice->isVisible()) placeFirstNotice();
}

void UpdateBar::placeFirstNotice()
{
    if (!m_firstNotice || !m_mainWindow) return;
    const int maxW = qMax(240, qMin(440, m_mainWindow->width() - 24));
    m_firstNotice->setFixedWidth(maxW);
    m_firstNotice->adjustSize();
    const QPoint topLeft = m_mainWindow->mapToGlobal(QPoint(0, 0));
    const int x = qMax(topLeft.x() + 12, topLeft.x() + m_mainWindow->width() - m_firstNotice->width() - 12);
    const int topY = m_views ? m_views->mapToGlobal(QPoint(0, m_views->height() + 8)).y() : topLeft.y() + 48;
    const int y = qBound(topLeft.y() + 8, topY, qMax(topLeft.y() + 8, topLeft.y() + m_mainWindow->height() - m_firstNotice->height() - 8));
    m_firstNotice->move(x, y);
}

void UpdateBar::showToast(const QVector<UpdateEntry> &entries)
{
    if (!m_button || !m_mainWindow) return;
    if (!m_toast) {
        m_toast = new QLabel(m_mainWindow, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        m_toast->setObjectName("update_toast");
        m_toast->setAttribute(Qt::WA_ShowWithoutActivating);
        m_toast->setTextFormat(Qt::PlainText);
        m_toast->setStyleSheet("QLabel{color:#ffffff;background:#323232;border:1px solid #00bc9c;padding:8px 12px;font-size:12px}");
    }
    QStringList lines;
    for (const UpdateEntry &e : entries) {
        lines << (e.viewer == m_updates->viewer() ? T("Patch %1 is out").arg(e.patch) : T("Patch %1 for Viewer %2").arg(e.patch, e.viewer));
    }
    m_toast->setText(lines.join('\n'));
    placeToast();
    titlebar_notice(m_toast);
    m_hideToast.start();
}

void UpdateBar::placeToast()
{
    if (!m_toast || !m_button || !m_mainWindow) return;
    m_toast->setWordWrap(false);
    QSize size = m_toast->sizeHint();
    if (size.width() > m_mainWindow->width()) {
        m_toast->setWordWrap(true);
        size = QSize(m_mainWindow->width(), m_toast->heightForWidth(m_mainWindow->width()));
    }
    m_toast->resize(size);
    const QPoint below = m_button->mapToGlobal(QPoint(0, m_button->height() + 6));
    const QPoint origin = m_mainWindow->mapToGlobal(QPoint(0, 0));
    m_toast->move(qMax(origin.x(), qMin(below.x(), origin.x() + m_mainWindow->width() - m_toast->width())), below.y());
}

bool UpdateBar::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_button && e->type() == QEvent::LanguageChange) {
        updateButtonText();
        if (m_toast) m_toast->hide();
    } else if (o == m_firstNotice && e->type() == QEvent::LanguageChange) {
        updateFirstNoticeText();
    } else if (o == m_mainWindow) {
        if (e->type() == QEvent::Move || e->type() == QEvent::Resize) {
            if (m_firstNotice && m_firstNotice->isVisible()) placeFirstNotice();
            if (m_toast && m_toast->isVisible()) placeToast();
        } else if (e->type() == QEvent::Hide || e->type() == QEvent::WindowStateChange) {
            if (m_mainWindow->isHidden() || m_mainWindow->isMinimized()) {
                if (m_firstNotice) m_firstNotice->hide();
                if (m_toast) m_toast->hide();
            } else if (m_firstNotice && !m_noticeDismissed) {
                placeFirstNotice();
                titlebar_notice(m_firstNotice);
            }
        } else if (e->type() == QEvent::Show) {
            if (m_firstNotice && !m_noticeDismissed && !m_mainWindow->isMinimized()) {
                placeFirstNotice();
                titlebar_notice(m_firstNotice);
            }
        }
    }
    return false;
}
