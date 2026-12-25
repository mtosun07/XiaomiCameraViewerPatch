/* The window about the patch and its updates, the first-start notice and the title bar button for new versions. */
#ifndef UPDATE_WINDOW_H
#define UPDATE_WINDOW_H
#include "updates.h"
#include <QDateTime>
#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <functional>

QWidget *update_window(Updates *updates);
QString update_broken_text(const Updates *updates);             /* while updates->broken() */

/* Title bar button (only created while updates->available() is true), first-start notice and 8-second release toast. */
class UpdateBar : public QObject {
public:
    UpdateBar(Updates *updates, const std::function<void(bool)> &openWindow, QObject *parent);

    void attach(QWidget *views);                                /* page_mode_cbx_ in the title bar */
    void sync(const QWidget *updateWindow = nullptr);           /* button, first notice, 8-second toast */
    void hideFirstNotice();                                     /* when the Updates window is opened */

    QToolButton *button() const { return m_button.data(); }
    QWidget *firstNotice() const { return m_firstNotice.data(); }
    QWidget *toast() const { return m_toast.data(); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void ensureButton();
    void removeButton();
    void updateButtonText();
    void showFirstNotice();
    void placeFirstNotice();
    void updateFirstNoticeText();
    void showToast(const QVector<UpdateEntry> &entries);
    void placeToast();

    Updates *m_updates;
    std::function<void(bool)> m_open;
    QPointer<QWidget> m_views, m_mainWindow, m_firstNotice;
    QPointer<QToolButton> m_button;
    QPointer<QLabel> m_toast;
    QTimer m_hideToast;
    bool m_noticeDismissed = false;
};

/* Hooks for tests; default to the real Windows / Qt functions. */
extern bool (*update_own_downloads)();
extern QString (*update_choose_folder)(QWidget *parent, const QString &title);
extern bool (*update_show_package)(const QString &path);
extern QDateTime (*update_now)();
#endif
