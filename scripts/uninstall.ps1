# TongyuIME uninstaller: unregisters TSF profile and CLSID.
# Never deletes user dictionary/settings in %APPDATA%\TongyuIME.
param(
    [string]$InstallDir = "$env:ProgramFiles\TongyuIME"
)
$ErrorActionPreference = "Continue"

# Unregister every TongyuIME*.dll under InstallDir (best effort)
if (Test-Path $InstallDir) {
    Get-ChildItem $InstallDir -Filter "TongyuIME*.dll" | ForEach-Object {
        $p = $_.FullName
        if ($_.Name -match "x86") {
            & "$env:windir\SysWOW64\regsvr32.exe" /u /s "$p"
        } else {
            & "$env:windir\System32\regsvr32.exe" /u /s "$p"
        }
    }
}

# Explicitly clean CLSID in both registry views in case DLL files were already removed
$clsid = "{8F3A1C2D-6B4E-4F7A-9C12-3A5B7D9E1F33}"
foreach ($view in @([Microsoft.Win32.RegistryView]::Registry64, [Microsoft.Win32.RegistryView]::Registry32)) {
    $baseKey = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::ClassesRoot, $view)
    try {
        $baseKey.DeleteSubKeyTree("CLSID\$clsid", $false)
    } catch {}
    $baseKey.Close()
}

Write-Host "[OK] TongyuIME TSF registration removed." -ForegroundColor Green
Write-Host "Notes:"
Write-Host "  - User dictionary and settings were kept at: $env:APPDATA\TongyuIME"
Write-Host "  - Program files under $InstallDir were kept to avoid deleting locked files. Remove that folder manually after restarting if desired."
