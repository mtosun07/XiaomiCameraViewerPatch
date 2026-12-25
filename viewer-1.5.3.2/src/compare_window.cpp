#include "compare_window.h"
#include "compare.h"
#include "connect.h"
#include "settings_window.h"
#include "style.h"
#include "text.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

typedef CameraSettings CS;

static const char COMPARE_STYLE[] =
    "QLabel#title{font-weight:bold}"
    "QLabel#target{font-weight:bold;font-size:15px;padding:6px 10px;background:#f2f2f2;border:1px solid #cccccc;border-radius:4px}"
    "QLabel#group{color:#008770;font-weight:bold;border:0;border-bottom:1px solid #cccccc;padding:6px 0 3px 0}"
    "QLabel#good{color:#008770}"
    "QLabel#bad,QLabel#manual_error{color:#c62828}"
    "QScrollArea,QWidget#manual_page{background:#ffffff;border:0}";

#ifndef LOOK_MS
#define LOOK_MS 1000
#endif
#ifndef STABLE_MS
#define STABLE_MS 3000                                          /* two readings at least 3 s apart must agree */
#endif
#ifndef LATE_MS
#define LATE_MS 10000                                           /* a first step without a change is looked at once more after this time */
#endif
#ifndef SETTLE_MS
#define SETTLE_MS 15000                                         /* a change from before the comparison is waited for as long as this */
#endif
static const int MAX_SETTLE_READS = 5;

static QString camName(Library *library, const QByteArray &did)
{
    for (const dl_camera &c : library->cameras()) if (did == c.did) return Library::cameraName(c);
    return QString::fromUtf8(did);
}

static QString displayValue(const QString &setting, Setting::Type type, const QVariant &v)
{
    if (!v.isValid()) return T("Something else");
    if (type == Setting::Time) {
        const QString s = v.toString();
        return s.endsWith(":00") ? s.left(5) : s;
    }
    return setting_value_text(setting, v);
}

class CompareWindow : public QDialog {
public:
    CompareWindow(Library *library, CameraSettings *settings, const QByteArray &did, const QString &property, QWidget *parent)
        : QDialog(parent, Qt::Window | Qt::WindowCloseButtonHint), m_library(library), m_settings(settings), m_did(did), m_property(property)
    {
        setObjectName("compare_window");
        setStyleSheet(QString(WINDOW_STYLE) + COMPARE_STYLE);
        setAttribute(Qt::WA_QuitOnClose, false);
        setMinimumWidth(560);
        resize(620, 480);

        if (const QWidget *cell = cell_find(m_did)) m_modelName = cell_model(cell);
        if (const Model *orig = m_settings->corrections().original(m_modelName)) m_original = *orig;
        if (const Model *cur = m_settings->model(m_did)) m_current = *cur;
        if (const Setting *s = m_current.property(m_property)) {
            m_targetName = (s->lock == Setting::Useless || s->lock == Setting::Unlisted) ? s->origin : s->name;
            m_type = s->type;
        }

        QVBoxLayout *outer = new QVBoxLayout(this);
        outer->setSpacing(8);

        QHBoxLayout *head = new QHBoxLayout;
        head->addWidget(m_header = label("title"), 1);
        head->addWidget(m_stepLabel = label("step_label"));
        m_stepLabel->setWordWrap(false);
        outer->addLayout(head);

        m_stack = new QStackedWidget;
        outer->addWidget(m_stack, 1);

        buildComparePage();
        buildManualPage();

        m_poll = new QTimer(this);
        m_poll->setInterval(qMax(20, LOOK_MS / 5));
        connect(m_poll, &QTimer::timeout, this, [this] { tick(); });

        m_stableTimer = new QTimer(this);
        m_stableTimer->setSingleShot(true);
        connect(m_stableTimer, &QTimer::timeout, this, [this] { startRead(ReadStep2); });

        updateTexts();
        beginFlow();
    }

    ~CompareWindow() override
    {
        leave();
    }

    /* In the middle of a comparison the user is told first what to set back. */
    void reject() override
    {
        if (!underWay()) { QDialog::reject(); return; }
        halt();
        leave();
        m_statusNote.clear();
        setPhase(Stopped);
    }

protected:
    void changeEvent(QEvent *e) override
    {
        if (e->type() == QEvent::LanguageChange) {
            updateTexts();
            refreshCompareUi();
            rebuildManualChoices();
        }
        QDialog::changeEvent(e);
    }

private:
    enum Phase {
        WarnStart,                                              /* power / card_recording: warn before starting */
        InitRead,                                               /* reading initial snapshot */
        AskStep,                                                /* asking user to set a value in Mi Home */
        ReadingStep,                                            /* reading + 3 s stability check */
        AskNoChange,                                            /* expected a change, none seen */
        Restoring,                                              /* writing old values back */
        AskVerify,                                              /* "What does the Mi Home app show now?" */
        ShowResult,                                             /* final outcome + confirmation */
        Stopped,                                                /* the user gave up in the middle */
        Error                                                   /* cannot start (offline, unknown value, disk error) */
    };
    enum ReadKind { ReadNone, WaitInit, ReadInit, ReadStep1, ReadStep2, ReadUselessCheck };

    /* The user may have changed something with the Mi Home app, and nothing sets it back. */
    bool underWay() const { return m_started && (m_phase == AskStep || m_phase == ReadingStep || m_phase == AskNoChange); }

    void halt()
    {
        m_poll->stop();
        m_stableTimer->stop();
        m_readKind = ReadNone;
    }

    void leave()
    {
        if (m_started && m_settings) m_settings->endCompare(m_did, m_restored);
        m_started = false;
    }

    QString backText() const { return T("Set it back in the Mi Home app. It was: %1.").arg(initialDisplay()); }

    static QLabel *label(const char *name)
    {
        QLabel *l = new QLabel;
        l->setObjectName(name);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    static QPushButton *btn(const char *name)
    {
        QPushButton *b = new QPushButton;
        b->setObjectName(name);
        b->setAutoDefault(false);
        return b;
    }

    /* ---- Page 0: step-by-step comparison ---- */

    void buildComparePage()
    {
        QWidget *page = new QWidget;
        QVBoxLayout *v = new QVBoxLayout(page);
        v->setContentsMargins(0, 4, 0, 0);
        v->setSpacing(8);

        v->addWidget(m_prompt = label("prompt"));
        v->addWidget(m_target = label("target"));
        m_target->setAlignment(Qt::AlignCenter);

        QHBoxLayout *actions = new QHBoxLayout;
        actions->setSpacing(8);
        actions->addWidget(m_startBtn = btn("start"));
        actions->addWidget(m_doneBtn = btn("done"));
        actions->addWidget(m_missingBtn = btn("missing"));
        actions->addWidget(m_readAgainBtn = btn("read_again"));
        actions->addWidget(m_continueBtn = btn("continue_anyway"));
        actions->addWidget(m_saveBtn = btn("save"));
        actions->addWidget(m_retryBtn = btn("retry"));
        actions->addStretch();
        v->addLayout(actions);

        m_verifyBox = new QWidget;
        m_verifyBox->setObjectName("verify_box");
        m_verifyLayout = new QGridLayout(m_verifyBox);
        m_verifyLayout->setContentsMargins(0, 0, 0, 0);
        m_verifyLayout->setHorizontalSpacing(8);
        m_verifyLayout->setVerticalSpacing(6);
        v->addWidget(m_verifyBox);

        v->addWidget(m_status = label("status"));
        v->addWidget(m_soFarTitle = label("group"));
        v->addWidget(m_soFar = label("so_far"));
        v->addStretch();
        v->addWidget(m_footerNote = label("hint"));

        QHBoxLayout *bottom = new QHBoxLayout;
        bottom->setSpacing(8);
        bottom->addWidget(m_manualBtn = btn("manual_btn"));
        bottom->addStretch();
        bottom->addWidget(m_cancelBtn = btn("cancel"));
        v->addLayout(bottom);

        connect(m_startBtn, &QPushButton::clicked, this, [this] { startInitialRead(); });
        connect(m_doneBtn, &QPushButton::clicked, this, [this] { onDoneClicked(); });
        connect(m_missingBtn, &QPushButton::clicked, this, [this] { onMissingClicked(); });
        connect(m_readAgainBtn, &QPushButton::clicked, this, [this] { onReadAgainClicked(); });
        connect(m_continueBtn, &QPushButton::clicked, this, [this] { onContinueNoChange(); });
        connect(m_saveBtn, &QPushButton::clicked, this, [this] { onSaveResult(); });
        connect(m_retryBtn, &QPushButton::clicked, this, [this] { restartCompare(); });
        connect(m_manualBtn, &QPushButton::clicked, this, [this] { openManualPage(); });
        connect(m_cancelBtn, &QPushButton::clicked, this, [this] { reject(); });

        m_stack->addWidget(page);
    }

    void beginFlow()
    {
        m_errorText.clear();
        m_statusNote.clear();
        m_restored = false;
        m_restoreFailed = false;
        m_restoreProblem = CS::NoProblem;
        m_restoreCode = 0;
        m_verified = false;
        m_verifyFailed = false;

        if (!m_settings || !m_settings->available()) {
            m_errorText = T("The settings cannot be read or changed with this version of the app.");
            setPhase(Error);
            return;
        }
        const CS::Reach r = CS::reach(m_did);
        if (r != CS::Online) {
            m_errorText = T("The camera is offline");
            setPhase(Error);
            return;
        }
        const Setting *orig = m_original.property(m_property);
        const bool interruptsRecording = orig && (orig->origin == "power" || orig->origin == "card_recording" || m_targetName == "power" || m_targetName == "card_recording");
        if (interruptsRecording) {
            setPhase(WarnStart);
            return;
        }
        startInitialRead();
    }

    void startInitialRead()
    {
        setPhase(InitRead);
        m_since.start();
        waitInitial();
    }

    /* A change of a moment ago, which the camera does not show yet, would count as one of the comparison and be taken back at its end. */
    void waitInitial()
    {
        if (!m_settings || !m_settings->settling(m_did) || CS::reach(m_did) != CS::Online) { startRead(ReadInit); return; }
        if (m_since.elapsed() < SETTLE_MS) { m_readKind = WaitInit; if (!m_poll->isActive()) m_poll->start(); return; }
        halt();
        m_errorText = T("The camera is still changing. Try again.");
        setPhase(Error);
    }

    void startRead(ReadKind kind)
    {
        m_readKind = kind;
        if (!m_settings || !m_settings->available() || CS::reach(m_did) != CS::Online) {
            onReadFailed();
            return;
        }
        m_waitReadCount = m_settings->readCount(m_did);
        if (!m_settings->read(m_did)) {
            onReadFailed();
            return;
        }
        if (!m_poll->isActive()) m_poll->start();
    }

    void tick()
    {
        if (!m_settings) { m_poll->stop(); return; }
        if (m_phase == Restoring) {
            const CS::Restore st = m_settings->restoreState(m_did);
            if (st.state == CS::Restore::Running) return;
            m_poll->stop();
            if (st.state == CS::Restore::Done) {
                m_restored = true;
                const Compare::Result r = m_compare.result();
                if (r.outcome == Compare::Right || r.outcome == Compare::Different || r.outcome == Compare::Swap) {
                    setPhase(AskVerify);
                } else {
                    setPhase(ShowResult);
                }
            } else {
                m_restoreFailed = true;
                m_restoreProblem = st.problem;
                m_restoreCode = st.code;
                setPhase(ShowResult);
            }
            return;
        }

        if (m_readKind == ReadNone) { m_poll->stop(); return; }
        if (m_readKind == WaitInit) { waitInitial(); return; }
        if (m_settings->reading(m_did)) return;
        if (m_settings->readCount(m_did) == m_waitReadCount) {   /* it was given up, for example because the camera was away for a moment */
            onReadFailed();
            return;
        }

        const ReadKind doneKind = m_readKind;
        m_readKind = ReadNone;
        m_poll->stop();

        if (!m_settings->readSucceeded(m_did)) {
            onReadFailed();
            return;
        }
        const QMap<QString, QJsonValue> snap = m_settings->snapshot(m_did);

        if (doneKind == ReadInit) {
            if (m_settings->settling(m_did)) { waitInitial(); return; }
            if (const Model *cur = m_settings->model(m_did)) m_current = *cur;
            m_compare = Compare(m_original, m_current, m_property, snap);
            if (!m_compare.valid()) {
                m_errorText = T("The current value of this setting is not known, so the comparison cannot start.");
                setPhase(Error);
                return;
            }
            if (!m_settings->beginCompare(m_did, m_property)) {
                m_errorText = T("The old values could not be saved on this computer.");
                setPhase(Error);
                return;
            }
            m_started = true;
            setPhase(AskStep);
            return;
        }

        if (doneKind == ReadStep1) {
            m_firstSnap = snap;
            m_settleCount = 1;
            m_stableTimer->start(STABLE_MS);
            return;
        }

        if (doneKind == ReadStep2) {
            if (!Compare::stable(m_original, m_firstSnap, snap)) {
                if (++m_settleCount < MAX_SETTLE_READS) {
                    m_firstSnap = snap;
                    m_stableTimer->start(STABLE_MS);
                    return;
                }
                m_statusNote = T("The camera is still changing. Try again.");
                setPhase(AskStep);
                return;
            }
            if (!m_lookedAgain && m_compare.firstUnchanged(snap)) {
                m_lookedAgain = true;
                m_firstSnap = snap;
                m_settleCount = 1;
                m_stableTimer->start(LATE_MS);
                return;
            }
            m_lastReadSnap = snap;
            handleStepState(m_compare.record(snap));
            return;
        }

        if (doneKind == ReadUselessCheck) {
            const QMap<QString, QJsonValue> &start = m_compare.startSnapshot();
            if (!Compare::stable(m_original, start, snap)) {
                /* Something actually changed late; restart cleanly so the user gets a reliable comparison. */
                restartCompare();
                return;
            }
            m_statusNote = T("Still no change was seen.");
            setPhase(ShowResult);
        }
    }

    void onReadFailed()
    {
        const ReadKind kind = m_readKind;
        m_readKind = ReadNone;
        m_poll->stop();
        m_stableTimer->stop();
        if (kind == ReadInit) {
            m_errorText = CS::reach(m_did) != CS::Online ? T("The camera is offline") : T("The settings could not be read.");
            setPhase(Error);
        } else if (kind == ReadUselessCheck) {
            m_statusNote = T("The settings could not be read.");
            setPhase(ShowResult);
        } else {
            m_statusNote = CS::reach(m_did) != CS::Online ? T("The camera is offline") : T("The settings could not be read.");
            setPhase(AskStep);
        }
    }

    void onDoneClicked()
    {
        m_lookedAgain = false;
        m_statusNote.clear();
        setPhase(ReadingStep);
        startRead(ReadStep1);
    }

    void onMissingClicked()
    {
        m_statusNote.clear();
        handleStepState(m_compare.markMissing());
    }

    void onReadAgainClicked()
    {
        m_statusNote.clear();
        if (m_phase == Error) {
            beginFlow();
        } else if (m_phase == AskNoChange) {
            setPhase(ReadingStep);
            startRead(ReadStep1);
        } else if (m_phase == ShowResult && m_compare.result().outcome == Compare::Useless) {
            setPhase(ReadingStep);
            startRead(ReadUselessCheck);
        }
    }

    void onContinueNoChange()
    {
        m_statusNote.clear();
        handleStepState(m_compare.acceptNoChange(m_lastReadSnap));
    }

    void handleStepState(Compare::StepState st)
    {
        if (st == Compare::Next) {
            setPhase(AskStep);
        } else if (st == Compare::NoChange) {
            setPhase(AskNoChange);
        } else if (st == Compare::RepeatPair) {
            m_statusNote = T("Two choices gave the same value. Those two steps are asked once more.");
            setPhase(AskStep);
        } else {
            const Compare::Result r = m_compare.result();
            if (r.outcome == Compare::UnlistedValue && m_settings && !r.unlistedProperty.isEmpty()) {
                m_settings->noteUnlisted(m_did, r.unlistedProperty, r.unlisted);
            }
            if (r.toRestore.isEmpty()) {
                setPhase(ShowResult);
            } else {
                setPhase(Restoring);
                if (!m_settings || !m_settings->restore(m_did, r.toRestore)) {
                    m_restoreFailed = true;
                    m_restoreProblem = CS::reach(m_did) != CS::Online ? CS::Unreachable : CS::NoAnswer;
                    m_restoreCode = 0;
                    setPhase(ShowResult);
                    return;
                }
                if (!m_poll->isActive()) m_poll->start();
            }
        }
    }

    void onVerifyAnswer(const QVariant &v)
    {
        m_verified = m_compare.verify(v);
        m_verifyFailed = !m_verified;
        setPhase(ShowResult);
    }

    void onSaveResult()
    {
        if (!m_settings) return;
        const Correction c = m_compare.finalCorrection(m_verified && !m_restoreFailed);
        if (!m_settings->correct(m_modelName, m_property, c)) {
            m_statusNote = T("This correction could not be saved.");
            refreshCompareUi();
            return;
        }
        leave();
        accept();
    }

    void restartCompare()
    {
        halt();
        leave();
        beginFlow();
    }

    void setPhase(Phase p)
    {
        m_phase = p;
        refreshCompareUi();
    }

    void clearVerifyButtons()
    {
        while (QLayoutItem *item = m_verifyLayout->takeAt(0)) {
            delete item->widget();
            delete item;
        }
    }

    QString formatSoFar() const
    {
        const QVector<Compare::Entry> &entries = m_compare.entries();
        if (entries.isEmpty()) return QString();
        const Setting *orig = m_original.property(m_property);
        QStringList lines;
        for (const Compare::Entry &e : entries) {
            const QString asked = displayValue(m_targetName, m_type, e.asked);
            if (e.missing) {
                lines << QString("%1  %2  %3").arg(asked, QString(QChar(0x2192)), T("There is no such choice"));
                continue;
            }
            const QJsonValue raw = e.snapshot.value(m_property, QJsonValue::Undefined);
            QString detail;
            if (!e.changed) {
                detail = T("no change yet");
            } else if (e.changedIds.contains(m_property)) {
                const QString rv = Setting::rawText(raw);
                const bool same = orig && orig->fromCamera(raw) == e.asked;
                detail = rv + "  " + (same ? T("same as listed") : T("different from listed"));
            } else {
                QStringList names;
                for (const QString &id : e.changedIds) {
                    if (const Setting *s = m_current.property(id)) names << setting_name(*s);
                }
                detail = T("changed instead: %1").arg(names.join(", "));
            }
            lines << QString("%1  %2  %3").arg(asked, QString(QChar(0x2192)), detail);
        }
        return lines.join('\n');
    }

    QString initialDisplay() const
    {
        const Compare::Result r = m_compare.result();
        const QString eff = (r.outcome == Compare::Swap && !r.other.isEmpty()) ? r.other : m_property;
        const Setting *s = m_current.property(eff);
        const QJsonValue raw = m_compare.startSnapshot().value(eff, QJsonValue::Undefined);
        return s ? setting_raw_text(*s, raw) : Setting::rawText(raw);
    }

    void refreshCompareUi()
    {
        for (QPushButton *b : { m_startBtn, m_doneBtn, m_missingBtn, m_readAgainBtn, m_continueBtn, m_saveBtn, m_retryBtn }) {
            b->hide();
            b->setEnabled(true);
        }
        clearVerifyButtons();
        m_verifyBox->hide();
        m_target->hide();
        m_stepLabel->clear();
        m_status->setObjectName("status");
        m_status->setText(m_statusNote);
        m_status->setVisible(!m_statusNote.isEmpty());
        m_footerNote->setVisible(m_phase == AskStep || m_phase == ReadingStep || m_phase == AskNoChange);
        m_cancelBtn->setText(m_phase == ShowResult || m_phase == Error || m_phase == Stopped ? T("Close") : T("Cancel"));

        const QString soFar = m_started ? formatSoFar() : QString();
        m_soFarTitle->setVisible(!soFar.isEmpty() && m_phase != WarnStart && m_phase != Error);
        m_soFar->setText(soFar);
        m_soFar->setVisible(!soFar.isEmpty() && m_phase != WarnStart && m_phase != Error);

        const QString sName = setting_name(m_targetName);

        switch (m_phase) {
        case WarnStart:
            m_prompt->setText(T("While “%1” is compared, the camera will stop filming or recording for a short time. Nothing is written until the end, when what has changed is set back.").arg(sName));
            m_startBtn->setText(T("Start"));
            m_startBtn->show();
            break;

        case InitRead:
            m_prompt->setText(T("Reading the current settings of the camera..."));
            break;

        case AskStep:
            m_stepLabel->setText(T("Step %1 of %2").arg(m_compare.stepNumber()).arg(m_compare.stepCount()));
            m_prompt->setText(T("Open the Mi Home app and set “%1” of this camera to:").arg(sName));
            m_target->setText(displayValue(m_targetName, m_type, m_compare.current()));
            m_target->show();
            m_doneBtn->setText(T("Done"));
            m_doneBtn->show();
            if (m_compare.hasMissingOption()) {
                m_missingBtn->setText(T("There is no such choice"));
                m_missingBtn->show();
            }
            break;

        case ReadingStep:
            m_stepLabel->setText(T("Step %1 of %2").arg(m_compare.stepNumber()).arg(m_compare.stepCount()));
            m_prompt->setText(T("Reading the camera..."));
            m_doneBtn->setText(T("Done"));
            m_doneBtn->setEnabled(false);
            m_doneBtn->show();
            break;

        case AskNoChange:
            m_stepLabel->setText(T("Step %1 of %2").arg(m_compare.stepNumber()).arg(m_compare.stepCount()));
            m_prompt->setText(T("Nothing changed yet. Did “%1” change in the Mi Home app?").arg(sName));
            m_target->setText(displayValue(m_targetName, m_type, m_compare.current()));
            m_target->show();
            m_readAgainBtn->setText(T("Read again"));
            m_readAgainBtn->show();
            m_continueBtn->setText(T("Nothing changed"));
            m_continueBtn->show();
            break;

        case Restoring:
            m_prompt->setText(T("Setting back what has changed..."));
            break;

        case AskVerify: {
            m_prompt->setText(T("What does the Mi Home app show now?"));
            const QVector<QVariant> opts = m_compare.verificationOptions();
            int idx = 0;
            const int cols = opts.size() > 3 ? 2 : 3;
            for (const QVariant &v : opts) {
                QPushButton *b = btn("verify_opt");
                b->setText(displayValue(m_targetName, m_type, v));
                connect(b, &QPushButton::clicked, this, [this, v] { onVerifyAnswer(v); });
                m_verifyLayout->addWidget(b, idx / cols, idx % cols);
                idx++;
            }
            if (m_type != Setting::Bool) {
                QPushButton *other = btn("verify_other");
                other->setText(T("Something else"));
                connect(other, &QPushButton::clicked, this, [this] { onVerifyAnswer(QVariant()); });
                m_verifyLayout->addWidget(other, idx / cols, idx % cols);
            }
            m_verifyBox->show();
            break;
        }

        case ShowResult:
            refreshResultUi();
            break;

        case Stopped:
            m_prompt->setText(backText());
            break;

        case Error:
            m_prompt->setText(m_errorText);
            m_readAgainBtn->setText(T("Read again"));
            m_readAgainBtn->show();
            break;
        }
        m_status->style()->unpolish(m_status);
        m_status->style()->polish(m_status);
    }

    void refreshResultUi()
    {
        const Compare::Result r = m_compare.result();
        QStringList notes;
        if (m_restoreFailed) {
            notes << T("The old value was not set again: %1.").arg(setting_problem_text(m_restoreProblem, m_restoreCode))
                  << backText();
        }
        if (!r.alsoChanged.isEmpty()) {
            QStringList names;
            for (const QString &id : r.alsoChanged) if (const Setting *s = m_current.property(id)) names << setting_name(*s);
            if (!names.isEmpty()) notes << T("Also changed: %1.").arg(names.join(", "));
        }

        if (m_verifyFailed) {
            m_prompt->setText(T("That does not match what was found. A value may have arrived late. Nothing was saved."));
            m_status->setObjectName("bad");
            m_retryBtn->setText(T("Try again"));
            m_retryBtn->show();
        } else if (r.outcome == Compare::Right) {
            m_prompt->setText(T("This setting matches the definition."));
            if (!m_restoreFailed && m_verified && r.complete) {
                m_status->setObjectName("good");
                m_saveBtn->setText(T("Save"));
                m_saveBtn->show();
            } else {
                m_retryBtn->setText(T("Try again"));
                m_retryBtn->show();
            }
        } else if (r.outcome == Compare::Different) {
            QStringList summary;
            summary << T("The values are different from the definition:");
            if (m_type == Setting::Bool && r.correction.inverted) {
                summary << T("On and off are exchanged.");
            } else if (m_type == Setting::Choice) {
                for (const auto &c : r.correction.choices) {
                    summary << QString("  %1 = %2").arg(c.second).arg(setting_value_text(m_targetName, c.first));
                }
            }
            if (!r.complete || m_restoreFailed) notes << T("Not all choices were compared in both directions, so this is saved as set by hand.");
            m_prompt->setText(summary.join('\n'));
            m_saveBtn->setText(T("Save"));
            m_saveBtn->show();
        } else if (r.outcome == Compare::Swap) {
            const Setting *other = m_original.property(r.other);
            const QString otherName = other ? setting_name(other->origin) : r.other;
            m_prompt->setText(T("“%1” changed instead. Are the two mixed up?").arg(otherName));
            m_saveBtn->setText(T("Exchange the two"));
            m_saveBtn->show();
        } else if (r.outcome == Compare::Useless) {
            m_prompt->setText(T("No setting changed. It may do nothing on this camera."));
            notes << backText();
            m_readAgainBtn->setText(T("Read again"));
            m_readAgainBtn->show();
            m_saveBtn->setText(T("It does nothing"));
            m_saveBtn->show();
        } else if (r.outcome == Compare::UnlistedValue) {
            m_prompt->setText(T("The camera gave a value that is not in the definition (%1). Nothing was saved.").arg(Setting::rawText(r.unlisted)));
            m_status->setObjectName("bad");
        } else {
            m_prompt->setText(T("No clear result was found. Nothing was saved."));
            m_status->setObjectName("bad");
            m_retryBtn->setText(T("Try again"));
            m_retryBtn->show();
        }

        if (!m_statusNote.isEmpty()) notes << m_statusNote;
        m_status->setText(notes.join(' '));
        m_status->setVisible(!notes.isEmpty());
        if (m_restoreFailed) m_status->setObjectName("bad");
    }

    /* ---- Page 1: Correct by hand ---- */

    void buildManualPage()
    {
        QWidget *page = new QWidget;
        QVBoxLayout *v = new QVBoxLayout(page);
        v->setContentsMargins(0, 4, 0, 0);
        v->setSpacing(8);

        v->addWidget(m_manualBackNote = label("manual_back_note"));
        m_manualBackNote->hide();
        v->addWidget(m_manualIntro = label("hint"));

        QScrollArea *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        QWidget *inner = new QWidget;
        inner->setObjectName("manual_page");
        QVBoxLayout *iv = new QVBoxLayout(inner);
        iv->setContentsMargins(0, 0, 8, 0);
        iv->setSpacing(8);

        m_manualGroup = new QButtonGroup(this);
        m_manualSame = new QRadioButton; m_manualSame->setObjectName("manual_same");
        m_manualOther = new QRadioButton; m_manualOther->setObjectName("manual_other");
        m_manualUseless = new QRadioButton; m_manualUseless->setObjectName("manual_useless");
        m_manualUnlisted = new QRadioButton; m_manualUnlisted->setObjectName("manual_unlisted");
        for (QRadioButton *r : { m_manualSame, m_manualOther, m_manualUseless, m_manualUnlisted }) m_manualGroup->addButton(r);

        iv->addWidget(m_manualSame);

        QHBoxLayout *otherRow = new QHBoxLayout;
        otherRow->addWidget(m_manualOther);
        otherRow->addWidget(m_manualName = new QComboBox, 1);
        m_manualName->setObjectName("manual_name");
        iv->addLayout(otherRow);

        m_manualSwap = new QCheckBox;
        m_manualSwap->setObjectName("manual_swap");
        m_manualSwap->setChecked(true);
        iv->addWidget(m_manualSwap);

        m_manualInverted = new QCheckBox;
        m_manualInverted->setObjectName("manual_inverted");
        iv->addWidget(m_manualInverted);

        m_choicesBox = new QWidget;
        m_choicesLayout = new QGridLayout(m_choicesBox);
        m_choicesLayout->setContentsMargins(16, 0, 0, 0);
        m_choicesLayout->setHorizontalSpacing(8);
        m_choicesLayout->setVerticalSpacing(4);
        iv->addWidget(m_choicesBox);

        iv->addWidget(m_manualUseless);
        iv->addWidget(m_manualUnlisted);
        iv->addStretch();
        scroll->setWidget(inner);
        v->addWidget(scroll, 1);

        v->addWidget(m_manualError = label("bad"));
        m_manualError->setObjectName("manual_error");
        m_manualError->hide();

        QHBoxLayout *bottom = new QHBoxLayout;
        bottom->setSpacing(8);
        bottom->addWidget(m_manualOriginal = btn("manual_original"));
        bottom->addWidget(m_manualBack = btn("manual_back"));
        bottom->addStretch();
        bottom->addWidget(m_manualSave = btn("manual_save"));
        bottom->addWidget(m_manualCancel = btn("manual_cancel"));
        v->addLayout(bottom);

        connect(m_manualGroup, QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked), this, [this](QAbstractButton *) { updateManualVisibility(); });
        connect(m_manualName, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { rebuildManualChoices(); updateManualVisibility(); });
        connect(m_manualSwap, &QCheckBox::toggled, this, [this](bool) { updateManualVisibility(); });
        connect(m_manualSave, &QPushButton::clicked, this, [this] { onManualSave(); });
        connect(m_manualOriginal, &QPushButton::clicked, this, [this] {
            if (m_settings && m_settings->uncorrect(m_modelName, m_property)) accept();
        });
        connect(m_manualBack, &QPushButton::clicked, this, [this] {
            m_stack->setCurrentIndex(0);
            restartCompare();
        });
        connect(m_manualCancel, &QPushButton::clicked, this, [this] { reject(); });

        m_stack->addWidget(page);
    }

    void openManualPage()
    {
        m_backNote = underWay() || m_phase == Stopped;
        halt();
        leave();
        updateTexts();
        m_manualBackNote->setVisible(m_backNote);
        populateManualPage();
        m_stack->setCurrentIndex(1);
    }

    void populateManualPage()
    {
        const Setting *orig = m_original.property(m_property);
        const Setting *cur = m_current.property(m_property);
        if (!orig || !cur) return;

        m_manualName->blockSignals(true);
        m_manualName->clear();
        const QStringList allNames = setting_names(orig->type);
        for (const QString &n : allNames) {
            if (n == orig->origin) continue;
            m_manualName->addItem(setting_name(n), n);
        }
        m_manualName->blockSignals(false);
        const bool hasOtherNames = m_manualName->count() > 0;
        m_manualOther->setVisible(hasOtherNames);
        m_manualName->setVisible(hasOtherNames);

        if (cur->lock == Setting::Useless) {
            m_manualUseless->setChecked(true);
        } else if (cur->lock == Setting::Unlisted) {
            m_manualUnlisted->setChecked(true);
        } else if (cur->name != orig->origin && hasOtherNames) {
            m_manualOther->setChecked(true);
            const int idx = m_manualName->findData(cur->name);
            if (idx >= 0) m_manualName->setCurrentIndex(idx);
        } else {
            m_manualSame->setChecked(true);
        }
        m_manualInverted->setChecked(cur->inverted);
        m_manualOriginal->setVisible(cur->recorded());
        m_manualError->hide();
        rebuildManualChoices();
        updateManualVisibility();
    }

    QString manualSelectedName() const
    {
        const Setting *orig = m_original.property(m_property);
        if (!orig) return QString();
        if (m_manualOther->isChecked() && m_manualName->currentIndex() >= 0) return m_manualName->currentData().toString();
        return orig->origin;
    }

    QString swapCandidate(const QString &chosenName) const
    {
        if (chosenName.isEmpty()) return QString();
        const Setting *orig = m_original.property(m_property);
        if (!orig) return QString();
        for (const Setting &s : m_original.settings) {
            if (s.id() != m_property && s.origin == chosenName && !s.readOnly && s.type == orig->type) return s.id();
        }
        return QString();
    }

    bool canSwapWith(const QString &otherId) const
    {
        if (otherId.isEmpty()) return false;
        const Setting *a = m_original.property(m_property), *b = m_original.property(otherId);
        if (!a || !b || a->type != b->type) return false;
        if (a->type != Setting::Choice) return true;
        QSet<qint64> na, nb;
        for (const auto &c : a->choices) na << c.second;
        for (const auto &c : b->choices) nb << c.second;
        return na == nb;
    }

    void rebuildManualChoices()
    {
        m_choiceCombos.clear();
        while (QLayoutItem *item = m_choicesLayout->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        const Setting *orig = m_original.property(m_property);
        const Setting *cur = m_current.property(m_property);
        if (!orig || orig->type != Setting::Choice) return;
        const QString chosenName = manualSelectedName();
        const QStringList words = setting_words(chosenName);

        int row = 0;
        for (const auto &c : orig->choices) {
            QLabel *num = label("choice_num");
            num->setWordWrap(false);
            num->setText(QString("%1 =").arg(c.second));
            QComboBox *box = new QComboBox;
            box->setObjectName(QString("choice_%1").arg(c.second));
            box->addItem(T("Not used"), QString());
            for (const QString &w : words) box->addItem(setting_value_text(chosenName, w), w);
            /* Pre-fill with current mapping if name matches, else original if name matches. */
            QString currentWord;
            if (cur && cur->name == chosenName) {
                for (const auto &x : cur->choices) if (x.second == c.second) currentWord = x.first;
            } else if (chosenName == orig->origin) {
                currentWord = c.first;
            }
            const int idx = box->findData(currentWord);
            box->setCurrentIndex(idx >= 0 ? idx : 0);
            m_choicesLayout->addWidget(num, row, 0);
            m_choicesLayout->addWidget(box, row, 1);
            m_choiceCombos << qMakePair(c.second, box);
            row++;
        }
        m_choicesLayout->setColumnStretch(1, 1);
    }

    void updateManualVisibility()
    {
        const Setting *orig = m_original.property(m_property);
        if (!orig) return;
        const bool isSame = m_manualSame->isChecked();
        const bool isOther = m_manualOther->isChecked();
        m_manualName->setEnabled(isOther);

        const QString chosenName = manualSelectedName();
        const QString otherId = isOther ? swapCandidate(chosenName) : QString();
        const bool swappable = canSwapWith(otherId);
        m_manualSwap->setVisible(isOther && swappable);
        const bool doingSwap = isOther && swappable && m_manualSwap->isChecked();

        m_manualInverted->setVisible((isSame || (isOther && !doingSwap)) && orig->type == Setting::Bool);
        m_choicesBox->setVisible((isSame || (isOther && !doingSwap)) && orig->type == Setting::Choice);
        m_manualError->hide();
    }

    void onManualSave()
    {
        if (!m_settings) return;
        const Setting *orig = m_original.property(m_property);
        if (!orig) return;

        if (m_manualUseless->isChecked() || m_manualUnlisted->isChecked()) {
            Correction c;
            c.kind = m_manualUseless->isChecked() ? Correction::Useless : Correction::Unlisted;
            c.compared = false;
            if (m_settings->correct(m_modelName, m_property, c)) { accept(); return; }
            showManualError(T("This correction could not be saved."));
            return;
        }

        const QString chosenName = manualSelectedName();
        const QString otherId = m_manualOther->isChecked() ? swapCandidate(chosenName) : QString();
        if (m_manualOther->isChecked() && canSwapWith(otherId) && m_manualSwap->isChecked()) {
            Correction c;
            c.kind = Correction::Swap;
            c.with = otherId;
            c.compared = false;
            c.withCompared = false;
            if (m_settings->correct(m_modelName, m_property, c)) { accept(); return; }
            showManualError(T("This correction could not be saved."));
            return;
        }

        Correction c;
        c.kind = Correction::Meaning;
        c.name = chosenName;
        c.compared = false;
        if (orig->type == Setting::Bool) {
            c.inverted = m_manualInverted->isChecked();
        } else if (orig->type == Setting::Choice) {
            QSet<QString> usedWords;
            for (const auto &pair : m_choiceCombos) {
                const QString w = pair.second->currentData().toString();
                if (w.isEmpty()) continue;
                if (usedWords.contains(w)) {
                    showManualError(T("Two numbers cannot have the same meaning."));
                    return;
                }
                usedWords << w;
                c.choices << qMakePair(w, pair.first);
            }
            if (c.choices.isEmpty()) {
                showManualError(T("Choose a meaning for at least one value."));
                return;
            }
        }

        /* If another property currently holds chosenName and the user declined to swap, move the other property to Unlisted first. */
        QString displaced;
        if (const Model *cur = m_settings->model(m_did)) {
            if (const Setting *holder = cur->find(chosenName)) {
                if (holder->id() != m_property) displaced = holder->id();
            }
        }
        if (!displaced.isEmpty()) {
            Correction u;
            u.kind = Correction::Unlisted;
            u.compared = false;
            if (!m_settings->correct(m_modelName, displaced, u)) {
                showManualError(T("This correction could not be saved."));
                return;
            }
        }
        if (!m_settings->correct(m_modelName, m_property, c)) {
            if (!displaced.isEmpty()) m_settings->uncorrect(m_modelName, displaced);
            showManualError(T("This correction could not be saved."));
            return;
        }
        accept();
    }

    void showManualError(const QString &text)
    {
        m_manualError->setText(text);
        m_manualError->show();
    }

    void updateTexts()
    {
        const QString sName = setting_name(m_targetName);
        setWindowTitle(T("%1: compare with the Mi Home app").arg(sName));
        const QString between = QString("  %1  ").arg(QChar(0xB7));
        m_header->setText(camName(m_library, m_did) + between + m_modelName);
        m_soFarTitle->setText(T("So far"));
        m_footerNote->setText(T("Nothing is written to the camera in these steps. At the end the app sets back what has changed."));
        m_manualBtn->setText(T("Correct by hand..."));

        const Setting *orig = m_original.property(m_property);
        const QString origName = orig ? setting_name(orig->origin) : sName;
        m_manualIntro->setText(T("Changes made by hand do not unlock settings that have to be compared with the Mi Home app first."));
        if (m_backNote) m_manualBackNote->setText(backText());
        m_manualSame->setText(origName);
        m_manualOther->setText(T("It is another setting"));
        m_manualSwap->setText(T("Exchange the two"));
        m_manualInverted->setText(T("On and off are exchanged"));
        m_manualUseless->setText(T("It does nothing"));
        m_manualUnlisted->setText(T("It is another setting, which is not listed here"));
        m_manualOriginal->setText(T("Back to the original definition"));
        m_manualBack->setText(T("Compare with the Mi Home app..."));
        m_manualSave->setText(T("Save"));
        m_manualCancel->setText(T("Cancel"));
    }

    Library *m_library;
    QPointer<CameraSettings> m_settings;
    QByteArray m_did;
    QString m_property, m_modelName, m_targetName;
    Setting::Type m_type = Setting::Bool;
    Model m_original, m_current;

    QLabel *m_header = nullptr, *m_stepLabel = nullptr;
    QStackedWidget *m_stack = nullptr;

    /* Page 0 */
    QLabel *m_prompt = nullptr, *m_target = nullptr, *m_status = nullptr, *m_soFarTitle = nullptr, *m_soFar = nullptr, *m_footerNote = nullptr;
    QPushButton *m_startBtn = nullptr, *m_doneBtn = nullptr, *m_missingBtn = nullptr, *m_readAgainBtn = nullptr, *m_continueBtn = nullptr, *m_saveBtn = nullptr, *m_retryBtn = nullptr, *m_manualBtn = nullptr, *m_cancelBtn = nullptr;
    QWidget *m_verifyBox = nullptr;
    QGridLayout *m_verifyLayout = nullptr;

    /* Page 1 */
    QLabel *m_manualBackNote = nullptr, *m_manualIntro = nullptr, *m_manualError = nullptr;
    QButtonGroup *m_manualGroup = nullptr;
    QRadioButton *m_manualSame = nullptr, *m_manualOther = nullptr, *m_manualUseless = nullptr, *m_manualUnlisted = nullptr;
    QComboBox *m_manualName = nullptr;
    QCheckBox *m_manualSwap = nullptr, *m_manualInverted = nullptr;
    QWidget *m_choicesBox = nullptr;
    QGridLayout *m_choicesLayout = nullptr;
    QVector<QPair<qint64, QComboBox *>> m_choiceCombos;
    QPushButton *m_manualOriginal = nullptr, *m_manualBack = nullptr, *m_manualSave = nullptr, *m_manualCancel = nullptr;

    /* State */
    Phase m_phase = InitRead;
    ReadKind m_readKind = ReadNone;
    QElapsedTimer m_since;                                      /* of the wait before the first reading */
    int m_waitReadCount = 0;
    int m_settleCount = 0;
    bool m_lookedAgain = false;
    bool m_started = false;
    bool m_restored = false;                                    /* everything that has changed was set back, and read again */
    bool m_backNote = false;                                    /* on the page to correct by hand */
    bool m_restoreFailed = false;
    CS::Problem m_restoreProblem = CS::NoProblem;
    int m_restoreCode = 0;
    bool m_verified = false;
    bool m_verifyFailed = false;
    QString m_errorText, m_statusNote;
    QMap<QString, QJsonValue> m_firstSnap, m_lastReadSnap;
    Compare m_compare;
    QTimer *m_poll = nullptr, *m_stableTimer = nullptr;
};

QDialog *compare_window(Library *library, CameraSettings *settings, const QByteArray &did, const QString &property, QWidget *parent)
{
    return new CompareWindow(library, settings, did, property, parent);
}
