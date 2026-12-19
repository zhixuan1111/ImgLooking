#pragma once

#include <QImage>
#include <QPixmap>
#include <QWidget>

// 全屏截图覆盖层：框选后发出 captured
class ScreenshotOverlay : public QWidget
{
    Q_OBJECT

public:
    explicit ScreenshotOverlay(QWidget *parent = nullptr);
    void start();

signals:
    void captured(const QImage &image);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QRect selectionRect() const;

    QPixmap m_screen;
    QPoint m_start;
    QPoint m_current;
    bool m_selecting = false;
};
