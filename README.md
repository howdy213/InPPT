# InPPT

一个轻量级的 Windows 后台守护程序：监控 `wpp.exe`（WPS 演示）的运行状态，在其启动时自动拉起同目录下的 `Inkeys.exe`，在其退出时自动关闭 `Inkeys.exe`。

主要用于将 Inkeys 的生命周期绑定到 WPS 演示，实现"用 WPS 时它也在、不用时它就不占资源"的自动化联动。

## 工作原理

程序以 2 秒为周期轮询 `wpp.exe` 进程是否存在，通过状态变化触发动作。

- **启动侧**：使用 `CreateProcessW` 以 `Inkeys.exe` 所在目录作为工作目录启动，保证其相对路径资源可正常读取。
- **关闭侧**：先枚举该进程的所有**可见窗口**并投递 `WM_CLOSE`，等待最多 3 秒；若进程仍未退出，则调用 `TerminateProcess` 强制结束。

## 单实例保护

程序启动时会创建一个命名互斥锁（`Local\\InkeysWatcher_SingleInstance_Mutex`）。若检测到已有实例在运行，会弹出提示框：

| 按钮           | 行为                                                         |
| -------------- | ------------------------------------------------------------ |
| 确定（OK）     | 终止已存在的所有同名实例，然后退出本次启动。最终不保留任何实例。 |
| 取消（Cancel） | 不做任何操作，直接退出本次启动，保留已存在的实例。           |

## 目录结构

```
<任意目录>\
├── InPPT.exe      ← 本守护程序（编译产物）
└── Inkeys.exe     ← 被联动的目标程序（需与 InPPT.exe 同目录）
```

## 编译

使用 MSVC（Visual Studio 2019/2022 的 **x64 Native Tools Command Prompt**）：

```bat
cl /nologo /EHsc /std:c++17 /DUNICODE /D_UNICODE /O2 /MT /utf-8 InPPT.cpp /link /SUBSYSTEM:WINDOWS user32.lib
```

## 注意事项

- `TerminateProcess` 会丢失未保存数据：强制结束是最后手段，正常情况下 `WM_CLOSE` 已给足 3 秒优雅退出时间。
- 程序以**当前用户身份**运行，关闭进程时只能作用于同一用户会话内的实例。