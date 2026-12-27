#pragma once

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QPointF>
#include <QTimer>
#include <QWidget>

class QMovie;

// 自绘画布：缩放 / 平移 / 取色 / 像素网格
class Canvas : public QWidget
{
    Q_OBJECT

public:
    explicit Canvas(QWidget *parent = nullptr);

    bool hasImage() const
    {
        return !m_image.isNull();
    }
    QImage image() const
    {
        return m_image;
    }
    double scale() const
    {
        return m_scale;
    }
    bool isFitMode() const
    {
        return m_fitMode;
    }

    // keepZoom：切换图片时沿用当前缩放比例（仅上一张处于手动缩放时生效；
    // 自适应模式没有"上一张的比例"概念，新图仍按自适应摆放）
    void setImage(const QImage &image, bool keepZoom = false);
    void setMovie(QMovie *movie, bool keepZoom = false);
    void clear();

    void fit();
    void actualSize();
    void setScale(double scale, const QPointF &anchor);
    void zoomBy(double factor);
    void rotate(int degrees);
    void flip(bool horizontal);

    // 后台加载大图期间的提示层（不阻塞绘制，画面照常 60fps）
    void setLoading(bool on);

    void setPickerEnabled(bool on);
    bool pickerEnabled() const
    {
        return m_picker;
    }
    void setPixelGrid(bool on);
    bool pixelGrid() const
    {
        return m_grid;
    }

    // 左右切换按钮：悬停在按钮附近才浮现，平时完全隐藏（不干扰看图）
    void setNavButtonsEnabled(bool on);

signals:
    void zoomChanged(double scale);
    void pixelHovered(const QPoint &pos, const QColor &color);
    // 鼠标在图内的相对坐标（宽高归一化为 1）；鼠标移出图像后发 (-1, -1)
    void relativeHovered(const QPointF &rel);
    void pixelPicked(const QPoint &pos, const QColor &color);
    void imageChanged();
    void navRequested(int delta);                       // -1 上一张 / +1 下一张
    void contextMenuRequested(const QPoint &globalPos); // 右键：菜单由 MainWindow 组装

public slots:
    void onMovieFrame(int frameNumber);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QSize contentSize() const;
    QRectF imageRect() const;
    QPoint imagePos(const QPointF &widgetPos) const;
    QColor colorAt(const QPoint &pos) const;
    void clampOrigin();
    void centerOrigin();
    void applyScale(double scale, const QPointF &anchor);
    void repaintNow();
    void drawChecker(QPainter &p, const QRectF &target);
    void drawGrid(QPainter &p);
    void drawMagnifier(QPainter &p);
    void drawPlaceholder(QPainter &p);
    void drawLoading(QPainter &p);
    void drawNavButtons(QPainter &p);
    QRect navButtonRect(int side) const; // side: -1 左、+1 右
    void updateHoverZone(const QPoint &pos);
    void buildScaledCache(); // 交互停止后生成平滑预缩放显示缓存并重绘

    QImage m_image;
    // 显示缓存：缩小显示时把原图按设备像素尺寸预缩放（QImage::scaled 的
    // 两趟平滑缩放），比 drawImage 的单趟双线性明显更锐利——大 mermaid 图
    // 预览发虚就是单趟缩放的锅。键 = 目标尺寸，图一变（旋转/翻转/换图）
    // cacheKey 变化自动重建
    QImage m_scaledCache;
    QSize m_scaledKey;
    QMovie *m_movie = nullptr;
    double m_scale = 1.0;
    QPointF m_origin{0, 0}; // 图像左上角在控件中的位置
    bool m_fitMode = true;
    bool m_picker = false;
    bool m_loading = false;
    bool m_grid = false;
    bool m_dragging = false;
    bool m_moved = false;
    QPoint m_lastMouse;
    QPoint m_hover{-1, -1};

    // 切换按钮状态
    bool m_navEnabled = false;
    bool m_leftHover = false;
    bool m_rightHover = false;
    QRectF m_leftRect;
    QRectF m_rightRect;
    QTimer m_sharpenTimer; // 交互停止后延迟重绘（锐化版显示）
};
