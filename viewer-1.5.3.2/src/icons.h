/* The pictures on the buttons in the title bar, 16 x 16, drawn for the scale of the screen. */
#ifndef ICONS_H
#define ICONS_H
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

enum Picture { CameraPicture, CardPicture };

/* mark: a red dot in the corner, for something that needs the user. */
inline QIcon picture_icon(Picture picture, qreal scale, bool mark = false)
{
    QPixmap p(QSize(16, 16) * scale);
    p.setDevicePixelRatio(scale);
    p.fill(Qt::transparent);
    QPainter d(&p);
    d.setRenderHint(QPainter::Antialiasing);
    d.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (picture == CameraPicture) {                             /* on its arm at a wall */
        d.drawLine(QPointF(14.3, 9.5), QPointF(14.3, 14.8));
        d.drawPolyline(QPolygonF() << QPointF(14.3, 12.4) << QPointF(8.6, 12.4) << QPointF(7.6, 9));
        d.translate(7, 5.4);
        d.rotate(17);
        d.drawRoundedRect(QRectF(-5.6, -2.7, 11.6, 5.2), 1.3, 1.3);
        d.drawLine(QPointF(-2.6, -2.6), QPointF(-2.6, 2.4));
        d.resetTransform();
    } else {
        QPainterPath card(QPointF(6.4, 1.6));
        card.lineTo(12.6, 1.6); card.lineTo(12.6, 14.4); card.lineTo(3.4, 14.4); card.lineTo(3.4, 4.6);
        card.closeSubpath();
        d.drawPath(card);
        for (qreal x : { 6.6, 8.6, 10.6 }) d.drawLine(QPointF(x, 4.2), QPointF(x, 6.4));
    }
    if (mark) {
        d.setCompositionMode(QPainter::CompositionMode_Clear);
        d.setPen(Qt::NoPen);
        d.setBrush(Qt::white);
        d.drawEllipse(QPointF(13, 3), 3.9, 3.9);
        d.setCompositionMode(QPainter::CompositionMode_SourceOver);
        d.setBrush(QColor(0xff, 0x52, 0x52));
        d.drawEllipse(QPointF(13, 3), 2.8, 2.8);
    }
    d.end();
    return QIcon(p);
}
#endif
