#include "core/singleinstance.h"

#include <QCoreApplication>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>

namespace
{

// Local\ 前缀 = 只在当前登录会话内有效，多用户 / 远程桌面互不干扰
constexpr wchar_t kMutexName[] = L"Local\\ImgLooking.SingleInstance.v1";
constexpr wchar_t kWindowClass[] = L"ImgLooking.IpcWindow.v1";
// WM_COPYDATA 的 dwData 校验值，防止别的程序误发
constexpr ULONG_PTR kCopyDataMagic = 0x494D474C; // 'IMGL'

HANDLE g_mutex = nullptr;
HWND g_window = nullptr;
std::function<void(const QString &)> g_callback;

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_COPYDATA:
    {
        auto *cds = reinterpret_cast<COPYDATASTRUCT *>(lParam);
        if (!cds || cds->dwData != kCopyDataMagic || !cds->lpData || cds->cbData < sizeof(wchar_t))
            return FALSE;
        const QString path = QString::fromWCharArray(static_cast<const wchar_t *>(cds->lpData));
        // 立刻返回，让转发方进程安心退出；真正的加载排到事件循环里做
        if (g_callback)
        {
            const auto cb = g_callback;
            QTimer::singleShot(0, qApp, [cb, path]() { cb(path); });
        }
        return TRUE;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace
#endif

namespace singleInstance
{

bool acquire()
{
#ifdef Q_OS_WIN
    if (g_mutex)
        return true;
    g_mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!g_mutex)
        return true; // 创建失败（极端情况）：按独占处理，别让软件打不开
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(g_mutex);
        g_mutex = nullptr;
        return false;
    }
    return true;
#else
    return true;
#endif
}

void installReceiver(const std::function<void(const QString &)> &onPath)
{
#ifdef Q_OS_WIN
    g_callback = onPath;
    if (g_window)
        return;
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc); // 重复注册返回 0，无害
    // HWND_MESSAGE：消息专用窗口，不出现在任务栏 / Alt+Tab
    g_window = CreateWindowExW(0, kWindowClass, L"ImgLooking IPC", 0, 0, 0, 0, 0, HWND_MESSAGE,
                               nullptr, inst, nullptr);
#else
    Q_UNUSED(onPath);
#endif
}

bool forward(const QString &path)
{
#ifdef Q_OS_WIN
    // 载荷用 UTF-16（含结尾 0），跨进程后原样还原，不受本地代码页影响
    QByteArray payload(reinterpret_cast<const char *>(path.utf16()),
                       int((path.size() + 1) * sizeof(QChar)));
    COPYDATASTRUCT cds = {};
    cds.dwData = kCopyDataMagic;
    cds.cbData = DWORD(payload.size());
    cds.lpData = payload.data();

    // 对端可能刚启动、消息窗口还没建好：最多等 2.5 秒
    for (int i = 0; i < 25; ++i)
    {
        HWND target = FindWindowExW(HWND_MESSAGE, nullptr, kWindowClass, nullptr);
        if (target)
        {
            if (SendMessageW(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds)))
                return true;
        }
        Sleep(100);
    }
    return false;
#else
    Q_UNUSED(path);
    return false;
#endif
}

void release()
{
#ifdef Q_OS_WIN
    g_callback = nullptr;
    if (g_window)
    {
        DestroyWindow(g_window);
        g_window = nullptr;
    }
    if (g_mutex)
    {
        ReleaseMutex(g_mutex);
        CloseHandle(g_mutex);
        g_mutex = nullptr;
    }
#endif
}

} // namespace singleInstance
