/* Step-by-step comparison of a setting with the Mi Home app, and the page to correct it by hand. */
#ifndef COMPARE_WINDOW_H
#define COMPARE_WINDOW_H
#include "camera_settings.h"
#include "library.h"
#include <QByteArray>
#include <QDialog>
#include <QString>

QDialog *compare_window(Library *library, CameraSettings *settings, const QByteArray &did, const QString &property, QWidget *parent);
#endif
