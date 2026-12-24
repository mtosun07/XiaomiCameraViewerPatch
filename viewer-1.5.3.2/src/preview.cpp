#include "preview.h"
#include "text.h"
#include "video.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMutex>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QThread>
#include <QVBoxLayout>
#include <QWaitCondition>

static const QSize AREA(288, 162);

/* What the window wants from the thread. It outlives both of them. */
struct Preview::Shared {
    QMutex lock;
    QWaitCondition changed;
    bool stop = false, play = false, shown = true;              /* shown: the last picture has arrived */
    qint64 seek = -1;
    QSize size;                                                 /* in pixels of the screen */
};

class Preview::Player : public QThread {
public:
    Player(Preview *owner, const QString &file, const std::shared_ptr<Shared> &shared) : m_owner(owner), m_file(file), m_shared(shared) {}

protected:
    void run() override
    {
        Shared &s = *m_shared;
        Video v;
        QElapsedTimer clock;
        qint64 time = 0, base = 0;                              /* clock 0 stands for that time of the video */
        bool one = true, running = false;                       /* one: show a picture although it is not playing */
        if (!v.open(m_file)) { ended(false, v.foreign()); return; }
        for (;;) {
            {
                QMutexLocker l(&s.lock);
                while (!s.stop && s.seek < 0 && !one && !s.play) { running = false; s.changed.wait(&s.lock); }
                if (s.stop) return;
                if (s.seek >= 0) { v.seek(s.seek); s.seek = -1; one = true; running = false; }
            }
            if (!v.next(&time)) {
                if (one && !time) { ended(false); return; }     /* no picture at all */
                QMutexLocker l(&s.lock);
                s.play = one = running = false;
                v.seek(0);
                l.unlock();
                ended(true);
                continue;
            }
            if (!running) { clock.start(); base = time; running = true; }
            QMutexLocker l(&s.lock);
            if (!one) while (!s.stop && s.seek < 0 && s.play) {
                const qint64 wait = time - base - clock.elapsed();
                if (wait <= 0) break;
                s.changed.wait(&s.lock, ulong(wait));
            }
            if (s.stop) return;
            if (s.seek >= 0 || (!s.shown && !one)) continue;    /* the window is behind: leave this one out */
            s.shown = false;
            const QSize size = s.size;
            l.unlock();
            one = false;
            const QImage image = v.picture(size);
            const qint64 length = v.length();
            Preview *owner = m_owner;
            const std::shared_ptr<Shared> shared = m_shared;
            QMetaObject::invokeMethod(qApp, [=] {
                QMutexLocker k(&shared->lock);
                shared->shown = true;
                if (shared->stop) return;                       /* the owner has another video by now, or is gone */
                k.unlock();
                owner->frame(image, time, length);
            }, Qt::QueuedConnection);
        }
    }

private:
    void ended(bool readable, bool foreign = false)
    {
        Preview *owner = m_owner;
        const std::shared_ptr<Shared> shared = m_shared;
        QMetaObject::invokeMethod(qApp, [=] {
            { QMutexLocker k(&shared->lock); if (shared->stop) return; }
            owner->ended(readable, foreign);
        }, Qt::QueuedConnection);
    }
    Preview *m_owner;
    QString m_file;
    std::shared_ptr<Shared> m_shared;
};

Preview::Preview(QWidget *parent) : QWidget(parent)
{
    QVBoxLayout *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(m_picture = new QLabel);
    m_picture->setObjectName("picture");
    m_picture->setFixedSize(AREA);
    m_picture->setAlignment(Qt::AlignCenter);
    m_picture->setWordWrap(true);
    m_picture->setTextFormat(Qt::PlainText);
    QHBoxLayout *row = new QHBoxLayout;
    row->addWidget(m_button = new QPushButton);
    row->addWidget(m_slider = new QSlider(Qt::Horizontal), 1);
    row->addWidget(m_time = new QLabel);
    column->addLayout(row);
    column->addWidget(m_save = new QPushButton);
    column->addStretch();
    m_save->setObjectName("save");
    m_save->setAutoDefault(false);
    connect(m_save, &QPushButton::clicked, this, [this] { const std::function<void()> keep = m_keep; if (keep) keep(); });
    m_button->setObjectName("play");
    m_button->setAutoDefault(false);
    m_slider->setPageStep(5000);
    m_slider->setSingleStep(1000);
    m_picture->installEventFilter(this);
    connect(m_button, &QPushButton::clicked, this, [this] { const std::function<void()> action = m_action; if (action) action(); else setPlaying(!playing()); });
    connect(m_slider, &QSlider::valueChanged, this, [this](int t) {     /* by the user; frame() blocks it */
        if (!m_shared) return;
        QMutexLocker l(&m_shared->lock);
        m_shared->seek = t;
        m_shared->changed.wakeAll();
    });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { stop(); });
    say(QString());
}

Preview::~Preview() { stop(); }

void Preview::stop()
{
    if (!m_player) return;
    { QMutexLocker l(&m_shared->lock); m_shared->stop = true; m_shared->changed.wakeAll(); }
    m_player->wait();                                           /* at most the time of one picture */
    delete m_player;
    m_player = nullptr;
    m_shared.reset();
}

void Preview::say(const QString &text, const std::function<void()> &action, const QString &button)
{
    stop();
    m_action = action;
    m_label = button;
    offer(nullptr, false);
    m_file.clear();
    m_image = QImage();
    m_picture->setPixmap(QPixmap());
    m_picture->setText(text);
    m_time->clear();
    { QSignalBlocker b(m_slider); m_slider->setValue(0); }
    m_slider->setEnabled(false);
    m_button->setEnabled(bool(action));
    texts();
}

void Preview::open(const QString &file, bool play)
{
    if (file == m_file) return;
    say(QString());
    m_file = file;
    if (!Video::available()) { m_picture->setText(T("The video cannot be shown")); return; }
    m_shared = std::make_shared<Shared>();
    m_shared->size = AREA * devicePixelRatioF();
    m_shared->play = play;
    m_player = new Player(this, file, m_shared);
    m_player->start(QThread::LowPriority);
    texts();
}

bool Preview::playing() const
{
    if (!m_shared) return false;
    QMutexLocker l(&m_shared->lock);
    return m_shared->play;
}

void Preview::pause() { setPlaying(false); }

void Preview::setPlaying(bool on)
{
    if (!m_shared) return;
    { QMutexLocker l(&m_shared->lock); m_shared->play = on; m_shared->changed.wakeAll(); }
    texts();
}

void Preview::texts()
{
    m_button->setText(m_action ? m_label : playing() ? T("Pause") : T("Play"));
    m_save->setText(m_saved ? T("Saved") : T("Save"));
}

void Preview::offer(const std::function<void()> &save, bool saved)
{
    m_keep = save;
    m_saved = saved;
    m_save->setVisible(save || saved);
    m_save->setEnabled(bool(save));
    texts();
}

static QString clock(qint64 ms) { return QString("%1:%2").arg(ms / 60000).arg(ms / 1000 % 60, 2, 10, QChar('0')); }

void Preview::frame(const QImage &image, qint64 time, qint64 length)
{
    m_image = image;
    draw();
    m_button->setEnabled(true);
    m_slider->setEnabled(length > 0);
    if (!m_slider->isSliderDown()) {
        QSignalBlocker b(m_slider);
        m_slider->setRange(0, int(length));
        m_slider->setValue(int(time));
    }
    m_time->setText(clock(time) + " / " + clock(length));
}

void Preview::draw()
{
    QPixmap p = QPixmap::fromImage(m_image);
    p.setDevicePixelRatio(devicePixelRatioF());
    m_picture->setPixmap(p);
}

void Preview::ended(bool readable, bool foreign)
{
    if (!readable) {
        const QString file = m_file;
        say(foreign ? T("The preview only shows MP4 videos with HEVC or H.264") : T("The video cannot be shown"));
        m_file = file;                                          /* do not try again and again */
    }
    texts();
}

bool Preview::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::MouseButtonPress && m_button->isEnabled() && !m_action) setPlaying(!playing());
    return QWidget::eventFilter(o, e);
}
