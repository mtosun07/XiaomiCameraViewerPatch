/* Texts of the download window in the languages of the app, and Turkish for the app itself. */
#ifndef TEXT_H
#define TEXT_H
#include <QJsonObject>
#include <QString>
#include <windows.h>

void text_init(HINSTANCE module);           /* once, on the main thread */
QString T(const char *english);             /* a text of the window in the current language */
QJsonObject text_file(HINSTANCE module, const wchar_t *name);       /* a JSON file in the module */
bool text_turkish();
void text_set_turkish(bool on);             /* changes the app too, and is remembered */
void text_app_language_changed();           /* the app has installed its own texts */

#endif
