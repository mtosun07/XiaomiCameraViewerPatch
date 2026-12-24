/* Shows a recording in a small area, without sound. */
#ifndef PREVIEW_H
#define PREVIEW_H
#include <QImage>
#include <QWidget>
#include <functional>
#include <memory>

class QLabel;
class QPushButton;
class QSlider;

class Preview : public QWidget {
public:
    explicit Preview(QWidget *parent = nullptr);
    ~Preview();
    void open(const QString &file, bool play);  /* the same file again changes nothing */
    void say(const QString &text, const std::function<void()> &action = nullptr, const QString &button = QString());    /* instead of a video */
    void offer(const std::function<void()> &save, bool saved);  /* below a video: a button that keeps it, or that it is kept; neither: no button */
    QString file() const { return m_file; }
    bool playing() const;
    void pause();
    void texts();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Shared;
    class Player;
    void stop();
    void setPlaying(bool on);
    void frame(const QImage &image, qint64 time, qint64 length);
    void ended(bool readable, bool foreign);
    void draw();

    std::function<void()> m_action, m_keep;                     /* of the button in place of a video, and of the one below it */
    QString m_label;
    std::shared_ptr<Shared> m_shared;
    Player *m_player = nullptr;
    QString m_file;
    QImage m_image;
    QLabel *m_picture, *m_time;
    QPushButton *m_button, *m_save;
    bool m_saved = false;
    QSlider *m_slider;
};
#endif
