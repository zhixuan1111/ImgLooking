// 实证测试：纯白图片放大到最大、不开像素网格，画面里到底有没有「缝」。
// 白图铺满整个画布后全屏扫描：出现任何非白像素即为渲染缝隙
// （QT_SCALE_FACTOR 可模拟 Windows 125%/150% 等 DPI 缩放）
#include <QApplication>
#include <QImage>
#include <QMap>
#include <cstdio>

#include "ui/canvas.h"
#include "ui/theme.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    theme::apply(app, theme::defaultId());

    const int W = 400, H = 300;
    const int M = 25; // 边缘留白：避开图片外框线与画布边缘
    for (int fmtId : {int(QImage::Format_RGB32), int(QImage::Format_ARGB32)})
    {
        for (double scale : {8.0, 12.37, 32.0})
        {
            Canvas c;
            c.resize(W, H);
            c.setNavButtonsEnabled(false);
            QImage img(64, 64, static_cast<QImage::Format>(fmtId));
            img.fill(QColor(255, 255, 255));
            c.setImage(img);
            c.setScale(scale, QPointF(W / 2.0, H / 2.0));
            c.setPixelGrid(false);
            c.show();
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            const QImage shot = c.grab().toImage().convertToFormat(QImage::Format_RGB32);

            QMap<QRgb, int> colors;
            for (int y = M; y < shot.height() - M; ++y)
                for (int x = M; x < shot.width() - M; ++x)
                    colors[shot.pixel(x, y)]++;

            const char *fmtName = fmtId == int(QImage::Format_RGB32) ? "RGB32" : "ARGB32";
            const int dprW = shot.width();
            printf("scale=%.2f fmt=%s shot=%dx%d distinctColors=%d\n", scale, fmtName, dprW,
                   shot.height(), colors.size());
            for (auto it = colors.begin(); it != colors.end(); ++it)
            {
                const QColor col(it.key());
                printf("   #%02X%02X%02X x%d\n", col.red(), col.green(), col.blue(), it.value());
            }
            fflush(stdout);
        }
    }
    return 0;
}
