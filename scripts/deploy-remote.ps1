<#
.SYNOPSIS
    Deploys the Linux hachimi-deskpet Antigravity hook plugin to an SSH remote host.
    By default, it only prints the recommended ~/.ssh/config RemoteForward snippet
    and does NOT modify ~/.ssh/config unless -ConfigureSshConfig is explicitly passed.

.EXAMPLE
    .\scripts\deploy-remote.ps1 thinkbook
    .\scripts\deploy-remote.ps1 thinkbook -Port 47832 -ConfigureSshConfig
#>
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$SshHost,

    [int]$Port = 47832,

    [switch]$ConfigureSshConfig
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)

$PluginJson = Join-Path $Root 'plugin\plugin.json'
$HooksLin   = Join-Path $Root 'plugin\hooks.linux.json'
$HookSh     = Join-Path $Root 'plugin\hachimi-hook.sh'
$LogoPng    = Join-Path $Root 'plugin\assets\logo.png'

# Ensure LF endings on hachimi-hook.sh
$ShText = [System.IO.File]::ReadAllText($HookSh) -replace "`r`n", "`n"
[System.IO.File]::WriteAllText($HookSh, $ShText, (New-Object System.Text.UTF8Encoding($false)))

$RemoteDir = '~/.gemini/config/plugins/hachimi-deskpet'
Write-Host "[remote:$SshHost] Creating $RemoteDir/assets..."
& ssh $SshHost "mkdir -p $RemoteDir/assets"
if ($LASTEXITCODE -ne 0) { throw "ssh mkdir failed for $SshHost" }

Write-Host "[remote:$SshHost] Uploading plugin files via scp..."
& scp $PluginJson "${SshHost}:${RemoteDir}/plugin.json"
& scp $HooksLin   "${SshHost}:${RemoteDir}/hooks.json"
& scp $HookSh     "${SshHost}:${RemoteDir}/hachimi-hook.sh"
if (Test-Path $LogoPng) {
    & scp $LogoPng "${SshHost}:${RemoteDir}/assets/logo.png"
}

& ssh $SshHost "sed -i 's/\r$//' $RemoteDir/hachimi-hook.sh && chmod +x $RemoteDir/hachimi-hook.sh && ls -la $RemoteDir"
if ($LASTEXITCODE -ne 0) { throw "ssh post-install chmod failed for $SshHost" }

# Inspect ~/.ssh/config for RemoteForward
$SshCfgPath = Join-Path $env:USERPROFILE '.ssh\config'
$HasForward = $false
if (Test-Path $SshCfgPath) {
    $cfgLines = Get-Content $SshCfgPath
    $inHost = $false
    foreach ($line in $cfgLines) {
        if ($line -match '^\s*Host\s+(.+)$') {
            $patterns = ($Matches[1].Trim() -split '\s+')
            $inHost = $patterns -contains $SshHost
        } elseif ($inHost -and $line -match "RemoteForward\s+127\.0\.0\.1:$Port\s+127\.0\.0\.1:$Port") {
            $HasForward = $true
            break
        }
    }
}

Write-Host ""
if ($HasForward) {
    Write-Host "[ssh-config] Host '$SshHost' already has RemoteForward 127.0.0.1:$Port 127.0.0.1:$Port."
} elseif ($ConfigureSshConfig) {
    if (-not (Test-Path $SshCfgPath)) {
        New-Item -ItemType Directory -Force -Path (Split-Path $SshCfgPath -Parent) | Out-Null
        Set-Content -Path $SshCfgPath -Value "" -Encoding UTF8
    }
    $lines = Get-Content $SshCfgPath
    $out = New-Object System.Collections.Generic.List[string]
    $inserted = $false
    $inTarget = $false
    foreach ($line in $lines) {
        if ($line -match '^\s*Host\s+(.+)$') {
            if ($inTarget -and -not $inserted) {
                $out.Add("    RemoteForward 127.0.0.1:$Port 127.0.0.1:$Port")
                $out.Add("    ExitOnForwardFailure no")
                $inserted = $true
            }
            $patterns = ($Matches[1].Trim() -split '\s+')
            $inTarget = $patterns -contains $SshHost
        }
        $out.Add($line)
    }
    if ($inTarget -and -not $inserted) {
        $out.Add("    RemoteForward 127.0.0.1:$Port 127.0.0.1:$Port")
        $out.Add("    ExitOnForwardFailure no")
        $inserted = $true
    }
    if (-not $inserted) {
        $out.Add("")
        $out.Add("Host $SshHost")
        $out.Add("    RemoteForward 127.0.0.1:$Port 127.0.0.1:$Port")
        $out.Add("    ExitOnForwardFailure no")
    }
    Set-Content -Path $SshCfgPath -Value $out -Encoding UTF8
    Write-Host "[ssh-config] Updated $SshCfgPath for Host '$SshHost'."
} else {
    Write-Host "[ssh-config] Please add the following lines under 'Host $SshHost' in $SshCfgPath"
    Write-Host "             (or re-run with -ConfigureSshConfig):"
    Write-Host ""
    Write-Host "    RemoteForward 127.0.0.1:$Port 127.0.0.1:$Port"
    Write-Host "    ExitOnForwardFailure no"
    Write-Host ""
}
Write-Host "[done] Remote hook deployed to $SshHost. Reconnect SSH to activate RemoteForward."
