#pragma once

#include <QAbstractScrollArea>
#include <QThread>
#include <QVector>

class QFile;

// 虚拟滚动的十六进制视图：三栏（偏移 | 十六进制 | ASCII）。
// 只渲染可见行，按需从磁盘分块读——GB 级文件也不整读。
class HexView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit HexView(QWidget *parent = nullptr);
    ~HexView() override;

    // 高亮区间：cls 与 binview::Class 对应（0=A 1=B 2=C）
    struct Range
    {
        qint64 start = 0;
        qint64 len = 0;
        int cls = 0;
    };

    bool setFile(const QString &path); // false = 打不开
    void clearFile();
    qint64 fileSize() const
    {
        return m_size;
    }
    qint64 cursor() const
    {
        return m_cursor;
    }
    qint64 selectionStart() const
    {
        return m_selStart;
    }
    qint64 selectionLen() const
    {
        return m_selLen;
    }

    void setHighlights(const QVector<Range> &ranges);
    const QVector<Range> &highlights() const
    {
        return m_ranges;
    }
    // 高亮级别过滤：bit0=A bit1=B bit2=C；0 = 全部隐藏
    void setClassFilter(int mask);
    int classFilter() const
    {
        return m_filter;
    }
    void setSelection(qint64 start, qint64 len);
    void gotoOffset(qint64 offset);
    void findNext(const QByteArray &pattern); // 从光标向后找，到尾回卷
    void findPrev(const QByteArray &pattern); // 从光标向前找，到头回卷

signals:
    void cursorMoved(qint64 offset);
    void selectionChanged(qint64 start, qint64 len);
    void searchFinished(bool found, qint64 offset);
    void sizeKnown(qint64 size);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int byteAt(const QPoint &pos) const; // 视口坐标 → 字节下标（行内 0..15，-1 无效）
    qint64 offsetAt(const QPoint &pos) const;
    void updateScrollbar();
    QByteArray blockFor(qint64 offset); // 256KB 对齐块缓存
    void setCursorOffset(qint64 offset, bool reveal);
    void updateSelection(qint64 anchor);
    void startSearch(const QByteArray &pattern, qint64 from, bool backward);

    QString m_path;
    QFile *m_file = nullptr; // 保持打开，按需读
    qint64 m_size = 0;
    QByteArray m_cache;
    qint64 m_cacheOff = 0;

    QVector<Range> m_ranges; // 按 start 排序
    int m_filter = 7;

    qint64 m_cursor = 0;
    qint64 m_selAnchor = -1;
    qint64 m_selStart = -1;
    qint64 m_selLen = 0;
    bool m_dragging = false;

    int m_rowH = 0;
    int m_charW = 0;
    int m_offsetW = 0;
    int m_hexX = 0;
    int m_asciiX = 0;

    QThread *m_searchThread = nullptr;
    QString m_searchPath;
};
