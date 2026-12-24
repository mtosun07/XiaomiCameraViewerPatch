/* Stands in for the class of IMIWidgets.dll that resizes the app's window. */
#ifndef FAKE_WIDGETS_H
#define FAKE_WIDGETS_H
#include <QObject>
#ifdef FAKE_WIDGETS
#define WIDGETS_API __declspec(dllexport)
#else
#define WIDGETS_API __declspec(dllimport)
#endif

class WIDGETS_API FramelessHelper : public QObject {
public:
    explicit FramelessHelper(QObject *parent);
    void *qt_metacast(const char *name) override;
    void setRubberBandOnMove(bool on);
    void setRubberBandOnResize(bool on);
    bool on_move, on_resize;
};
#endif
