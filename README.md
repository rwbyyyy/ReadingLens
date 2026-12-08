# ReadingLens · 阅读放大镜

为看不清小字、又无法调整软件界面大小的人设计的 Windows 横向放大镜。把鼠标指向想看的文字，按住滚轮，放大条会跟着当前行移动。靠近屏幕底部时，放大条会自动移到上方。

**[下载 Windows x64 免安装版](https://github.com/rwbyyyy/ReadingLens/releases/latest/download/ReadingLens-x64.zip)** · [查看全部版本](https://github.com/rwbyyyy/ReadingLens/releases)

## 使用

适用于 Windows 10 1703 及以上版本和 Windows 11 的 64 位电脑。解压后运行「阅读放大镜.exe」，首次打开点击「保存设置」。可以先打开随附的「模拟表格.html」练习阅读数字和单位。

| 操作 | 功能 |
| --- | --- |
| 按住鼠标中键，松开 | 临时放大，松开收起 |
| F8 | 开启或关闭持续放大 |
| 持续放大时按 Ctrl 并滚动滚轮 | 调整倍率，范围 1.25～5 倍 |
| Esc | 收起放大条 |
| 右键托盘图标 | 设置、暂停、恢复或退出 |

默认放大 2 倍。设置里可调整宽度、高度、鼠标按键、固定位置和登录启动。需要使用原来的中键功能时，可从托盘暂停。放大条允许点击穿透，点击位置以实际指针为准。

## 本地运行

程序在内存中处理屏幕区域，离线运行，不保存屏幕图像。设置保存在 `%LOCALAPPDATA%\ReadingLens.ini`。受保护的窗口可能显示为空白。移动或删除程序前，请先关闭登录启动并从托盘退出。

## 从源码构建

安装 Visual Studio 2022 的「使用 C++ 的桌面开发」工作负载、Windows 11 SDK 和 CMake 3.22 或更高版本。在项目目录用 PowerShell 运行：

```powershell
.\build.ps1
```

脚本构建 x64 Release，运行按键与布局测试，并生成 `dist` 目录和 `ReadingLens-x64.zip`。在交互式 Windows 桌面运行 `.\build\Release\checks.exe --hold` 可测试模拟移动时的放大条刷新与松开隐藏。
