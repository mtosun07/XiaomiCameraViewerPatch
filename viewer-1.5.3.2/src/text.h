/* Texts of the download window in the languages of the app, and Turkish for the app itself. */
#ifndef TEXT_H
#define TEXT_H
#include <QJsonObject>
#include <QString>
#include <windows.h>

void text_init(HINSTANCE module);           /* once, on the main thread */
QString T(const char *english);             /* a text of the window in the current language */
QString text_language();                    /* "en", "tr" or "zh" */
QByteArray text_data(HINSTANCE module, const wchar_t *name);        /* an RCDATA file in the module */
QByteArray text_resource(const wchar_t *name);                      /* the same from the module given to text_init */
QJsonObject text_file(HINSTANCE module, const wchar_t *name);       /* a JSON file in the module */
bool text_turkish();
void text_set_turkish(bool on);             /* changes the app too, and is remembered */
void text_app_language_changed();           /* the app has installed its own texts */

#endif
