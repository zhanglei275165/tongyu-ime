@echo off
setlocal EnableExtensions
set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"

set "VCVARS="
set "VSROOT="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if defined VSROOT set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "D:\VSBuildTools2022\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=D:\VSBuildTools2022\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS (
  echo [ERROR] Visual Studio 2022 C++ build tools not found.
  exit /b 1
)
call "%VCVARS%" >nul 2>&1

set "SRC=%ROOT%\src"
set "OUT=%ROOT%\build\tests"
if not exist "%OUT%" mkdir "%OUT%"

set "CL=/nologo /EHsc /MD /utf-8 /DUNICODE /D_UNICODE"
set "DEPS=%SRC%\pinyin_engine.cpp %SRC%\user_dict.cpp %SRC%\ime_state.cpp"

echo [TEST 1/4] test_segment
cl %CL% "%ROOT%\tests\test_segment.cpp" %DEPS% /Fe:"%OUT%\test_segment.exe" /Fo"%OUT%\\"
if errorlevel 1 exit /b 1

echo [TEST 2/4] test_candidates
cl %CL% "%ROOT%\tests\test_candidates.cpp" %DEPS% "%SRC%\emoji_pinyin.cpp" /Fe:"%OUT%\test_candidates.exe" /Fo"%OUT%\\"
if errorlevel 1 exit /b 1

echo [TEST 3/4] test_sentence_memory
cl %CL% "%ROOT%\tests\test_sentence_memory.cpp" %DEPS% /Fe:"%OUT%\test_sentence_memory.exe" /Fo"%OUT%\\"
if errorlevel 1 exit /b 1

set "TONGYU_DATA_DIR=%ROOT%\data\RimeData"
set "APPDATA=%OUT%\isolated_appdata"
if not exist "%APPDATA%" mkdir "%APPDATA%"

"%OUT%\test_segment.exe"
if errorlevel 1 exit /b 1
"%OUT%\test_candidates.exe"
if errorlevel 1 exit /b 1
"%OUT%\test_sentence_memory.exe"
if errorlevel 1 exit /b 1
echo [TEST 4/4] test_abbrev_tail
cl %CL% "%ROOT%\tests\test_abbrev_tail.cpp" %DEPS% /Fe:"%OUT%\test_abbrev_tail.exe" /Fo"%OUT%\\"
if errorlevel 1 exit /b 1

echo --- Running tests ---

exit /b 0
