# PasteOrbit

[English](README.md)

<img width="358" alt="贴环剪切板历史" src=".github/screenshots/history-zh-CN.png" />


PasteOrbit 是一款基于 Qt Widgets 的桌面剪切板历史工具，提供 Windows 版本及初步的 macOS 适配。

## 功能

- 保存文本、富文本、图片和文件记录。
- 在当前输入位置附近显示剪切板历史面板。
- 支持按内容类型、自定义分组和来源应用筛选，并支持全文搜索。
- 类型和分组按钮自动换行，“全部”显示在首项。
- 来源应用菜单采用两列布局。
- 显示纯文本、Markdown、HTML、RTF 等文本格式标签。
- 支持识别网页链接和路径，分别通过浏览器或文件管理器打开。
- 支持原始内容、纯文本和文件形式的粘贴。
- 支持文本、图片和文件记录预览。
- 在预览中编辑文本，选择「完成编辑」保存，或选择「取消编辑」放弃本次修改。
- 在历史卡片和预览窗口中查看表格，并将识别出的表格导出为 CSV 或 TSV。
- 在「设置 → 常规」中关闭「粘贴后将条目移到最前」，可保持原有排序。该选项默认开启。
- 支持记录置顶、删除和按当前列表清除未置顶记录。
- 支持数字键快速粘贴当前列表中的记录。
- 支持保存文本和图片记录为文件。
- 支持排除指定应用的剪切板记录。
- 托盘菜单可暂停剪贴板监听 10 分钟，显示暂停状态，也可提前恢复监听。
- 支持本地加密备份导出与恢复。
- 支持可选的局域网与 iOS 同步（手机扫码打开远程剪贴板网页，或配合快捷指令双向收发）。
- 支持检查更新、下载安装包并覆盖升级。
- 支持中英文界面、浅色和深色主题。
- 默认采用紧凑布局，并支持自定义快捷键、保留天数和记录数量上限。

选中历史记录后，默认使用 `Enter` 粘贴、`Shift+Enter` 粘贴为纯文本、`Space` 切换预览、`Ctrl+O` 打开识别到的目标；存在多个目标时显示选择列表。

默认使用 `Ctrl+Shift+V` 打开面板。使用 `Alt+C` 依次复制选中的内容，再用 `Alt+V` 按先入先出顺序粘贴；最后一项发送成功后队列自动结束，普通复制不入队。
已有快捷键配置会保留；升级后如有按键占用，可在设置的快捷键页调整。macOS 对应使用 Command 和 Option 键。

## 编辑历史记录

选中记录，按 **Space** 打开预览，再点击「编辑」。选择「完成编辑」会更新原记录并返回预览，不会自动粘贴。需要粘贴时，点击「粘贴」。关闭预览或切换记录会丢弃未保存的修改。

- **Markdown** 保留源码，保存后重新渲染。
- **独立 HTML 表格** 用 Tab 分列，换行分行。各行列数应一致，保存后可继续预览表格。
- **HTML 和 RTF** 修改后按纯文本保存，原样式和内嵌图片不会保留。想保留原记录时，请选择「取消编辑」。

## 局域网与 iOS 同步

在「设置 → 隐私 → 局域网与 iOS 同步」中开启后，PasteOrbit 会在本机局域网启动轻量 HTTP 服务（默认端口 `48764`，仅接受私有局域网 IPv4 并校验随机 64 位密钥；默认关闭）。

### 网页方式（推荐，零配置）

1. 确保 iPhone 与电脑连接同一 Wi-Fi，用 iPhone 相机扫描设置页中的「网页二维码」在 Safari 中打开。
2. 在 Safari 底部点击「**共享**」按钮，再选择「**添加到主屏幕**」，以后像普通 App 一样一点即开。公司电脑和家里电脑可分别添加为主屏幕图标。
3. **电脑 → 手机**：电脑正常复制后，网页每 3 秒自动静默刷新；支持关键词搜索、底部「加载更多」翻阅全部历史、点击复制文字、查看原图或下载图片/文件（在 iPhone 上长按图片可直接拷贝或存储到“照片”）。
4. **手机 → 电脑**：在网页上方粘贴文字（自动提交）或选择图片/文件，会同步写入电脑当前剪贴板及历史记录。

如果 Windows 防火墙拦截了手机访问，请在「Windows 安全中心 → 防火墙和网络保护 → 允许应用通过防火墙」放行 `PasteOrbit.exe` 的专用网络入站，或在管理员 PowerShell 中放行专用网络 TCP `48764` 端口。

### 快捷指令方式（可选）

适合在系统共享表单、桌面小组件或「轻点背面」一键收发，并支持按当前 Wi-Fi 自动切换多台电脑：

1. **在 Mac 上签名模板**：仓库 `Scripts/ios-shortcuts/` 已内置 3 个模板（`PasteOrbitPair.plist`、`发到贴环.plist`、`从贴环拉取.plist`）。将该目录复制到 Mac，运行 `SignOnMac.command`（或在终端执行 `zsh SignOnMac.command`），会在 `signed/` 目录生成已签名的 3 个 `.shortcut` 文件。
2. **导入到 iPhone**：将 `signed/` 里的 3 个 `.shortcut` 文件 AirDrop 到 iPhone。如果一次选中多个文件发送，iOS 会先存到「文件」App 的「下载」目录，打开「文件 → 下载」逐个点开并选择「**添加快捷指令**」（保持名称为 `PasteOrbitPair`、`发到贴环`、`从贴环拉取`）。
3. **扫码配对电脑**：在电脑端「设置 → 隐私 → 局域网与 iOS 同步」切换到「**快捷指令配对码**」，用 iPhone 相机扫码并运行 `PasteOrbitPair`，会将当前 Wi-Fi 与该电脑的地址、密钥保存到 iCloud 云盘 `Shortcuts/PasteOrbit.json`。公司电脑和家里电脑分别在各自 Wi-Fi 下扫一次，之后会自动按 Wi-Fi 切换。
4. **日常使用**：
   - **发送照片/PDF/文件到电脑**：在「照片」「文件」或微信文档「用其他应用打开」中，通过系统共享菜单选择「**发到贴环**」。
   - **发送文字/链接到电脑**：先复制内容（如微信聊天消息），再直接运行「**发到贴环**」（可将快捷指令放到桌面、控制中心或设置「辅助功能 → 触控 → 轻点背面」触发）。
   - **从电脑拉取**：直接运行「**从贴环拉取**」，即可将电脑最新一条剪贴板记录写入 iPhone 剪贴板。

> 如果没有 Mac 可用于签名，可直接使用网页方式，或点击设置页的「复制快捷指令配置」获取 `sendUrl`、`latestUrl` 与 `token`，在 iPhone「快捷指令」中手动创建「获取 URL 的内容」（`POST` 到 `sendUrl` 请求体选文件；`GET` `latestUrl` 后接「拷贝至剪贴板」，Header 添加 `Authorization: Bearer <token>`）。

### 多台电脑自动互联（Windows ↔ macOS）

同一局域网内多台安装 PasteOrbit 的电脑完成一次双向配对后，会自动互相推送剪贴板：

1. 在两台电脑的「设置 → 隐私 → 局域网与 iOS 同步」均开启开关。
2. 在电脑 A 点击「**复制电脑配对码**」，将配对码发到电脑 B 并复制。
3. 在电脑 B 点击「**配对电脑**」（自动预填剪贴板中的配对码）并确认，A、B 即完成双向配对并显示在「已配对电脑」列表中，可随时移除。
4. **自动发现与同步**：服务开启后通过局域网 UDP `48765` 端口广播设备 ID（不含密钥和剪贴板内容），路由器重启或 IP 变化后会自动更新已配对电脑地址；本机复制文本、图片或单个文件（≤ 20 MB）会自动异步推送到在线的已配对电脑，对端来源标记为 `<电脑名> (LAN)`，且不会触发循环同步。
5. 通过局域网收到的文件保存在缓存目录，可在设置页点击「**打开接收目录**」查看或清理（删除历史记录不会删除已落盘的文件）。

## 系统要求

- Windows 10 版本 1809 或更高版本。
- x64 处理器和操作系统。
- 安装版已包含运行所需组件，无需单独安装 .NET 或 Windows App Runtime。

## 从源码构建

- 使用 Visual Studio 2026 的“使用 C++ 的桌面开发”和 CMake 工具，Qt 6.11.1 MSVC x64（含 Qt Svg）安装在 `C:\Qt`；首次配置会下载固定版本的 Qlementine 1.5 开发版源码。
- 在 VS 中选择“文件 → 打开 → 文件夹”，打开项目根目录，选择 `windows-msvc` 配置和 `PasteOrbitNative` 启动目标，按 F5 调试。
- 命令行使用 `cmake --preset windows-msvc` 配置，使用 `cmake --build --preset windows-debug` 或 `windows-release` 构建。
- 配置后也可直接打开 `build\windows-msvc\PasteOrbitNative.slnx`，选择 Debug/Release、x64。
- 可运行程序及 Qt 依赖位于 `build\windows-msvc\bin\Debug` 或 `bin\Release`。
- `Scripts\Publish.ps1` 将运行依赖部署到 Release 输出目录，ZIP 输出到 `dist`。
- 使用 Inno Setup 6 编译 `Scripts\Installer.iss`，安装程序输出到 `dist`。
- 本机与 Windows CI 均使用 MSVC 与官方 Qt 6.11.1 构建发布，复用 `build/windows-msvc` 的 Release 输出目录。

源码位于 `src`：`app` 放入口、设置和本地化，`data` 放历史存储与模型，`services` 放备份与更新，`ui` 放窗口和卡片界面，`platform` 放数据保护、全局快捷键和目标窗口粘贴交互，`resources` 放图标、资源清单和中英文字符串。
平台实现分别位于 `src/platform/windows` 和 `src/platform/macos`。
`build/windows-msvc` 存放 CMake 生成的 Visual Studio 解决方案、项目文件和编译产物；这些文件不属于源码，也不需要提交。

## macOS 构建与使用

最低部署版本为 macOS 13，实机兼容性尚待验证。

### 安装与首次打开

1. 从 [Releases](https://github.com/ShrlAlgo/PasteOrbit/releases) 下载对应芯片的 DMG。Apple Silicon 选 **arm64**，Intel 选 **x86_64**。
2. 打开 DMG，将左侧的 PasteOrbit 拖到右侧的 Applications 文件夹。复制完成后，推出磁盘映像，从「应用程序」启动贴环。
3. 当前安装包使用临时签名，未经 Apple 公证。若首次打开时系统提示无法验证开发者，请先确认下载来源可信且文件未被篡改，再按 [Apple 官方说明](https://support.apple.com/zh-cn/102445) 前往「系统设置 → 隐私与安全性」，点击「仍要打开」。

首次打开与自动粘贴是两项独立授权。需要自动粘贴时，在「系统设置 → 隐私与安全性 → 辅助功能」中允许贴环。未授权时仍可按 **⌘V** 手动粘贴。

### 从源码构建

在 Mac 上安装 Xcode Command Line Tools、CMake、Ninja 和 Qt 6.11.1（含 Qt Svg），然后运行：

```sh
cmake --preset macos -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.1/macos"
cmake --build --preset macos-release
ctest --test-dir build/macos --output-on-failure
open build/macos/bin/Release/PasteOrbit.app
```

`CMAKE_PREFIX_PATH` 指向实际 Qt 安装目录。
Apple Silicon 和 Intel 默认按当前机器架构构建，不能用 Windows Qt 或 MSVC 生成 Mac 应用。
自检覆盖系统密钥加解密、篡改拒绝、历史存储及备份恢复，测试文件位于构建目录的临时子目录。

默认全局快捷键是 Command+Shift+V，设置中的 `Ctrl` 表示 Command（Qt 的 macOS 映射）。
macOS 面板使用普通激活交互，不提供 Win+V 接管和管理员运行选项。
剪贴板来源按复制时的前台应用尽力识别，后台应用写入剪贴板时可能不准确。
登录启动通过当前用户的 LaunchAgent 配置，启用后在下次登录时生效。
更新提示打开版本下载页，不运行 Windows 安装器。

分发前运行 `macdeployqt build/macos/bin/Release/PasteOrbit.app -always-overwrite -codesign=-`，将 Qt 运行库放入应用包。
仓库的 macOS 工作流分别构建 Apple Silicon 和 Intel DMG，支持手动运行及版本标签触发，并将产物附加到对应版本的 Release。

## GitHub Actions

- 普通构建工作流仅支持在 GitHub Actions 页面手动运行。
- 推送 `v<主版本>.<次版本>.<补丁版本>` 标签会构建安装包和 ZIP，并根据当前标签与上一个标签之间的提交生成发布说明。

## 数据与隐私

- 剪切板历史和应用设置保存在本机。
- 文件记录保存文件或文件夹路径，不复制原文件内容。
- 应用支持排除密码管理器、远程桌面客户端等指定应用。
- Windows 使用 DPAPI 保护正文和备份密钥；macOS 使用系统钥匙串保存 AES/HMAC 密钥。
- 当前备份绑定系统用户密钥，不能在 Windows 与 macOS 之间直接迁移。
- 文本格式标签随记录保存，旧记录首次显示时补算并缓存。
- 支持的旧版历史数据库会在启动时自动升级，旧备份在恢复时自动升级。
- 旧版程序不能直接打开升级后的数据库；如需回退，请保留升级前导出的备份。

## 许可证

PasteOrbit 采用 [Apache License 2.0](LICENSE.txt) 许可证。
第三方依赖遵循各自的许可证。
