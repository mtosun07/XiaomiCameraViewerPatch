/* The window for downloads from the SD cards. */
#ifndef DOWNLOADS_H
#define DOWNLOADS_H
#include "connect.h"
#include "library.h"
#include <QWidget>

QWidget *downloads_window(Library *library, Connector *connector);
#endif
