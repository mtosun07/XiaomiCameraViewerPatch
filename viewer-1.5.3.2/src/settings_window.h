/* The window for the settings of the cameras. */
#ifndef SETTINGS_WINDOW_H
#define SETTINGS_WINDOW_H
#include "camera_settings.h"
#include "library.h"
#include <QWidget>

QWidget *settings_window(Library *library, CameraSettings *settings);

/* Changes that the cameras have now and that the user has not been told of; empty while the window is in front, which tells
 * them itself. window: the one from above, or null. Every few seconds. */
QString settings_news(Library *library, CameraSettings *settings, const QWidget *window);
void settings_told();                       /* the user has been: they are only shown in the window from now on */

/* Shared labels for settings, values and cloud errors, in the current language. */
QString setting_name(const QString &setting);
QString setting_name(const Setting &s);
QString setting_word(const QString &w);
QString setting_value_text(const QString &setting, const QVariant &v);
QString setting_raw_text(const Setting &s, const QJsonValue &raw);
QString setting_problem_text(CameraSettings::Problem p, int code);
#endif
