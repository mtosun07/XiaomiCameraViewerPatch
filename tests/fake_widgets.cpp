#include "fake_widgets.h"
#include <cstring>

FramelessHelper::FramelessHelper(QObject *parent) : QObject(parent), on_move(false), on_resize(false) {}
void *FramelessHelper::qt_metacast(const char *name) { return !strcmp(name, "FramelessHelper") ? this : QObject::qt_metacast(name); }
void FramelessHelper::setRubberBandOnMove(bool on) { on_move = on; }
void FramelessHelper::setRubberBandOnResize(bool on) { on_resize = on; }
