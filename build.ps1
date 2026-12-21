<#
.SYNOPSIS
    One-click build script for Hachimi Deskpet (pure Win32 C).
    1. Downloads missing WebP assets from Miaoshroom/hachimi-cats
    2. Runs tools\bake_assets.py to generate src\pet_assets.h, assets\tray.ico, plugin\assets\logo.png
    3. Compiles hachimi-deskpet.exe and hachimi-hook.exe with MSVC 2022 + Windows SDK 10.0.22621.0
#>
param(
    [switch]$SkipBake
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Root

$AssetsDir = Join-Path $Root 'assets'
$BuildDir  = Join-Path $Root 'build'
New-Item -ItemType Directory -Force -Path $AssetsDir | Out-Null
New-Item -ItemType Directory -Force -Path $BuildDir  | Out-Null

# 1. Fetch missing WebP assets directly from raw.githubusercontent.com
$RawBase = 'https://raw.githubusercontent.com/Miaoshroom/hachimi-cats/main'
$Webps = @('01_idle.webp', '02_thinking.webp', '03_typing.webp', '04_happy.webp', '05_sleeping.webp')
foreach ($f in $Webps) {
    $dest = Join-Path $AssetsDir $f
    if (-not (Test-Path $dest) -or (Get-Item $dest).Length -eq 0) {
        Write-Host "[fetch] $f"
        Invoke-WebRequest -Uri "$RawBase/$f" -OutFile $dest -UseBasicParsing -Headers @{ 'User-Agent' = 'hachimi-deskpet-build' }
    }
}

# 2. Bake assets -> src\pet_assets.h + icons
$Python = 'C:\Python313\python.exe'
if (-not (Test-Path $Python)) { $Python = 'python' }
if (-not $SkipBake) {
    Write-Host "[bake] running tools\bake_assets.py"
    & $Python (Join-Path $Root 'tools\bake_assets.py')
    if ($LASTEXITCODE -ne 0) { throw "bake_assets.py failed with exit code $LASTEXITCODE" }
}

# 3. Setup MSVC 2022 x64 + Windows SDK 10.0.22621.0 environment
$VsRoot  = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$SdkRoot = 'C:\Program Files (x86)\Windows Kits\10'
$SdkVer  = '10.0.22621.0'
$VsDevCmd = Join-Path $VsRoot 'Common7\Tools\VsDevCmd.bat'
$VcVars64 = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvars64.bat'

if ((Test-Path $VsDevCmd) -and (Test-Path $VcVars64)) {
    Write-Host "[msvc] importing environment from vcvars64.bat"
    $envLines = cmd.exe /c "`"$VcVars64`" >nul && set"
    foreach ($line in $envLines) {
        if ($line -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
        }
    }
} else {
    Write-Host "[msvc] VsDevCmd.bat not present; configuring MSVC + SDK $SdkVer directly"
    $verFile = Join-Path $VsRoot 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt'
    $msvcVer = if (Test-Path $verFile) { (Get-Content $verFile -Raw).Trim() } else { '14.40.33807' }
    $MsvcRoot = Join-Path $VsRoot "VC\Tools\MSVC\$msvcVer"
    $clBin  = Join-Path $MsvcRoot 'bin\Hostx64\x64'
    $sdkBin = Join-Path $SdkRoot "bin\$SdkVer\x64"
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
