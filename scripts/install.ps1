# TongyuIME installer (run via scripts\install.bat for auto elevation)
param(
    [string]$BuildDir = "",
    [string]$InstallDir = "$env:ProgramFiles\TongyuIME"
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
if ($BuildDir -eq "") { $BuildDir = Join-Path $root "build" }

$x64Dll = Join-Path $BuildDir "x64\TongyuIME.dll"
$x86Dll = Join-Path $BuildDir "x86\TongyuIME.dll"
if (-not (Test-Path $x64Dll)) {
    Write-Host "[ERROR] 64-bit DLL not found: $x64Dll" -ForegroundColor Red
    Write-Host "Please run build.bat all (or build.bat x64) first."
    exit 1
}
$hasX86 = Test-Path $x86Dll

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

# Deploy DLLs (distinct filenames per architecture, never overwrite while loaded without checking)
$destX64 = Join-Path $InstallDir "TongyuIME_x64.dll"
$destX86 = Join-Path $InstallDir "TongyuIME_x86.dll"

# Choose a non-locked target name if current file is locked by running processes
function Get-FreeTargetPath([string]$preferred) {
    try {
        if (Test-Path $preferred) {
            $fs = [System.IO.File]::Open($preferred, 'Open', 'ReadWrite', 'None')
            $fs.Close()
        }
        return $preferred
    } catch {
        $dir = Split-Path -Parent $preferred
        $base = [System.IO.Path]::GetFileNameWithoutExtension($preferred)
        for ($i = 2; $i -lt 500; $i++) {
            $cand = Join-Path $dir ("{0}_{1}.dll" -f $base, $i)
            if (-not (Test-Path $cand)) { return $cand }
        }
        throw "No free DLL filename in $dir"
    }
}

$targetX64 = Get-FreeTargetPath $destX64
Copy-Item $x64Dll $targetX64 -Force
Write-Host "Deployed: $targetX64"

$targetX86 = $null
if ($hasX86) {
    $targetX86 = Get-FreeTargetPath $destX86
    Copy-Item $x86Dll $targetX86 -Force
    Write-Host "Deployed: $targetX86"
} else {
    Write-Host "[WARN] x86 DLL not found. 32-bit apps (some Office/WPS builds) will not load TongyuIME." -ForegroundColor Yellow
}

# Deploy RimeData (prefer build output which may already contain generated cache)
$dataSrc = Join-Path $BuildDir "x64\RimeData"
if (-not (Test-Path $dataSrc)) { $dataSrc = Join-Path $root "data\RimeData" }
$dataDst = Join-Path $InstallDir "RimeData"
New-Item -ItemType Directory -Force -Path $dataDst | Out-Null
Copy-Item (Join-Path $dataSrc "*") $dataDst -Recurse -Force
# Include any prebuilt indexes shipped in repo data dir
Copy-Item (Join-Path $root "data\RimeData\*.bin") $dataDst -Force -ErrorAction SilentlyContinue

# Register via DllRegisterServer in both registry views (64-bit and 32-bit)
& "$env:windir\System32\regsvr32.exe" /s "$targetX64"
if ($LASTEXITCODE -ne 0) { throw "64-bit regsvr32 failed with exit code $LASTEXITCODE" }
if ($targetX86) {
    & "$env:windir\SysWOW64\regsvr32.exe" /s "$targetX86"
    if ($LASTEXITCODE -ne 0) { throw "32-bit regsvr32 failed with exit code $LASTEXITCODE" }
}

Write-Host ""
Write-Host "[OK] TongyuIME installed and registered." -ForegroundColor Green
Write-Host "Next steps:"
Write-Host "  1. Press Win+Space and select 'TongyuIME' (same as Tongyu Smart Input)."
Write-Host "  2. If it does not appear in the language list, sign out and sign back in (or restart ctfmon.exe)."
Write-Host "  3. Already-running apps must be restarted to load the new input method."
Write-Host "Note: Other applications (WeChat, Word, etc.) were NOT closed by this installer."
