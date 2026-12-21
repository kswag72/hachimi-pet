<#
.SYNOPSIS
    Offline build script for hachimi-deskpet-win (zero-CRT pure Win32 C).
    Works on local MSVC BuildTools/VS installs and GitHub Actions windows-latest runners.
    1. Runs tools\bake_assets.py on bundled assets\*.gif -> src\pet_assets.h, assets\tray.ico, plugin\assets\logo.png
    2. Compiles hachimi-deskpet.exe and hachimi-hook.exe with MSVC + Windows SDK
    3. Optionally installs local Antigravity plugins (-Install) and launches the deskpet (-Run)
#>
param(
    [switch]$SkipBake,
    [switch]$Install,
    [switch]$SkipWsl,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Root

$AssetsDir = Join-Path $Root 'assets'
$BuildDir  = Join-Path $Root 'build'
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

# 1. Verify bundled sprite assets exist locally (GIF preferred, WebP fallback)
$Stems = @('01_idle', '02_thinking', '03_typing', '04_happy', '05_sleeping', '06_picked', '07_falling')
if (-not $SkipBake) {
    foreach ($s in $Stems) {
        $gif  = Join-Path $AssetsDir "$s.gif"
        $webp = Join-Path $AssetsDir "$s.webp"
        if (-not (Test-Path $gif) -and -not (Test-Path $webp)) {
            throw "Missing local sprite asset '$s.gif' (or '$s.webp') in $AssetsDir"
        }
    }
}

# 2. Bake assets -> src\pet_assets.h + icons
$Python = $null
if (Test-Path 'C:\Python313\python.exe') {
    $Python = 'C:\Python313\python.exe'
} elseif (Get-Command python -ErrorAction SilentlyContinue) {
    $Python = (Get-Command python).Source
} elseif (Get-Command python3 -ErrorAction SilentlyContinue) {
    $Python = (Get-Command python3).Source
}
if (-not $SkipBake) {
    if (-not $Python) { throw "Python 3 not found. Install Python 3 with Pillow to bake assets." }
    Write-Host "[bake] running tools\bake_assets.py with $Python"
    & $Python (Join-Path $Root 'tools\bake_assets.py')
    if ($LASTEXITCODE -ne 0) { throw "bake_assets.py failed with exit code $LASTEXITCODE" }
}

# 3. Setup MSVC x64 + Windows SDK environment
if ((Get-Command cl.exe -ErrorAction SilentlyContinue) -and (Get-Command rc.exe -ErrorAction SilentlyContinue)) {
    Write-Host "[msvc] using cl.exe and rc.exe from current PATH"
} else {
    $vsCandidates = @(
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools',
        'C:\Program Files\Microsoft Visual Studio\2022\Community',
        'C:\Program Files\Microsoft Visual Studio\2022\Professional',
        'C:\Program Files\Microsoft Visual Studio\2022\Enterprise',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\Community',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise'
    )
    $VsRoot = $vsCandidates | Where-Object { Test-Path (Join-Path $_ 'VC\Tools\MSVC') } | Select-Object -First 1
    if (-not $VsRoot) {
        throw "MSVC 2022 not found. Install Visual Studio 2022 / BuildTools or run from a Developer PowerShell."
    }

    $VsDevCmd = Join-Path $VsRoot 'Common7\Tools\VsDevCmd.bat'
    $VcVars64 = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvars64.bat'

    if ((Test-Path $VsDevCmd) -and (Test-Path $VcVars64)) {
        Write-Host "[msvc] importing environment from $VcVars64"
        $envLines = cmd.exe /c "`"$VcVars64`" >nul && set"
        foreach ($line in $envLines) {
            if ($line -match '^([^=]+)=(.*)$') {
                [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
            }
        }
    } else {
        $SdkRoot = 'C:\Program Files (x86)\Windows Kits\10'
        $SdkIncRoot = Join-Path $SdkRoot 'Include'
        $SdkVer = '10.0.22621.0'
        if (-not (Test-Path (Join-Path $SdkIncRoot $SdkVer))) {
            $detectedSdk = Get-ChildItem -Directory $SdkIncRoot -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^10\.' } |
                Sort-Object Name -Descending |
                Select-Object -First 1
            if (-not $detectedSdk) { throw "Windows 10 SDK not found under $SdkIncRoot" }
            $SdkVer = $detectedSdk.Name
        }

        Write-Host "[msvc] VsDevCmd.bat not present; configuring MSVC + SDK $SdkVer directly ($VsRoot)"
        $verFile = Join-Path $VsRoot 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt'
        if (Test-Path $verFile) {
            $msvcVer = (Get-Content $verFile -Raw).Trim()
        } else {
            $msvcVer = (Get-ChildItem -Directory (Join-Path $VsRoot 'VC\Tools\MSVC') | Sort-Object Name -Descending | Select-Object -First 1).Name
        }
        $MsvcRoot = Join-Path $VsRoot "VC\Tools\MSVC\$msvcVer"
        $clBin    = Join-Path $MsvcRoot 'bin\Hostx64\x64'
        $sdkBin   = Join-Path $SdkRoot "bin\$SdkVer\x64"
        $env:PATH    = "$clBin;$sdkBin;$env:PATH"
        $env:INCLUDE = @(
            (Join-Path $MsvcRoot 'include'),
            (Join-Path $SdkRoot "Include\$SdkVer\ucrt"),
            (Join-Path $SdkRoot "Include\$SdkVer\um"),
            (Join-Path $SdkRoot "Include\$SdkVer\shared"),
            (Join-Path $SdkRoot "Include\$SdkVer\winrt")
        ) -join ';'
        $env:LIB = @(
            (Join-Path $MsvcRoot 'lib\x64'),
            (Join-Path $SdkRoot "Lib\$SdkVer\ucrt\x64"),
            (Join-Path $SdkRoot "Lib\$SdkVer\um\x64")
        ) -join ';'
    }
}

# 4. Compile resource file
Write-Host "[rc] compiling src\hachimi-deskpet.rc"
$ResFile = Join-Path $BuildDir 'hachimi-deskpet.res'
& rc.exe /nologo /fo $ResFile (Join-Path $Root 'src\hachimi-deskpet.rc')
if ($LASTEXITCODE -ne 0) { throw "rc.exe failed with exit code $LASTEXITCODE" }

# 5. Compile hachimi-deskpet.exe (zero-CRT /NODEFAULTLIB)
Write-Host "[cl] compiling hachimi-deskpet.exe"
$CommonFlags = @('/nologo', '/W3', '/O1', '/Os', '/GS-', '/Gs65536', '/Oi', '/DUNICODE', '/D_UNICODE', '/DWIN32_LEAN_AND_MEAN', '/utf-8')
$LinkFlags   = @('/NOLOGO', '/NODEFAULTLIB', '/OPT:REF', '/OPT:ICF', '/DEBUG:NONE', '/SUBSYSTEM:WINDOWS', '/INCREMENTAL:NO', '/MANIFEST:NO', '/ENTRY:RawEntry')

$PetOut = Join-Path $Root 'hachimi-deskpet.exe'
$PetObj = Join-Path $BuildDir 'hachimi-deskpet.obj'
& cl.exe @CommonFlags "/Fo$PetObj" "/Fe$PetOut" (Join-Path $Root 'src\hachimi-deskpet.c') $ResFile `
    /link @LinkFlags `
    user32.lib gdi32.lib shell32.lib comctl32.lib ws2_32.lib advapi32.lib kernel32.lib
if ($LASTEXITCODE -ne 0) { throw "hachimi-deskpet.exe build failed with exit code $LASTEXITCODE" }

# 6. Compile hachimi-hook.exe (zero-CRT /NODEFAULTLIB)
Write-Host "[cl] compiling hachimi-hook.exe"
$HookOut = Join-Path $Root 'hachimi-hook.exe'
$HookObj = Join-Path $BuildDir 'hachimi-hook.obj'
& cl.exe @CommonFlags "/Fo$HookObj" "/Fe$HookOut" (Join-Path $Root 'src\hachimi-hook.c') `
    /link @LinkFlags `
    ws2_32.lib kernel32.lib
if ($LASTEXITCODE -ne 0) { throw "hachimi-hook.exe build failed with exit code $LASTEXITCODE" }

Write-Host ""
Write-Host "=== BUILD SUCCEEDED ==="
foreach ($exe in @($PetOut, $HookOut)) {
    $sz = (Get-Item $exe).Length
    Write-Host ("  {0,-24} {1,8:N0} bytes ({2:F1} KB)" -f (Split-Path $exe -Leaf), $sz, ($sz / 1024.0))
}

# 7. Optional local plugin install
if ($Install) {
    $installScript = Join-Path $Root 'scripts\install-local.ps1'
    if ($SkipWsl) {
        & $installScript -SkipWsl
    } else {
        & $installScript
    }
}

# 8. Optional launch
if ($Run) {
    Write-Host "[run] starting $PetOut"
    Start-Process -FilePath $PetOut -WorkingDirectory $Root | Out-Null
}
