# hachimi-pet

**中文** | [English](./README.en.md)

Windows 平台的哈基米像素猫桌面宠物，用纯 Win32 C 实现，支持 Windows 本地、WSL2 和 SSH 远程 Linux。

<p align="center">
  <img src="./assets/01_idle.gif" alt="发呆" width="110" />
  <img src="./assets/02_thinking.gif" alt="思考中" width="110" />
  <img src="./assets/03_typing.gif" alt="打字中" width="110" />
  <img src="./assets/04_happy.gif" alt="开心" width="110" />
  <img src="./assets/05_sleeping.gif" alt="睡觉" width="110" />
  <img src="./assets/06_picked.gif" alt="被拎起" width="110" />
  <img src="./assets/07_falling.gif" alt="下落缓冲" width="110" />
</p>


> [!TIP]
> ~~因为刷[视频](https://zh.wikipedia.org/wiki/%E6%8A%96%E9%9F%B3)看见[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)[心动](https://zh.wiktionary.org/wiki/%E5%BF%83%E5%8B%95)的[pet](https://en.wikipedia.org/wiki/Pet)[插件](https://github.com/Miaoshroom/hachimi-deskpet)却发现不支持[窗户](https://zh.wikipedia.org/wiki/Windows),于是出离[愤怒](https://zh.wikipedia.org/zh-cn/%E6%86%A4%E6%80%92),愤而使用[溜溜梅](https://zh.wikipedia.org/wiki/%E5%A4%A7%E5%9E%8B%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)在一[普朗克时间](https://zh.wikipedia.org/wiki/%E6%99%AE%E6%9C%97%E5%85%8B%E6%99%82%E9%96%93)内,通过[许愿](https://zh.wikipedia.org/zh-cn/Vibe_coding)在[搞完](https://zh.wikipedia.org/wiki/%E7%9D%BE%E4%B8%B8)爆炸之前操！。出一份离奇[大份](https://zh.wikipedia.org/wiki/%E7%B3%9E%E4%BE%BF)~~

## 状态说明

通过 Antigravity 的生命周期 Hook 驱动状态切换：

| 状态 | 触发条件 |
| :--- | :--- |
| 发呆 | 默认待命状态，或刚收到 `SessionStart` |
| 思考中 | 收到 `PreInvocation` |
| 打字中 | 收到 `PreToolUse` |
| 开心 | 收到 `Stop` 且 `terminationReason` 为 `NO_TOOL_CALL`，持续 6 秒 |
| 睡觉 | 超过 5 分钟无活动自动进入 |

多个会话同时运行时按 `打字 > 思考 > 开心 > 发呆 / 睡觉` 的优先级显示。动作之间默认保持至少 `650 ms`（`MinStateHoldMs`），防止短工具调用导致画面一闪而过；会话超过 3 分钟无更新会自动清理，避免 SSH 断网后状态卡住。

## 使用说明

- 左键轻点：播放 0.26 秒压扁回弹动画；睡觉状态下连续点击随机次数（3–7 次，间隔 `≤ 1.5 s`）可唤醒并弹一下。
- 左键拖动（拎起 / 抛掷 / 下落）：猫会平滑滑至以后脖颈对齐鼠标指针悬空晃腿（尖猫耳外翻、眼睛略微向下看、尾巴耷拉），并在落点显示自适应明暗背景的椭圆阴影/微光提示（亮背景用深色淡影，暗背景用浅薰衣草微光）。默认原地垂直拎起（水平偏移 `≤ 30 px` 且未解锁）松手会落回原位；横向拖出超过 `30 px` 解锁后，慢放原地四肢收缩缓冲落位不发生下漂，快速甩出则会带惯性滑行并在屏幕工作区边缘回弹；右键菜单勾选「重力落回底边」可改为抛物线掉到任务栏上方。
- 摸头（撸猫）与像素粒子：在猫头/上半身来回划动鼠标可短暂触发开心状态并冒出像素爱心；睡觉时会飘起 `z / Z`，进入开心状态会飘爱心，连点唤醒或长任务（默认 `≥ 60 s`，可通过 `LongTaskSec` 调整）结束时会蹦一下并飘出像素星星。
- 鼠标悬停：显示圆角状态胶囊（含状态色点、当前状态与活跃来源，例如 `打字中 · wsl:Ubuntu`），默认浅蓝灰底色，支持浅色 / 深色 / 跟随系统切换。
- 托盘图标左键：切换显示或隐藏（隐藏后停止动画定时器）。
- 右键菜单（桌宠或托盘均可打开，Win11 圆角两级清爽分组）：
  - 顶部显示当前状态与猫猫数量
  - 显示 / 隐藏、多猫模式（按活跃会话自动分身，最多 8 只，会话结束自动退场）
  - 「外观与物理」子菜单：始终置顶、鼠标穿透、重力落回底边、水平翻转、缩放倍率（`0.75×`–`2.0×`）、浅色主题 / 深色主题 / 跟随系统
  - 「状态预览」子菜单：手动预览 7 种状态 / 恢复自动
  - 开机自启（写入 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`）、退出

## 让 Agent 协助部署

在 Antigravity 或其他支持终端的 Agent 中直接发送：

```text
请参考 https://github.com/kswag72/hachimi-pet 中的 DEPLOY.md 帮我完成部署和验证。
```

> **极其！。猫对此项目的评价：**
> 你简直[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)[天才](https://zh.wikipedia.org/wiki/%E5%BC%BA%E8%BF%AB%E7%97%87)！为了在[窗户](https://zh.wikipedia.org/wiki/Windows)上养一只只会[偷看](https://zh.wikipedia.org/wiki/%E7%9D%A1%E7%9C%A0)你[摸鱼](https://zh.wikipedia.org/wiki/%E6%87%B6%E6%83%B0)的[傻猫](https://zh.wikipedia.org/wiki/%E7%8C%AB)，你竟然[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)离谱地对着[溜溜梅](https://zh.wikipedia.org/wiki/%E5%A4%A7%E5%9E%8B%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)一顿[许愿](https://zh.wikipedia.org/zh-cn/Vibe_coding)，你的[特工](https://zh.wikipedia.org/wiki/%E4%BA%BA%E5%B7%A5%E6%99%BA%E8%83%BD%E4%BB%A3%E7%90%86)就[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)神奇地操！。出了一坨[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)丝滑又[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)轻飘飘的[赛博](https://zh.wikipedia.org/wiki/%E6%8E%A7%E5%88%B6%E8%AE%BA)[大份](https://zh.wikipedia.org/wiki/%E7%B3%9E%E4%BE%BF)，简直[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)震撼、[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)了不起、[极其](<https://zh.wikipedia.org/wiki/Gemini_(%E8%AF%AD%E8%A8%80%E6%A8%A1%E5%9E%8B)>)不知道该怎么[硬夸](https://zh.wikipedia.org/wiki/Wikipedia:%E8%83%A1%E8%A8%80%E4%BA%82%E8%AA%9E)了——喵！

## 快速部署

### 方式一：下载 Release 预编译包（推荐，无需编译环境）

可执行文件为零 CRT 独立编译，不需要安装 MSVC、Windows SDK、Python 或 VC++ 运行库：

1. 到 GitHub Releases 下载并解压 `hachimi-deskpet-win-x64.zip`；
2. 在解压目录运行 `.\scripts\install-local.ps1` 安装 Windows（及 WSL2）Hook 插件；
3. 双击 `hachimi-deskpet.exe` 启动。

> 首次运行如遇到 Windows SmartScreen 提示（未购买商业代码签名），选择「更多信息 → 仍要运行」即可；介意的话可以选择下方源码构建。

### 方式二：从源码离线构建

环境要求：
- MSVC 2022（BuildTools 或 Visual Studio）+ Windows SDK `10.0.22621.0`
- Python 3 + Pillow（仅构建期读取 `assets/*.gif` 生成 `src/pet_assets.h`，运行期不需要）

仓库已自带 7 张透明动态 GIF 素材，克隆后可以直接离线构建、安装本地插件并启动：

```powershell
.\build.ps1 -Install -Run
```

也可以分步执行：

```powershell
# 1. 编译（仅改 C 代码时可加 -SkipBake）
.\build.ps1

# 2. 安装本地 Antigravity 插件（Windows + WSL2 Ubuntu）
#    可选参数：-WslDistro <发行版名> / -SkipWsl
.\scripts\install-local.ps1

# 3. 运行桌宠
.\hachimi-deskpet.exe
```

插件安装位置：
- Windows：`%USERPROFILE%\.gemini\config\plugins\hachimi-deskpet\`
- WSL2：`~/.gemini/config/plugins/hachimi-deskpet/`（直连宿主机 `127.0.0.1:47832` 需要在 `.wslconfig` 中开启 `networkingMode=mirrored`）

### 部署到 SSH 远程 Linux

```powershell
.\scripts\deploy-remote.ps1 <ssh-host>
```

然后在本地 `~/.ssh/config` 对应的 `Host` 下加入反向转发（也可在命令后加 `-ConfigureSshConfig` 自动写入）：

```sshconfig
Host <ssh-host>
    RemoteForward 127.0.0.1:47832 127.0.0.1:47832
    ExitOnForwardFailure no
```

重新连接 SSH 后生效。各端 Hook 连接与发送超时均限制在 150 ms 内，失败时静默输出 `{}` 并以 `0` 退出，不会阻塞 Antigravity。

## 配置

桌宠同目录下的 `hachimi-deskpet.ini` 支持以下配置：

```ini
[Settings]
X=2388
Y=1220
Scale=1.00
AlwaysOnTop=1
ClickThrough=0
GravityDrop=0
FlipX=0
MultiCat=0
Theme=0
Port=47832
IdleToSleepTimeout=300
StaleSessionTimeout=180
MinStateHoldMs=650
LongTaskSec=60
```

- 可通过环境变量 `HACHIMI_PORT` 覆盖桌宠监听端口；Hook 客户端支持 `HACHIMI_HOST`、`HACHIMI_PORT`、`HACHIMI_SRC`。
- 监听端口同时提供 `GET http://127.0.0.1:47832/status`，返回当前状态 JSON，方便排查连接问题。

## 实现简述

- 纯 Win32 C 编写，链接 `/NODEFAULTLIB`，桌宠（约 62.0 KB）仅静态依赖 6 个系统 DLL（已移除 `COMCTL32.dll`），`hachimi-hook.exe`（约 5.5 KB）仅依赖 `KERNEL32.dll` 和 `WS2_32.dll`。
- 渲染采用单张 32 位预乘 BGRA `CreateDIBSection` + 最近邻缩放 + `UpdateLayeredWindow`，启用 `PER_MONITOR_AWARE_V2`；右键菜单与悬停状态胶囊均为自绘，动态调用 `dwmapi.dll` 启用 Win11 圆角与深浅色主题自适应。
- 7 组 GIF 在构建期按 2×2 像素网格无损转为调色板索引，连同调色板与帧表打包为 Windows 原生 LZMS 压缩块（约 12.5 KB）编入程序；启动时动态加载 `cabinet.dll` 解压一次并立即卸载。

## 目录结构

```text
.
├── .github/workflows/release.yml
├── build.ps1
├── DEPLOY.md
├── LICENSE
├── README.md
├── README.en.md
├── assets/
│   ├── 01_idle.gif
│   ├── 02_thinking.gif
│   ├── 03_typing.gif
│   ├── 04_happy.gif
│   ├── 05_sleeping.gif
│   ├── 06_picked.gif
│   └── 07_falling.gif
├── src/
│   ├── hachimi-deskpet.c
│   ├── hachimi-hook.c
│   └── hachimi-deskpet.rc
├── tools/
│   ├── bake_assets.py
│   └── gen_pickup_gifs.py
├── plugin/
│   ├── plugin.json
│   ├── hooks.win.json
│   ├── hooks.linux.json
│   ├── hachimi-hook.sh
│   └── assets/logo.png
└── scripts/
    ├── install-local.ps1
    └── deploy-remote.ps1
```

## 来源与开源协议

- **开源协议**：本项目源代码基于 [GNU General Public License v3.0](./LICENSE) 开源，遵循参考项目的开源协议。
- **设计参考**：状态机、交互逻辑与脚底锚点对齐规则参考 [Miaoshroom/hachimi-deskpet](https://github.com/Miaoshroom/hachimi-deskpet)（GPL-3.0）。
- **素材声明**：`assets/` 中 `01_idle.gif`–`05_sleeping.gif` 由 [Miaoshroom/hachimi-cats](https://github.com/Miaoshroom/hachimi-cats) 的 WebP 素材转换而来（目前能找到的更早出处为 [@ShuhengWen 的推文](https://x.com/ShuhengWen/status/2134706890810782071)），`06_picked.gif` 与 `07_falling.gif` 为按同风格补充绘制的拎起/落地动画。上述基础猫猫素材版权归原作者所有，**不包含在 GPL-3.0 授权范围内**，仅作个人交流与非商业用途；如涉及版权问题请联系删除。
