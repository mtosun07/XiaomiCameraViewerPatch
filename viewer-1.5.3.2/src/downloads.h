/* The window for downloads from the SD cards. */
#ifndef DOWNLOADS_H
#define DOWNLOADS_H
#include "connect.h"
#include "library.h"
#include <QWidget>

QWidget *downloads_window(Library *library, Connector *connector);

/* Why downloads do not go on or did not work out, a line for each reason; empty: all is well. What the window tells
 * is left out while the user has it in front. window: the one from above, or null. After Library::refreshJobs(). */
QStringList downloads_trouble(Library *library, const Connector *connector, const QWidget *window);
#endif
