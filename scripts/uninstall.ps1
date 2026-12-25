
$ErrorActionPreference = "Continue"
$dst = Join-Path $env:ProgramFiles "TongyuIME"
if (Test-Path $dst) {
    Get-ChildItem $dst -Filter "TongyuIME*.dll" | ForEach-Object {
        if ($_.Name -match "x86") {
            & "$env:windir\SysWOW64\regsvr32.exe" /u /s "$($_.FullName)"
        } else {
            & "$env:windir\System32\regsvr32.exe" /u /s "$($_.FullName)"
        }
    }
}
$clsid = "{8F3A1C2D-6B4E-4F7A-9C12-3A5B7D9E1F33}"
foreach ($view in @([Microsoft.Win32.RegistryView]::Registry64, [Microsoft.Win32.RegistryView]::Registry32)) {
    try {
        $baseKey = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::ClassesRoot, $view)
        $baseKey.DeleteSubKeyTree("CLSID\$clsid", $false)
        $baseKey.Close()
    } catch {}
}
Stop-Process -Name ctfmon,TextInputHost -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 800
Start-Process "$env:windir\System32\ctfmon.exe"
Write-Host ""
Write-Host "[OK] 已注销并移除同宇智能输入法的系统注册（未关闭其它软件）。" -ForegroundColor Green
Write-Host "个人词库已保留在 $env:APPDATA\TongyuIME（如需彻底清空可手动删该目录）。"
Write-Host "程序目录 $dst 中的残留文件在重启电脑后可手动删除（不影响系统）。"
