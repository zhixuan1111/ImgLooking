#pragma once

#include <QString>
#include <functional>

// 全局单实例：同一登录会话里只跑一个 ImgLooking。
//
// 后启动的进程把「要打开什么」转发给已在运行的窗口，然后立即退出，
// 由已有窗口完成激活与加载。实现走 Win32（命名互斥量 + 隐藏的消息窗口 +
// WM_COPYDATA），不引入 QtNetwork，dist 里不会多出 DLL。
//
// 需要刻意多开时，命令行带 --new-instance 跳过这套判定（见 main.cpp）。
namespace singleInstance
{

// 尝试成为唯一实例：true = 本进程是第一个（已持有会话级锁）；
// false = 本会话已有实例在跑。锁失败时按“独占”处理（宁可多开也别打不开）。
bool acquire();

// 首个实例：注册接收通道。onPath 在 GUI 线程异步执行（不会卡住转发方）；
// path 为空串表示“只请求激活窗口”。
void installReceiver(const std::function<void(const QString &)> &onPath);

// 后续实例：把打开请求交给已有实例。会短暂重试以等待对端窗口就绪；
// 成功（对端已接收）返回 true。
bool forward(const QString &path);

// 释放互斥量与消息窗口（进程退出时系统会自动回收，这里供测试显式调用）
void release();

} // namespace singleInstance
