#pragma once

#include "ui/dialogs/framelessdialog.h"

#include <QElapsedTimer>
#include <QVector>

#include "core/lanshare/discovery.h"

namespace lanshare
{
struct IncomingFile;
}

class QFrame;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTimer;
class ToggleSwitch;

// ---------------------------------------------------------------------------
// 局域网传图面板（非模态）：
//   页签  「双端互传」/「扫码传图」
//   双端互传页（两台电脑都安装 ImgLooking）：顶部 允许接收（胶囊开关）· 保存位置（胶囊）+ 本机名 / IP；
//               左列 附近设备列表，右列 传输区（请求卡片 / 进度卡片 / 空态），
//               底部 发送当前图片 / 发送全部图片 / 发送文件…
//   扫码传图页：开关 + 二维码 + 网址 + 复制，手机/平板/电脑同局域网扫码上传
//
// 保存位置放在「允许接收」后面是有意的：这两件事同属"收"的范畴
// （收不收 + 收到哪），放在一起看比塞到底栏更好读，底栏也能只放发送动作。
// ---------------------------------------------------------------------------
class LanTransferDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit LanTransferDialog(QWidget *parent = nullptr);

    // 展示收到的传输请求（面板已打开时请求只走这里，不弹右下角提示条）
    // remainingMs >= 0 时接续提示条的剩余倒计时，不再从头计时
    void showRequest(const QString &token, const QString &peer,
                     const QVector<lanshare::IncomingFile> &files, qint64 total,
                     qint64 remainingMs = -1);
    // 同上，供右下角提示条「查看」跳转（只有文件名清单）
    void showRequestPending(const QString &token, const QString &peer, const QStringList &names,
                            qint64 total, qint64 remainingMs = -1);

    // 提示条「接收」直达：跳过请求卡片，直接进入接收进度
    void showReceiveProgress(const QString &token, const QString &peer, int fileCount,
                             qint64 total);

    // 主窗口当前打开的图片张数（决定「发送全部图片」是否可用）
    void setOpenImageCount(int count);

    // 预置待发送文件（「发送到局域网…」= 打开面板 + 预选当前图）
    void setPendingFiles(const QStringList &paths);

signals:
    void currentImageRequested(); // MainWindow 同步回填 setPendingFiles(当前图)
    void openImagesRequested();   // MainWindow 同步回填 setPendingFiles(全部打开的图)
    void notice(const QString &text, int timeoutMs); // 转发给主窗口状态栏

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void refreshDevices();
    void sendToCurrentDevice();
    void acceptRequest();
    void rejectRequest();
    void pickSaveDir();
    void addManualIp();

private:
    void showProgressCard(const QString &text, qint64 total);
    void showIdleCard();
    void setSaveDirLabel(const QString &dir);
    void updateSelfLabel();
    void updateWebPage();
    void updateProgressUi(qint64 done, qint64 total);

    // —— 页签 ——
    QTabWidget *m_tabs = nullptr;

    // —— 扫码传图页 ——
    ToggleSwitch *m_webToggle = nullptr;
    QLabel *m_webToggleLabel = nullptr;
    QLabel *m_qrLabel = nullptr;
    QLabel *m_webUrlLabel = nullptr;
    QLabel *m_webStatusLabel = nullptr;
    QPushButton *m_webCopyBtn = nullptr;
    QString m_lastWebUrl;

    // —— 顶部 ——
    ToggleSwitch *m_recvToggle = nullptr; // 允许接收（胶囊开关，自绘）
    QLabel *m_recvLabel = nullptr;        // 点文字也能切换开关
    QFrame *m_saveChip = nullptr;         // 保存位置胶囊（收起完整路径）
    QLabel *m_selfLabel = nullptr;

    // —— 左列 ——
    QListWidget *m_devices = nullptr;
    QLabel *m_deviceCount = nullptr;

    // —— 右列（三态）——
    QStackedWidget *m_stack = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QLabel *m_emptyHint = nullptr;
    QLabel *m_reqTitle = nullptr;
    QLabel *m_reqSummary = nullptr;
    QLabel *m_reqFiles = nullptr;
    QLabel *m_reqCountdown = nullptr;
    QLabel *m_progressText = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QLabel *m_progressPercent = nullptr;
    QLabel *m_progressSpeed = nullptr;
    QLabel *m_progressBytes = nullptr;

    // —— 底部 ——
    QPushButton *m_sendCurrent = nullptr;
    QPushButton *m_sendAll = nullptr;
    QPushButton *m_sendFiles = nullptr;
    QLabel *m_saveDirLabel = nullptr; // 胶囊里的目录名

    QTimer *m_countdown = nullptr;
    QTimer *m_selfTick = nullptr;                     // 2 秒刷新本机 IP（换网络后不用重启）
    int m_openImageCount = 0;                         // 主窗口打开的图片张数
    QString m_token;                                  // 当前请求凭据
    QStringList m_pending;                            // 待发送文件（发送入口预选）
    QStringList m_receivedNames;                      // 收到请求时存的文件名（展示用）
    QVector<lanshare::LanDiscovery::Device> m_manual; // 手动添加的设备
    qint64 m_pendingTotal = 0;
    qint64 m_left = 0;        // 请求倒计时剩余 ms
    int m_reqCount = 0;       // 当前传输的文件总数（展示）
    QString m_reqFileName;    // 当前传输的文件名（展示）
    bool m_receiving = false; // 进度卡片当前是接收还是发送
    QElapsedTimer m_speedClock;
    int m_speedFileIndex = -1; // 速度按"单个文件"计时：换文件即重置时钟
};
