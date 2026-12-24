#pragma once

#include <QHash>
#include <QImage>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "core/urlshare/shareservice.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class QFrame;
class QTimer;
class RemoteLoader;
class UrlRowWidget;

// 右侧工具面板的「图片 URL」页：
// - 粘贴 URL 加载图片（可取消、进度、失败重试）
// - 把当前/选中的图片生成本机分享链接（生成、复制、撤销、重新生成、移除）
// - 列表行、链接详情、空状态、行内确认条，全部状态只在这里与 ShareService 之间流转。
class UrlPanel : public QWidget
{
    Q_OBJECT

public:
    explicit UrlPanel(QWidget *parent = nullptr);
    ~UrlPanel() override;

    // 菜单/页签激活：确保本机分享服务已启动、刷新并（可选）聚焦 URL 输入框
    void activate(bool focusInput = true);
    // 切走页签 / 隐藏工具面板时调用：没有有效链接就自动停用服务
    void deactivate();
    // 主窗口当前图变化（加载成功/关闭/失败清空）时调用
    void setCurrentImage(const QString &path, const QString &displayName, const QImage &thumb,
                         int width, int height, qint64 bytes);
    // 设置页改动后调用
    void refreshFromSettings();
    // 主窗口当前文件夹上下文（根路径 + 相对路径清单），供「整个文件夹」分享使用
    void setFolderContext(const QString &rootPath, const QStringList &relPaths);

    // 测试与外部查询用
    QStringList rowKeys() const;
    // 当前模式对应的目录页地址：直链模式 {base}/，查看模式 /f/<token>/
    QString folderIndexUrl() const;

signals:
    void openLocalImageRequested(const QString &path);
    void openImageFileRequested();
    void viewTempImageRequested(const QString &path, const QString &label);
    void forgetTempImageRequested(const QString &path);
    void settingsRequested();
    void statusMessage(const QString &text);

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct RemoteItem
    {
        quint64 token = 0;
        QString url; // 规整后的原始地址
        QString normalized;
        QString name;     // 建议文件名
        QString tempPath; // 成功后的临时文件
        QString mime;
        QImage thumb;
        int width = 0;
        int height = 0;
        qint64 bytes = 0;
        int load = 0;      // 0=加载中 1=已加载 2=失败
        int progress = -1; // 0..100，-1 表示总长未知
        qint64 got = 0;
        qint64 total = 0;
        QString error;
        QString errorCategory;
        int httpStatus = 0;
        QString startedFromPath; // 发起加载时主视图的当前图
        RemoteLoader *loader = nullptr;
    };

    struct Job
    {
        quint64 seq = 0;
        bool wasRegen = false;
        bool stripMeta = false;
        QTimer *timer = nullptr;
    };

    struct Failure
    {
        QString message;
        bool needsSettings = false;
        bool wasRegen = false;
    };

    struct Confirm
    {
        int type = 0; // 1=首次公开提示 2=GPS 警告 3=重新生成 4=撤销 5=移除
        QString text;
        QString a;
        QString b;
        QString c;
        bool showNoRemind = false;
        bool noRemindChecked = false;
    };

    // 一行列表的展示模型。新版把原来的「状态胶囊 + 辅助行」合并成一条
    // 带颜色的状态行（status），行内只保留一个主按钮。
    struct RowInfo
    {
        QString key;
        QString name;
        QImage thumb;
        QString badge; // 只有「当前」(强调) 与「历史」(中性)
        bool badgeAccent = false;
        QString meta;       // 第二行：尺寸 / 大小 / 来源
        QString status;     // 第三行：状态 / 倒计时 / 错误
        QString statusTip;  // 状态悬停提示；为空时回退到 status
        int statusTone = 0; // 0 次要 1 正常(绿) 2 警告 3 危险 4 强调(进行中)
        QString aux;        // 状态行右侧文字按钮：去设置 / 在浏览器中打开
        int auxAction = 0;  // 1 去设置 2 浏览器打开
        bool progressVisible = false;
        bool progressIndeterminate = false;
        int progress = 0;
        QString primary;
        bool primaryEnabled = true;
        bool primaryAccent = false;
        QString primaryTip;
        bool mouseOpen = false;
        bool selected = false;
        bool showConfirm = false;
        QString confirmText;
        QString confirmA;
        QString confirmB;
        QString confirmC;
        bool showNoRemind = false;
        bool noRemindChecked = false;
        int confirmType = 0;
    };

    void buildUi();
    void rebuildRows();
    void applyRowInfo(const QString &key);
    void updateListGeometry();
    RowInfo makeRowInfo(const QString &key) const;
    void updateDetail();
    void updateFolderCard();
    void updateServiceStatus();
    void setInputHint(const QString &text, int tone = 0); // 0 次要 1 成功 3 错误
    void selectRow(const QString &key);

    // 模型辅助
    QString canonicalPath(const QString &path) const;
    QString remoteKey(const RemoteItem *r) const;
    QString currentKey() const;
    RemoteItem *remoteByKey(const QString &key) const;
    RemoteItem *remoteByTempPath(const QString &path) const;
    RemoteItem *remoteByUrl(const QString &normalized) const;
    RemoteItem *remoteByToken(quint64 token) const;
    QStringList computeRowKeys();
    urlshare::ShareRecord *primaryRecord(const QString &key, qint64 now) const;
    bool hasActiveRecord(const QString &key, qint64 now) const;
    void pruneOrphans();
    void validateRemotes();
    bool resolveSource(const QString &key, QByteArray *bytes, QString *name, QImage *thumb,
                       int *width, int *height, QString *sourcePath, QString *sourceUrl,
                       QString *error) const;
    QString sessionLabel(const RemoteItem *r) const;

    // 交互
    void onInputChanged(const QString &text);
    void onLoadClicked();
    void startLoad(RemoteItem *r);
    void cancelLoad(RemoteItem *r);
    void onRemoteProgress(quint64 token, qint64 got, qint64 total);
    void onRemoteFinished(quint64 token, const QByteArray &bytes, const QString &mime,
                          const QString &finalUrl, const QString &name);
    void onRemoteFailed(quint64 token, const QString &message, const QString &category,
                        int httpStatus);
    void onPrimary(const QString &key);
    void onMore(const QString &key, const QPoint &globalPos);
    void onConfirm(const QString &key, int which);
    void onAux(const QString &key);
    void onSelect(const QString &key);
    void onOpenRow(const QString &key);
    void onDetailCopy();
    void onDetailRevoke();
    void onDetailRegen();
    void onFolderGenerate();
    void onFolderCopy();
    void onFolderRevoke();
    void onFolderIndex();
    void onRecordsChanged();

    // regenConfirmed：已确认「重新生成」；publicConfirmed：已确认首次公开提示。
    // 两个确认语义独立：首次确认之后仍可能要继续走「重新生成」「定位信息」确认，
    // 不能共用一个 confirmed 标志。
    void startGenerate(const QString &key, bool regenConfirmed = false,
                       bool publicConfirmed = false);
    void doGenerateNow(const QString &key);
    void cancelGenerate(const QString &key);
    void finishGenerateFailure(const QString &key, const QString &message, bool needsSettings,
                               bool wasRegen);
    void requestRevoke(const QString &key);
    void requestRemove(const QString &key);
    void removeRow(const QString &key, bool confirmed);
    void askConfirm(const QString &key, int type, const QString &text, const QString &a,
                    const QString &b, const QString &c = QString(), bool showNoRemind = false);
    void clearConfirm(const QString &key);
    void setNoRemind(const QString &key, bool on);
    void copyLink(const QString &key);
    void applyServiceError(const QString &key, const QString &message, bool needsSettings,
                           bool wasRegen);
    void expireSelectionIfNeeded();

    // 数据
    QString m_currentPath;
    QString m_currentName;
    QImage m_currentThumb;
    int m_currentW = 0;
    int m_currentH = 0;
    qint64 m_currentBytes = 0;
    QString m_folderRoot;         // 当前文件夹分享根路径
    QStringList m_folderRelPaths; // 相对 m_folderRoot 的图片路径（'/' 分隔）

    QVector<RemoteItem *> m_remotes; // 新 → 旧
    QHash<QString, Job *> m_jobs;
    QHash<QString, Failure *> m_failures;
    QHash<QString, Confirm *> m_confirms;
    QHash<QString, int> m_gpsDecision; // 1=移除后生成 2=仍然生成
    QHash<QString, bool> m_forceRegenConfirmed;
    QString m_selectedKey;
    QString m_copiedKey;
    qint64 m_copiedUntil = 0;
    quint64 m_seq = 0;

    // 控件
    QLabel *m_serviceStatus = nullptr;
    QPushButton *m_settingsBtn = nullptr;
    QLineEdit *m_input = nullptr;
    QPushButton *m_loadBtn = nullptr;
    QLabel *m_inputHint = nullptr;
    QFrame *m_folderCard = nullptr;
    QLabel *m_folderTitle = nullptr;
    QLabel *m_folderMeta = nullptr;
    QLineEdit *m_folderUrl = nullptr;
    QPushButton *m_folderCopyBtn = nullptr;
    QPushButton *m_folderGenBtn = nullptr;
    QPushButton *m_folderRevokeBtn = nullptr;
    QPushButton *m_folderIndexBtn = nullptr;
    QLabel *m_folderHint = nullptr;
    QLabel *m_listTitle = nullptr;
    QLabel *m_listCount = nullptr;
    QScrollArea *m_scroll = nullptr;
    QFrame *m_listHost = nullptr;
    QVBoxLayout *m_listLayout = nullptr;
    QFrame *m_emptyState = nullptr;
    QPushButton *m_emptyOpenBtn = nullptr;
    QFrame *m_detail = nullptr;
    QLineEdit *m_detailUrl = nullptr;
    QPushButton *m_detailCopy = nullptr;
    QLabel *m_detailMeta = nullptr;
    QPushButton *m_detailRevoke = nullptr;
    QPushButton *m_detailRegen = nullptr;

    QHash<QString, UrlRowWidget *> m_rows;
    QStringList m_rowOrder;
    bool m_activated = false;

    friend class UrlRowWidget;
};
