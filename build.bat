@echo off
setlocal EnableExtensions EnableDelayedExpansion
set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"

if /i "%ARCH%"=="all" goto :build_all
if /i "%ARCH%"=="x64" goto :arch_ok
if /i "%ARCH%"=="x86" goto :arch_ok
echo Usage: build.bat [x64^|x86^|all]
exit /b 2

:build_all
call "%~f0" x64
if errorlevel 1 exit /b 1
call "%~f0" x86
if errorlevel 1 exit /b 1
exit /b 0

:arch_ok
set "VCVARS="
set "VSROOT="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :vs_fallback
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT goto :vs_fallback
if /i "%ARCH%"=="x64" set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if /i "%ARCH%"=="x86" set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvars32.bat"
goto :check_vcvars

:vs_fallback
if /i "%ARCH%"=="x64" if exist "D:\VSBuildTools2022\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=D:\VSBuildTools2022\VC\Auxiliary\Build\vcvars64.bat"
if /i "%ARCH%"=="x86" if exist "D:\VSBuildTools2022\VC\Auxiliary\Build\vcvars32.bat" set "VCVARS=D:\VSBuildTools2022\VC\Auxiliary\Build\vcvars32.bat"

:check_vcvars
if defined VCVARS goto :run_vcvars
echo [ERROR] Visual Studio 2022 C++ build tools (vcvars) not found.
echo Install "Desktop development with C++" and run this script again.
exit /b 1

:run_vcvars
call "%VCVARS%" >nul 2>&1
if not errorlevel 1 goto :compile
echo [ERROR] vcvars failed: %VCVARS%
exit /b 1

:compile
set "SRC=%ROOT%\src"
set "OUT=%ROOT%\build\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"

set "CLFLAGS=/nologo /c /EHsc /MD /utf-8 /O2 /DTY_USE_MSVC_CRT /DTONGYU_FORMAL_BUILD /DUNICODE /D_UNICODE /DWIN32 /D_WINDOWS /W0"
set "MODS=text_service pinyin_engine edit_session candidate_window uv_mode user_dict ime_state status_bar status_actions popup_menu settings_window handwrite_window dictionary_window stroke_recognizer zihui_dict chinese_convert emoji_pinyin"

echo === Compile TongyuIME (%ARCH%) ===
set "OBJS="
for %%M in (%MODS%) do (
  echo [CC] %%M.cpp
  cl %CLFLAGS% /Fo"%OUT%\%%M.obj" "%SRC%\%%M.cpp"
  if errorlevel 1 goto :fail
  set "OBJS=!OBJS! "%OUT%\%%M.obj""
)

if /i "%ARCH%"=="x64" set "MACHINE=x64"
if /i "%ARCH%"=="x86" set "MACHINE=x86"
echo === Link TongyuIME.dll (%MACHINE%) ===
link /nologo /dll /machine:%MACHINE% /out:"%OUT%\TongyuIME.dll" /implib:"%OUT%\TongyuIME.lib" /def:"%SRC%\exports.def" !OBJS! ole32.lib oleaut32.lib uuid.lib user32.lib kernel32.lib advapi32.lib gdi32.lib
if errorlevel 1 goto :fail

if not exist "%OUT%\RimeData" mkdir "%OUT%\RimeData"
xcopy /D /Y /I "%ROOT%\data\RimeData\*" "%OUT%\RimeData\" >nul
if errorlevel 1 goto :fail

echo [OK] Built: %OUT%\TongyuIME.dll
exit /b 0

:fail
echo [ERROR] Build failed (%ARCH%).
exit /b 1
