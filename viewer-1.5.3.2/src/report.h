/* Plain-text English settings report for the issue form.
 * By design, this builder never receives camera names, device IDs, rooms, accounts, IP addresses, paths,
 * timestamps, or normal current setting values. */
#ifndef REPORT_H
#define REPORT_H
#include "models.h"
#include <QJsonValue>
#include <QMap>
#include <QString>

struct ReportObservation {
    int readCode = 0;                                           /* non-zero: camera did not give this setting when read */
    int writeCode = 0;                                          /* non-zero: camera refused writing this setting */
    QJsonValue unexpected = QJsonValue::Undefined;              /* value that did not fit the embedded definition */
};

struct ReportInput {
    QString model;                                              /* model identifier, e.g. xiaomi.camera.c302n */
    Model original;                                             /* embedded definition */
    Model current;                                              /* definition after user corrections */
    QMap<QString, ReportObservation> observations;              /* by property id ("siid.piid") */
};

QString report_form_url();
bool report_has_content(const ReportInput &in);
QString report_settings(const ReportInput &in);
#endif
