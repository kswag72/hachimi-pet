<#
.SYNOPSIS
    Installs the hachimi-deskpet Antigravity hook plugin locally to:
      1. Windows: %USERPROFILE%\.gemini\config\plugins\hachimi-deskpet\
      2. WSL2 Ubuntu (unless -SkipWsl): ~/.gemini/config/plugins/hachimi-deskpet/
#>
param(
    [string]$WslDistro = 'Ubuntu',
    [switch]$SkipWsl
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)

$HookExe  = Join-Path $Root 'hachimi-hook.exe'
$PluginJson = Join-Path $Root 'plugin\plugin.json'
$HooksWin = Join-Path $Root 'plugin\hooks.win.json'
$HooksLin = Join-Path $Root 'plugin\hooks.linux.json'
$HookSh   = Join-Path $Root 'plugin\hachimi-hook.sh'
$LogoPng  = Join-Path $Root 'plugin\assets\logo.png'

if (-not (Test-Path $HookExe)) {
    throw "hachimi-hook.exe not found at $HookExe. Run build.ps1 first."
}

# 1. Install Windows plugin
$WinDest = Join-Path $env:USERPROFILE '.gemini\config\plugins\hachimi-deskpet'
New-Item -ItemType Directory -Force -Path (Join-Path $WinDest 'assets') | Out-Null
Copy-Item -Force $PluginJson (Join-Path $WinDest 'plugin.json')
Copy-Item -Force $HooksWin   (Join-Path $WinDest 'hooks.json')
Copy-Item -Force $HookExe    (Join-Path $WinDest 'hachimi-hook.exe')
if (Test-Path $LogoPng) { Copy-Item -Force $LogoPng (Join-Path $WinDest 'assets\logo.png') }
Write-Host "[win] Installed plugin to $WinDest"

# 2. Install WSL2 plugin
if (-not $SkipWsl) {
    $ShBytes = [System.IO.File]::ReadAllText($HookSh) -replace "`r`n", "`n"
    [System.IO.File]::WriteAllText($HookSh, $ShBytes, (New-Object System.Text.UTF8Encoding($false)))

    $PluginRootWsl = (wsl -d $WslDistro -- bash -lc "wslpath -u '$Root'").Trim()
    if (-not $PluginRootWsl) { throw "Failed to resolve WSL path for $Root" }

    $cmd = 'set -e; DEST="$HOME/.gemini/config/plugins/hachimi-deskpet"; mkdir -p "$DEST/assets"; ' +
           "cp '$PluginRootWsl/plugin/plugin.json' `"`$DEST/plugin.json`"; " +
           "cp '$PluginRootWsl/plugin/hooks.linux.json' `"`$DEST/hooks.json`"; " +
           "cp '$PluginRootWsl/plugin/hachimi-hook.sh' `"`$DEST/hachimi-hook.sh`"; " +
           "sed -i 's/\r$//' `"`$DEST/hachimi-hook.sh`"; " +
           "chmod +x `"`$DEST/hachimi-hook.sh`"; " +
           "if [ -f '$PluginRootWsl/plugin/assets/logo.png' ]; then cp '$PluginRootWsl/plugin/assets/logo.png' `"`$DEST/assets/logo.png`"; fi; " +
           'ls -la "$DEST"'
    Write-Host "[wsl:$WslDistro] Installing plugin..."
    $cmd + "`n" | wsl -d $WslDistro -- bash -c 'tr -d "\r" | bash -s'
    if ($LASTEXITCODE -ne 0) { throw "WSL2 plugin installation failed with exit code $LASTEXITCODE" }
}
