/* A camera cell laid out like the app's MiCameraWidget, filled when it is first shown. */
#ifndef FAKE_CELL_H
#define FAKE_CELL_H
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <functional>

struct CellName { QByteArrayData d[1]; char s[15]; };
static const CellName cell_name = { { Q_STATIC_BYTE_ARRAY_DATA_HEADER_INITIALIZER_WITH_OFFSET(14, sizeof(QByteArrayData)) }, "MiCameraWidget" };
static const uint cell_data[] = { 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static const QMetaObject cell_meta = { { &QLabel::staticMetaObject, cell_name.d, cell_data, nullptr, nullptr, nullptr } };

struct FakeCamera { char a[0x28]; QString model, did, unused[2], name; };
struct FakeContent { char a[0x2C] = {}; int state = 0; };

class FakeCell : public QLabel {
public:
    FakeCell(const QString &did, const QString &name, int state) : m_first(state) { cam.model = "some.model"; cam.did = did; cam.name = name; camera = &cam; }
    const QMetaObject *metaObject() const override { return &cell_meta; }
    void *qt_metacast(const char *n) override { return !strcmp(n, "MiCameraWidget") ? this : QLabel::qt_metacast(n); }
    int pad[3] = {}; FakeContent *content = nullptr; FakeCamera *camera;     /* +18h, +24h, +28h */
    FakeCamera cam; FakeContent con; int plays = 0, stops = 0, shows = 0, hides = 0, begins = 0, ends = 0, refused = 0, resumes = 0;
    bool asking = false;                                        /* the thread of the camera waits for the cloud: Stop Play is lost */
    bool slow = false;                                          /* the connection ends a while after Stop Play, as it does in the app */
    int after = 2;                                              /* the state after "Continue"; 13: the cloud did not answer */
    QPushButton *resume = nullptr;
    QPushButton *play = nullptr, *stop = nullptr, *record = nullptr, *end = nullptr;
    QFrame *buffering = nullptr;                                /* visible: the app does not begin to record */
    std::function<void()> waits;                                /* what happens while the app waits for the cloud */
    void setRecording(bool on) { record->setVisible(!on); end->setVisible(on); stop->setEnabled(!on); }
protected:
    void showEvent(QShowEvent *) override
    {
        shows++;
        if (content) return;
        content = &con; con.state = m_first;
        play = new QPushButton(this); play->setObjectName("play_btn_");
        stop = new QPushButton(this); stop->setObjectName("stop_play_btn_");
        connect(play, &QPushButton::clicked, this, [this] { plays++; con.state = 6; });
        connect(stop, &QPushButton::clicked, this, [this] { stops++; con.state = slow && !asking ? 8 : 2; });
        resume = new QPushButton(this); resume->setObjectName("continue_btn");
        connect(resume, &QPushButton::clicked, this, [this] { resumes++; if (waits) waits(); con.state = after; });
        record = new QPushButton(this); record->setObjectName("record_btn_on_");
        end = new QPushButton(this); end->setObjectName("record_btn_off_"); end->hide();
        buffering = new QFrame(this); buffering->setObjectName("status_info_frame"); buffering->hide();
        connect(record, &QPushButton::clicked, this, [this] { if (buffering->isVisible()) refused++; else { begins++; setRecording(true); } });
        connect(end, &QPushButton::clicked, this, [this] { ends++; setRecording(false); });
    }
    void hideEvent(QHideEvent *) override { hides++; }
private:
    int m_first;
};
#endif
