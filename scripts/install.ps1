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
    Write-Host "Please run build.bat all first."
    exit 1
}
$hasX86 = Test-Path $x86Dll

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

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

$destX64 = Get-FreeTargetPath (Join-Path $InstallDir "TongyuIME_x64.dll")
Copy-Item $x64Dll $destX64 -Force
Write-Host "Deployed: $destX64"

$destX86 = $null
if ($hasX86) {
    $destX86 = Get-FreeTargetPath (Join-Path $InstallDir "TongyuIME_x86.dll")
    Copy-Item $x86Dll $destX86 -Force
    Write-Host "Deployed: $destX86"
} else {
    Write-Host "[WARN] x86 DLL not found; 32-bit apps (some Office/WPS builds) cannot load it." -ForegroundColor Yellow
}

$dataSrc = Join-Path $BuildDir "x64\RimeData"
if (-not (Test-Path $dataSrc)) { $dataSrc = Join-Path $root "data\RimeData" }
$dataDst = Join-Path $InstallDir "RimeData"
New-Item -ItemType Directory -Force -Path $dataDst | Out-Null
Copy-Item (Join-Path $dataSrc "*") $dataDst -Recurse -Force
Copy-Item (Join-Path $root "data\RimeData\*.bin") $dataDst -Force -ErrorAction SilentlyContinue

# Note: do NOT trust $LASTEXITCODE with GUI-subsystem regsvr32.exe in Windows PowerShell 5.1.
$psi = New-Object System.Diagnostics.ProcessStartInfo
function Invoke-Reg([string]$exe, [string]$dll) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.Arguments = '/s "' + $dll + '"'
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    if (-not $p.WaitForExit(30000)) { try { $p.Kill() } catch {}; return -999 }
    return $p.ExitCode
}
$clsid = "{8F3A1C2D-6B4E-4F7A-9C12-3A5B7D9E1F33}"
function Set-DirectReg([Microsoft.Win32.RegistryView]$view, [string]$dll) {
    $baseKey = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::ClassesRoot, $view)
    try {
        $k1 = $baseKey.CreateSubKey("CLSID\$clsid"); $k1.SetValue("", "TongyuIME"); $k1.Close()
        $k2 = $baseKey.CreateSubKey("CLSID\$clsid\InprocServer32"); $k2.SetValue("", $dll); $k2.SetValue("ThreadingModel", "Apartment"); $k2.Close()
    } finally { $baseKey.Close() }
}
function Get-RegPath([Microsoft.Win32.RegistryView]$view) {
    $baseKey = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, $view)
    try {
        $k = $baseKey.OpenSubKey("SOFTWARE\Classes\CLSID\$clsid\InprocServer32")
        if (-not $k) { return $null }
        $v = $k.GetValue(""); $k.Close(); return $v
    } finally { $baseKey.Close() }
}

$c64 = Invoke-Reg "$env:windir\System32\regsvr32.exe" $destX64
if ((Get-RegPath ([Microsoft.Win32.RegistryView]::Registry64)) -ne $destX64) {
    Write-Host "[WARN] regsvr32 exit=$c64, applying direct 64-bit registry fallback"
    Set-DirectReg ([Microsoft.Win32.RegistryView]::Registry64) $destX64
}
if ($destX86) {
    $c86 = Invoke-Reg "$env:windir\SysWOW64\regsvr32.exe" $destX86
    if ((Get-RegPath ([Microsoft.Win32.RegistryView]::Registry32)) -ne $destX86) {
        Write-Host "[WARN] regsvr32 exit=$c86, applying direct 32-bit registry fallback"
        Set-DirectReg ([Microsoft.Win32.RegistryView]::Registry32) $destX86
    }
}

$p64 = Get-RegPath ([Microsoft.Win32.RegistryView]::Registry64)
$p32 = Get-RegPath ([Microsoft.Win32.RegistryView]::Registry32)
if ($p64 -ne $destX64 -or ($destX86 -and $p32 -ne $destX86)) {
    throw "Registry verification failed: x64=$p64 x86=$p32"
}

Stop-Process -Name ctfmon,TextInputHost -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 800
Start-Process "$env:windir\System32\ctfmon.exe"

Write-Host ""
Write-Host "[OK] TongyuIME installed and verified in registry (x64=$p64)." -ForegroundColor Green
Write-Host "  1. Press Win+Space and select TongyuIME; sign out/in once if not listed yet."
Write-Host "  2. Restart already-running apps to load it. No user apps were closed by this installer."
