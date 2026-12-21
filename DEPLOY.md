# DEPLOY.md — Agent 部署指引

本文档用于指导 Coding Agent（如 Antigravity）在 Windows 上完成 `hachimi-deskpet-win` 的部署与联调验证。

## 前置约束

- **零重型运行库**：不要引入 Electron、Qt、.NET、WebView2、`gdiplus.dll` 或运行期 Python 依赖。
- **修改敏感配置前先确认**：在写入开机自启注册表、修改 `~/.ssh/config` 或部署到远程 SSH 主机之前，必须先向用户确认。

## 步骤 1：获取可执行文件（优先 Release，其次源码构建）

### 路线 A：使用 Release 预编译包（推荐，无需编译环境）

当前目录如果已存在 `hachimi-deskpet.exe` 和 `hachimi-hook.exe`（例如用户已解压 Release 包），直接跳到「步骤 2」。

否则，如果本机没有安装 MSVC 2022 / Windows SDK / Python + Pillow，或者用户希望快速部署：
1. 从本仓库 GitHub Releases 页面下载最新的 `hachimi-deskpet-win-x64.zip`（以及可选的 `SHA256SUMS.txt` 校验哈希）。
2. 解压到目标目录（如 `%USERPROFILE%\hachimi-deskpet-win`），确认目录中包含：
   - `hachimi-deskpet.exe`
   - `hachimi-hook.exe`
   - `plugin\`
   - `scripts\install-local.ps1`、`scripts\deploy-remote.ps1`
3. 跳转到「步骤 2」继续安装插件与验证。

### 路线 B：从源码离线构建（无 Release / 需要修改源码时）

1. 检查本机编译环境：
   - **MSVC 2022（BuildTools 或 Visual Studio）**：`build.ps1` 会自动搜索常见安装路径；若部分 BuildTools 安装缺少 `Common7\Tools\VsDevCmd.bat`，脚本会自动回退为直接设置 `PATH`、`INCLUDE`、`LIB`。
   - **Windows SDK**：优先使用 `10.0.22621.0`，找不到时自动选用 `Windows Kits\10\Include` 下最新的 `10.*` 版本。
   - **Python 3 + Pillow**（仅构建期使用）：优先 `C:\Python313\python.exe`，否则使用 `PATH` 中的 `python` / `python3`；确认可 `import PIL`。
2. 在仓库根目录执行离线构建：
   ```powershell
   .\build.ps1
   ```
   该脚本会读取本地 `assets\01_idle.gif` ~ `05_sleeping.gif`（无需联网），烘焙 `src\pet_assets.h`、图标与插件 logo，并以零 CRT（`/NODEFAULTLIB`）编译出 `hachimi-deskpet.exe`（约 `36.5 KB`）和 `hachimi-hook.exe`（约 `5.5 KB`）。
   > 仅修改 C 源码时可使用 `.\build.ps1 -SkipBake` 跳过素材烘焙。

## 步骤 2：安装 Antigravity Hook 插件

先检查本机是否安装了 WSL2（`wsl -l -v`）：
- 若有 WSL2，检查 `%USERPROFILE%\.wslconfig` 是否已开启 `networkingMode=mirrored`（WSL2 直连宿主机 `127.0.0.1:47832` 需要该配置）。

在包含 `hachimi-hook.exe`、`plugin\`、`scripts\` 的目录执行：

```powershell
# 同时安装 Windows + 默认 WSL2 Ubuntu
.\scripts\install-local.ps1

# 指定其他 WSL 发行版
.\scripts\install-local.ps1 -WslDistro <发行版名>

# 仅安装 Windows 本地（无 WSL2 环境时）
.\scripts\install-local.ps1 -SkipWsl
```

目标目录：
- Windows：`%USERPROFILE%\.gemini\config\plugins\hachimi-deskpet\`（含 `plugin.json`、`hooks.json`、`hachimi-hook.exe`、`assets\logo.png`）
- WSL2：`~/.gemini/config/plugins/hachimi-deskpet/`（含 `plugin.json`、`hooks.json`、`hachimi-hook.sh`、`assets/logo.png`，自动转为 LF 行尾并 `chmod +x`）

## 步骤 3：启动与端到端验证

1. **启动桌宠**（后台独立进程）：
   ```powershell
   Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{
       CommandLine = (Resolve-Path '.\hachimi-deskpet.exe').Path
       CurrentDirectory = (Get-Location).Path
   }
   ```
   确认进程存活，且 `http://127.0.0.1:47832/status` 返回 `{"state":"idle",...,"visible":true}`。

2. **验证 Windows Hook**：
   ```powershell
   '{"hookEventName":"PreInvocation","conversationId":"verify-win"}' |
       cmd.exe /c 'cd /d "%USERPROFILE%\.gemini\config\plugins\hachimi-deskpet" && .\hachimi-hook.exe'
   ```
   - 必须返回 `{}` 且退出码为 `0`；
   - `curl.exe -sS http://127.0.0.1:47832/status` 应显示 `thinking` 且 `sources` 包含 `"win"`。

3. **验证 WSL2 Hook（如已安装）**：
   ```powershell
   '{"hookEventName":"PreToolUse","conversationId":"verify-wsl"}' |
       wsl -d Ubuntu -- bash -lc '~/.gemini/config/plugins/hachimi-deskpet/hachimi-hook.sh'
   ```
   - 返回 `{}`，`http://127.0.0.1:47832/status` 应升级为 `typing` 且 `sources` 包含 `"wsl:Ubuntu"`。

4. **清理测试会话**：
   发送对应的 `Stop` 事件（`terminationReason: "NO_TOOL_CALL"`），确认进入 `happy` 并在 6 秒后回到 `idle`。

5. **检查插件识别**（如在 Antigravity 环境内）：
   查询本地语言服务器的 `GetAllPlugins` RPC（注意投影字段避免输出完整 `SKILL.md`），确认出现 `name: "hachimi-deskpet"`、`dir: "hachimi-deskpet"`、`hooks: true`、`disabled: false`，并向用户提供 `[Hachimi Deskpet](customization://hachimi-deskpet)` 管理链接。

## 步骤 4：可选配置（执行前先向用户确认）

1. **开机自启动**：确认后写入注册表：
   ```powershell
   $exe = (Resolve-Path '.\hachimi-deskpet.exe').Path
   Set-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name 'HachimiDeskpet' -Value "`"$exe`"" -Type String
   ```
   也可由用户直接在桌宠右键或托盘菜单中勾选「开机自启」。

2. **SSH 远程 Linux 部署**：先列出 `%USERPROFILE%\.ssh\config` 中的 `Host`，向用户确认要部署哪些主机以及是否自动写入转发配置，再执行：
   ```powershell
   .\scripts\deploy-remote.ps1 <ssh-host>
   # 若用户同意自动修改 ~/.ssh/config：
   .\scripts\deploy-remote.ps1 <ssh-host> -ConfigureSshConfig
   ```
   对应的 `~/.ssh/config` 条目：
   ```sshconfig
   Host <ssh-host>
       RemoteForward 127.0.0.1:47832 127.0.0.1:47832
       ExitOnForwardFailure no
   ```
   部署后提示用户重新连接 SSH 以激活端口反向转发。

## 常见问题排查

- **首次运行弹出 Windows SmartScreen 提示**：可执行文件未做商业代码签名，选择「更多信息 → 仍要运行」即可，或改走路线 B 从源码编译。
- **桌宠未响应 `127.0.0.1:47832`**：检查是否有其他进程占用 `47832` 端口，或通过 `hachimi-deskpet.ini` 的 `Port=` / 环境变量 `HACHIMI_PORT` 更换端口。
- **WSL2 连接被拒绝**：确认 `%USERPROFILE%\.wslconfig` 中已配置 `networkingMode=mirrored` 并重启过 WSL（`wsl --shutdown`）。
- **编译报错找不到 `cl.exe` 或头文件**：核对本机是否已安装 MSVC 2022 与 Windows 10 SDK，必要时在 `Developer PowerShell for VS 2022` 中运行 `.\build.ps1`。
