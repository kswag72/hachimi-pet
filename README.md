# Hachimi Deskpet (Win32 C)

极致轻量化的纯 Win32 C 哈基米像素猫桌面宠物，参考 [Miaoshroom/hachimi-deskpet](https://github.com/Miaoshroom/hachimi-deskpet) 的核心风格与状态机，去掉额度面板、上下文监控与 `agy` CLI 依赖，并通过 Antigravity 生命周期 Hook 同步 **Windows 本地 + WSL2 + SSH 远程 Linux** 状态。

## 特性概览

- **零 CRT 纯 Win32 C 原生编译（`/NODEFAULTLIB`）**：无 `VCRUNTIME140.dll` / UCRT、无 Electron / Qt / .NET / WebView2 / `gdiplus.dll` / Python 运行时依赖。
  - `hachimi-deskpet.exe`：**36.5 KB**（`37,376 B`），Private Bytes ≈ 2.7 MB，待机/隐藏 CPU ≈ 0%。
  - `hachimi-hook.exe`：**5.5 KB**（`5,632 B`），仅依赖 `WS2_32.dll` + `KERNEL32.dll`，`/SUBSYSTEM:WINDOWS`，无黑框闪现，150 ms 超时静默 fail-open。
- **像素级无损烘焙**：`tools/bake_assets.py` 拉取并校验 5 张动态 WebP（2×2 精确像素网格、二值 Alpha），对齐脚底锚点至 `132×140` 舞台 `(64, 140)`，无损降采样至 `66×70` 调色板索引池，将调色板 + 帧表 + 像素池打包为单个 Windows 原生 **LZMS** 压缩块（`382,656 B → 11,932 B`，压缩率 `3.1%`）编入 `src/pet_assets.h`；启动时动态加载 `cabinet.dll` 单次解压后立即 `FreeLibrary`。
- **高分屏锐利与零抢焦点**：`PER_MONITOR_AWARE_V2` + 预乘 BGRA `CreateDIBSection` + 最近邻缩放 + `UpdateLayeredWindow`，`WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW`，`WM_MOUSEACTIVATE -> MA_NOACTIVATE`。
- **交互**：
  - 左键拖动（≥ 5px）：移动并保存位置至 `hachimi-deskpet.ini`
  - 左键短按：脚底锚点 `0.26s` 5 关键帧 Q 弹压扁回弹动画（仅动画期间启用 60Hz 定时器）
  - 鼠标悬停：原生 `TOOLTIPS_CLASS` 来源小气泡（如 `打字中 · win, wsl:Ubuntu, ssh:thinkbook`）
  - 系统托盘左键：切换显示 / 隐藏（隐藏时 `KillTimer` 彻底零唤醒）
  - 右键 / 托盘菜单：状态摘要、显隐、始终置顶、鼠标穿透、5 档脚底锚点缩放、5 态预览/恢复自动、开机自启、退出
  - 注：已按使用体验移除双击隐藏功能，避免连续点击撸猫误触隐藏。
- **状态机与聚合**：按 `(source, conversationId)` 复合键聚合 `SessionStart` / `PreInvocation` / `PreToolUse` / `Stop`，优先级 `typing > thinking > happy (6s) > idle / sleeping (300s)`，超时会话自动清理（`180s`）。

## 目录结构

```text
.
├── build.ps1                 # 一键拉取素材、烘焙 pet_assets.h、MSVC 编译
├── src/
│   ├── hachimi-deskpet.c     # 桌宠本体（Win32 + Winsock2）
│   ├── hachimi-hook.c        # Windows 静默 Hook 客户端
│   └── hachimi-deskpet.rc    # 应用与托盘图标资源
├── tools/
│   └── bake_assets.py        # 构建期素材烘焙与 LZSS 压缩脚本（Python + Pillow）
├── plugin/
│   ├── plugin.json           # Antigravity 插件清单
│   ├── hooks.win.json        # Windows 端 hooks.json 模板
│   ├── hooks.linux.json      # Linux/WSL2 端 hooks.json 模板
│   ├── hachimi-hook.sh       # 零依赖 Linux/WSL2 Hook 转发脚本（LF）
│   └── assets/logo.png       # 插件卡片图标
└── scripts/
    ├── install-local.ps1     # 部署到 Windows 本地与 WSL2 Ubuntu
    └── deploy-remote.ps1     # 一键部署到 SSH 远程 Linux 主机
```

## 构建与部署

### 1. 构建

需要 MSVC 2022（BuildTools / VS）与 Windows SDK `10.0.22621.0`，以及装有 Pillow 的 Python（默认 `C:\Python313\python.exe`）。

```powershell
.\build.ps1
# 已烘焙过 pet_assets.h 时可跳过素材处理：
.\build.ps1 -SkipBake
```

### 2. 部署本地（Windows + WSL2 Ubuntu）

```powershell
.\scripts\install-local.ps1
# 指定 WSL 发行版或跳过 WSL：
.\scripts\install-local.ps1 -WslDistro Ubuntu
.\scripts\install-local.ps1 -SkipWsl
```

插件会安装到：
- Windows：`%USERPROFILE%\.gemini\config\plugins\hachimi-deskpet\`
- WSL2：`~/.gemini/config/plugins/hachimi-deskpet/`（依赖 `.wslconfig` 的 `networkingMode=mirrored` 直连 `127.0.0.1:47832`）

### 3. 部署 SSH 远程 Linux 主机

```powershell
.\scripts\deploy-remote.ps1 <ssh-host>
# 如需同时向 ~/.ssh/config 写入 RemoteForward 配置，可显式加上：
.\scripts\deploy-remote.ps1 <ssh-host> -ConfigureSshConfig
```

对应的 `~/.ssh/config` 转发配置：

```sshconfig
Host <ssh-host>
    RemoteForward 127.0.0.1:47832 127.0.0.1:47832
    ExitOnForwardFailure no
```

## 运行与配置（`hachimi-deskpet.ini`）

在 `hachimi-deskpet.exe` 同目录下自动读写 `hachimi-deskpet.ini`：

```ini
[Settings]
X=2388
Y=1220
Scale=1.00
AlwaysOnTop=1
ClickThrough=0
Port=47832
IdleToSleepTimeout=300
StaleSessionTimeout=180
```

- 环境变量 `HACHIMI_PORT` 可覆盖监听端口；Hook 客户端还支持 `HACHIMI_HOST`、`HACHIMI_PORT`、`HACHIMI_SRC`。
- 内置 `GET http://127.0.0.1:47832/status` 接口用于查看当前状态、会话数、来源与可见性。
- 实际运行部署目录：`C:\Users\Administrator\hachimi-deskpet-win`（已配置 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\HachimiDeskpet` 开机自启）。

## 素材与参考致谢

- 核心设计与状态机参考：[Miaoshroom/hachimi-deskpet](https://github.com/Miaoshroom/hachimi-deskpet)
- 透明动态 WebP 素材来源：[Miaoshroom/hachimi-cats](https://github.com/Miaoshroom/hachimi-cats)（`01_idle.webp` ~ `05_sleeping.webp`；本仓库通过 `.gitignore` 排除原始动画文件，构建时由 `build.ps1` 按需拉取，版权归原作者所有）
