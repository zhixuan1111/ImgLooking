#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace icons {

// 全部图标用 QPainter 现画，不依赖任何外部资源文件
QIcon get(const QString &name, const QColor &color = QColor());

QPixmap pixmap(const QString &name, int size = 24, const QColor &color = QColor());

} // namespace icons
