#include "ui/widgets/hexview.h"

#include "ui/style/tokens.h"
#include "ui/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QFont>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>

#include <algorithm>
#include <atomic>

namespace
{

constexpr int kBytesPerRow = 16;

// 搜索线程：从 from 开始流式扫 pattern，命中或扫完即停。
// backward=true 时朝文件头方向找（找 from 之前最近的一处），到头再回卷到尾部
class SearchThread : public QThread
{
public:
    QString path;
    qint64 from = 0;
    qint64 size = 0;
    QByteArray pattern;
    bool backward = false;

    std::atomic_bool found{false};
    qint64 hitOffset = -1;

    void run() override
    {
        if (pattern.isEmpty() || size <= 0 || qint64(pattern.size()) > size)
            return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return;
        const qint64 block = 4 << 20;
        const int plen = int(pattern.size());

        if (!backward)
        {
            // 两段：from..size，再 0..from 回卷（第二段兜底从头找到光标处）
            for (int pass = 0; pass < 2; ++pass)
            {
                qint64 p = pass == 0 ? from : 0;
                const qint64 end = pass == 0 ? size : from;
                while (p < end)
                {
                    if (p + plen > end)
                        break;
                    const qint64 want = qMin(block + plen, end - p);
                    const QByteArray buf = f.seek(p) ? f.read(want) : QByteArray();
                    if (buf.isEmpty())
                        return;
                    const int idx = int(buf.indexOf(pattern));
                    if (idx >= 0)
                    {
                        found = true;
                        hitOffset = p + idx;
                        return;
                    }
                    p += buf.size() - plen + 1; // 回退 plen-1 防跨块漏检
                }
            }
            return;
        }

        // 反向：先 [0, from]，再回卷 [from+1, size)
        for (int pass = 0; pass < 2; ++pass)
        {
            const qint64 lo = pass == 0 ? 0 : from + 1;
            qint64 hi = pass == 0 ? from + 1 : size; // 不含
            // 块从尾往头切；多读 plen-1 字节，匹配跨块也不会漏
            while (hi > lo)
            {
                const qint64 start = qMax(lo, hi - block);
                const qint64 stop = qMin(size, hi + plen - 1);
                const QByteArray buf = f.seek(start) ? f.read(stop - start) : QByteArray();
                if (buf.isEmpty())
                    return;
                const int idx = int(buf.lastIndexOf(pattern));
                if (idx >= 0)
                {
                    found = true;
                    hitOffset = start + idx;
                    return;
                }
                if (start <= lo)
                    break;
                hi = start + plen - 1; // 重叠 plen-1，避免匹配正好跨块
            }
        }
    }
};

} // namespace

HexView::HexView(QWidget *parent) : QAbstractScrollArea(parent)
{
    QFont f(QStringLiteral("Consolas"));
    f.setStyleHint(QFont::Monospace);
    // 等宽文本走统一阶梯的 Mono 档（字号随外观页设置变化）
    f.setPixelSize(qMax(8, theme::tokens().fontMono));
    setFont(f);
    connect(theme::notifier(), &theme::Notifier::changed, this,
            [this]()
            {
                QFont nf(QStringLiteral("Consolas"));
                nf.setStyleHint(QFont::Monospace);
                nf.setPixelSize(qMax(8, theme::tokens().fontMono));
                setFont(nf);
                updateScrollbar();
                viewport()->update();
            });

    setFrameShape(QFrame::NoFrame);
    viewport()->setBackgroundRole(QPalette::Base);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::IBeamCursor);
    updateScrollbar();
}

HexView::~HexView()
{
    clearFile();
}

void HexView::updateScrollbar()
{
    const QFontMetrics fm(font());
    m_charW = fm.horizontalAdvance(QLatin1Char('M'));
    m_rowH = fm.lineSpacing() + 3;
    m_offsetW = m_charW * 10;
    m_hexX = m_offsetW + m_charW;
    m_asciiX = m_hexX + kBytesPerRow * 3 * m_charW + m_charW;

    const int rows = int((m_size + kBytesPerRow - 1) / kBytesPerRow);
    QScrollBar *sb = verticalScrollBar();
    sb->setRange(0, qMax(0, rows * m_rowH - viewport()->height()));
    sb->setPageStep(qMax(m_rowH, viewport()->height()));
    sb->setSingleStep(m_rowH);
    // 高 DPI / 窄视口时内容可能放不下：横向滚动兜底。
    // 右边缘留 4px 即可，留满一个字宽会让「刚好放得下」的窗口凭空多出滚动条
    const int contentW = m_asciiX + kBytesPerRow * m_charW + 4;
    QScrollBar *hsb = horizontalScrollBar();
    hsb->setRange(0, qMax(0, contentW - viewport()->width()));
    hsb->setSingleStep(3 * m_charW);
    hsb->setPageStep(qMax(3 * m_charW, viewport()->width()));
}

bool HexView::setFile(const QString &path)
{
    clearFile();
    auto *file = new QFile(path);
    if (!file->open(QIODevice::ReadOnly))
    {
        delete file;
        return false;
    }
    m_file = file;
    m_path = path;
    m_size = m_file->size();
    m_cursor = 0;
    m_selAnchor = -1;
    m_selStart = -1;
    m_selLen = 0;
    updateScrollbar();
    verticalScrollBar()->setValue(0);
    emit sizeKnown(m_size);
    viewport()->update();
    return true;
}

void HexView::clearFile()
{
    if (m_searchThread && m_searchThread->isRunning())
    {
        m_searchThread->wait(200);
        if (m_searchThread->isRunning())
            m_searchThread->terminate();
    }
    m_searchThread = nullptr;
    if (m_file)
    {
        m_file->close();
        delete m_file;
        m_file = nullptr;
    }
    m_path.clear();
    m_size = 0;
    m_ranges.clear();
    updateScrollbar();
    viewport()->update();
}

void HexView::setHighlights(const QVector<Range> &ranges)
{
    m_ranges = ranges;
    std::sort(m_ranges.begin(), m_ranges.end(),
              [](const Range &a, const Range &b) { return a.start < b.start; });
    viewport()->update();
}

void HexView::setClassFilter(int mask)
{
    m_filter = mask;
    viewport()->update();
}

void HexView::setSelection(qint64 start, qint64 len)
{
    m_selStart = start;
    m_selLen = len;
    m_selAnchor = -1;
    viewport()->update();
}

void HexView::gotoOffset(qint64 offset)
{
    if (m_size <= 0)
        return;
    setCursorOffset(qBound<qint64>(0, offset, m_size - 1), true);
    viewport()->update();
}

void HexView::setCursorOffset(qint64 offset, bool reveal)
{
    if (m_size <= 0)
        return;
    offset = qBound<qint64>(0, offset, m_size - 1);
    if (offset == m_cursor && !reveal)
        return;
    m_cursor = offset;
    if (reveal)
    {
        const int row = int(m_cursor / kBytesPerRow);
        const int yTop = row * m_rowH;
        QScrollBar *sb = verticalScrollBar();
        if (yTop < sb->value())
            sb->setValue(yTop);
        else if (yTop + m_rowH > sb->value() + viewport()->height())
            sb->setValue(yTop + m_rowH - viewport()->height());
    }
    viewport()->update();
    emit cursorMoved(m_cursor);
}

qint64 HexView::offsetAt(const QPoint &pos) const
{
    if (m_size <= 0)
        return -1;
    const int row = int((pos.y() + verticalScrollBar()->value()) / m_rowH);
    const int col = byteAt(pos);
    if (col < 0)
        return -1;
    const qint64 off = qint64(row) * kBytesPerRow + col;
    return off < m_size ? off : -1;
}

int HexView::byteAt(const QPoint &pos) const
{
    const int x = pos.x() + horizontalScrollBar()->value();
    // 十六进制区：每字节占 3 字符宽（2 数字 + 1 空格）
    const int hx = x - m_hexX;
    if (hx >= 0 && hx < kBytesPerRow * 3 * m_charW)
        return qBound(0, hx / (3 * m_charW), kBytesPerRow - 1);
    // ASCII 区
    const int ax = x - m_asciiX;
    if (ax >= 0 && ax < kBytesPerRow * m_charW)
        return qBound(0, ax / m_charW, kBytesPerRow - 1);
    return -1;
}

void HexView::updateSelection(qint64 anchor)
{
    if (anchor < 0)
    {
        m_selStart = -1;
        m_selLen = 0;
    }
    else
    {
        m_selStart = qMin(anchor, m_cursor);
        m_selLen = qAbs(anchor - m_cursor) + 1;
    }
    emit selectionChanged(m_selStart, m_selLen);
    viewport()->update();
}

// ---------------------------------------------------------------- 交互

void HexView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
    {
        const qint64 off = offsetAt(event->pos());
        if (off >= 0)
        {
            m_selAnchor = off;
            setCursorOffset(off, false);
            updateSelection(off);
            m_dragging = true;
            setFocus();
        }
    }
    QAbstractScrollArea::mousePressEvent(event);
}

void HexView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging)
    {
        const qint64 off = offsetAt(event->pos());
        if (off >= 0)
        {
            setCursorOffset(off, false);
            updateSelection(m_selAnchor);
        }
    }
    QAbstractScrollArea::mouseMoveEvent(event);
}

void HexView::mouseReleaseEvent(QMouseEvent *event)
{
    m_dragging = false;
    QAbstractScrollArea::mouseReleaseEvent(event);
}

void HexView::keyPressEvent(QKeyEvent *event)
{
    switch (event->key())
    {
    case Qt::Key_Left:
        setCursorOffset(m_cursor - 1, true);
        return;
    case Qt::Key_Right:
        setCursorOffset(m_cursor + 1, true);
        return;
    case Qt::Key_Up:
        setCursorOffset(m_cursor - kBytesPerRow, true);
        return;
    case Qt::Key_Down:
        setCursorOffset(m_cursor + kBytesPerRow, true);
        return;
    case Qt::Key_PageUp:
        setCursorOffset(m_cursor - kBytesPerRow * 16, true);
        return;
    case Qt::Key_PageDown:
        setCursorOffset(m_cursor + kBytesPerRow * 16, true);
        return;
    case Qt::Key_Home:
        setCursorOffset(0, true);
        return;
    case Qt::Key_End:
        setCursorOffset(m_size - 1, true);
        return;
    case Qt::Key_C:
        if (event->modifiers() & Qt::ControlModifier)
        {
            const qint64 start = m_selLen > 0 ? m_selStart : m_cursor;
            const int n = int(m_selLen > 0 ? qMin<qint64>(m_selLen, 4 << 20) : 1);
            if (m_file)
            {
                m_file->seek(start);
                const QByteArray data = m_file->read(n);
                QString hex;
                for (int i = 0; i < data.size(); ++i)
                    hex += QStringLiteral("%1 ").arg(uchar(data.at(i)), 2, 16, QLatin1Char('0'));
                QApplication::clipboard()->setText(hex.trimmed());
                emit selectionChanged(m_selStart, m_selLen);
            }
            return;
        }
        break;
    default:
        break;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void HexView::resizeEvent(QResizeEvent *event)
{
    updateScrollbar();
    QAbstractScrollArea::resizeEvent(event);
}

void HexView::findNext(const QByteArray &pattern)
{
    startSearch(pattern, (m_cursor + 1) % qMax<qint64>(1, m_size), false);
}

void HexView::findPrev(const QByteArray &pattern)
{
    // 从光标前一个字节往回找；光标在开头时从文件尾找
    startSearch(pattern, m_cursor > 0 ? m_cursor - 1 : qMax<qint64>(0, m_size - 1), true);
}

void HexView::startSearch(const QByteArray &pattern, qint64 from, bool backward)
{
    if (m_searchThread && m_searchThread->isRunning())
        return; // 上一次还在跑
    if (!m_file || m_size <= 0 || pattern.isEmpty())
        return;
    auto *th = new SearchThread();
    th->path = m_path;
    th->size = m_size;
    th->from = from;
    th->backward = backward;
    th->pattern = pattern;
    m_searchThread = th;
    connect(th, &QThread::finished, this,
            [this, th]()
            {
                const bool ok = th->found.load() && th->hitOffset >= 0;
                if (ok)
                {
                    setSelection(th->hitOffset, qint64(th->pattern.size()));
                    setCursorOffset(th->hitOffset, true);
                }
                emit searchFinished(ok, ok ? th->hitOffset : -1);
                th->deleteLater();
                if (m_searchThread == th)
                    m_searchThread = nullptr;
            });
    th->start(QThread::IdlePriority);
}

// ---------------------------------------------------------------- 绘制

void HexView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    const style::Tokens &t = theme::tokens();
    p.fillRect(rect(), t.input);
    p.translate(-horizontalScrollBar()->value(), 0);

    if (m_size <= 0 || !m_file)
    {
        p.resetTransform();
        p.setPen(t.textFaint);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("未加载文件"));
        return;
    }

    const QFontMetrics fm(font());
    QScrollBar *sb = verticalScrollBar();
    const int firstRow = int(sb->value() / m_rowH);
    const int visible = viewport()->height() / m_rowH + 1;
    const int totalRows = int((m_size + kBytesPerRow - 1) / kBytesPerRow);

    // 可见区域一次性读出（视口只覆盖 ~1KB，单次 seek+read）
    const qint64 visStart = qint64(firstRow) * kBytesPerRow;
    const qint64 visEnd = qMin(m_size, qint64(firstRow + visible) * kBytesPerRow);
    m_file->seek(visStart);
    const QByteArray data = m_file->read(int(visEnd - visStart));

    // 收集与可见区相交的高亮，做一次逐字节着色表（可见区 ~2KB，开销可忽略）
    const int visBytes = int(visEnd - visStart);
    std::vector<signed char> clsMap(size_t(visBytes), -1);
    for (const Range &r : m_ranges)
    {
        if (r.start + r.len <= visStart)
            continue;
        if (r.start >= visEnd)
            break;
        if ((r.cls == 0 && !(m_filter & 1)) || (r.cls == 1 && !(m_filter & 2)) ||
            (r.cls == 2 && !(m_filter & 4)))
            continue;
        const qint64 s = qMax<qint64>(r.start, visStart);
        const qint64 e = qMin<qint64>(r.start + r.len, visEnd);
        for (qint64 i = s; i < e; ++i)
            clsMap[size_t(i - visStart)] = (signed char)r.cls;
    }

    for (int row = firstRow; row < qMin(firstRow + visible, totalRows); ++row)
    {
        const int y = row * m_rowH - sb->value();
        const qint64 off = qint64(row) * kBytesPerRow;
        // 偏移列
        p.setPen(t.textFaint);
        p.drawText(m_charW, y + fm.ascent() + 1,
                   QString::asprintf("%08llX", (unsigned long long)off));

        for (int i = 0; i < kBytesPerRow; ++i)
        {
            const qint64 bOff = off + i;
            if (bOff >= m_size)
                break;
            const int idx = int(bOff - visStart);
            const signed char cls = idx < visBytes ? clsMap[size_t(idx)] : (signed char)-1;
            const bool selected =
                m_selLen > 0 && bOff >= m_selStart && bOff < m_selStart + m_selLen;
            const bool isCursor = bOff == m_cursor;

            // 背景（异常 > 选中 > A/B 软色，异常最显眼）
            QColor bg;
            if (cls == 2)
                bg = QColor(t.danger.red(), t.danger.green(), t.danger.blue(), 52);
            else if (cls == 0)
                bg = QColor(t.accent.red(), t.accent.green(), t.accent.blue(), 42);
            else if (cls == 1)
                bg = QColor(t.primary.red(), t.primary.green(), t.primary.blue(), 36);
            if (selected)
                bg = t.selection;
            if (bg.isValid())
            {
                p.fillRect(m_hexX + i * 3 * m_charW, y, 3 * m_charW - 1, m_rowH - 1, bg);
                p.fillRect(m_asciiX + i * m_charW, y, m_charW, m_rowH - 1, bg);
            }
            if (isCursor)
            {
                p.setPen(QPen(t.accent, 1));
                p.setBrush(Qt::NoBrush);
                p.drawRect(m_hexX + i * 3 * m_charW - 1, y - 1, 3 * m_charW, m_rowH);
            }

            const uchar b = idx < data.size() ? uchar(data.at(idx)) : uchar(0);
            p.setPen(selected ? QColor(t.selectionText)
                              : (cls == 2 ? QColor(t.danger) : QColor(t.text)));
            p.drawText(m_hexX + i * 3 * m_charW, y + fm.ascent() + 1, QString::asprintf("%02X", b));
            const QChar ch = b >= 0x20 && b < 0x7F ? QChar(b) : QChar(0xB7);
            p.drawText(m_asciiX + i * m_charW, y + fm.ascent() + 1, QString(ch));
        }
    }

    // 列分隔发丝线（平移坐标系内画，x 随横向滚动走）
    p.setPen(QColor(t.border));
    p.drawLine(m_offsetW + m_charW / 2, 0, m_offsetW + m_charW / 2, viewport()->height());
    p.drawLine(m_asciiX - m_charW / 2, 0, m_asciiX - m_charW / 2, viewport()->height());
}
