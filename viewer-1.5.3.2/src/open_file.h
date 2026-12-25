/* The app runs as administrator. A player or a folder window does not need to. */
#ifndef OPEN_FILE_H
#define OPEN_FILE_H
#include <QStringList>

class QWidget;

bool open_file(const QString &path);        /* a folder or a video, like a double click in the Explorer; main thread only. false: not opened */
bool show_in_folder(const QString &path);   /* the folder of a video, with the video selected; the same otherwise */
bool show_package(const QString &path);     /* the same for the ZIP file of a new version, and only for that. It is not opened */
bool recycle_files(const QStringList &files, QWidget *window);   /* to the Recycle Bin; Windows asks first where there is none */

#endif
