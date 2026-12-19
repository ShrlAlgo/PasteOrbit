#pragma once

#include <QChar>
#include <QColor>
#include <QRectF>
#include <QString>
class QPainter;

inline QColor clearActionColor(bool dark) {
    return dark ? QColor("#FF8585") : QColor("#C52B37");
}

inline QString clearActionStyle(bool dark) {
    return QStringLiteral(
        "QToolButton:enabled:hover{background:%1;}"
        "QToolButton:enabled:pressed{background:%2;}")
        .arg(dark ? QStringLiteral("#493838") : QStringLiteral("#F7E1E3"),
             dark ? QStringLiteral("#614242") : QStringLiteral("#F0C9CC"));
}

// macOS 不具备 Windows 图标字体，直接绘制实际使用的少量线形图标。
void drawPortableIcon(QPainter *painter, const QRectF &rect, QChar glyph, const QColor &color);
