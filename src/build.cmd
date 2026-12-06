@echo off
setlocal
cd /d "%~dp0"
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    echo Open the x64 Native Tools Command Prompt for VS 2022 first.
    exit /b 1
)
if not exist build mkdir build
rc /nologo /c65001 /fo build\RealClock.res RealClock.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /utf-8 /O2 /MT /W4 /Fobuild\ /Febuild\RealClock.exe main.cpp network.cpp settings.cpp appearance.cpp tray_icon.cpp build\RealClock.res /link /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib shell32.lib advapi32.lib ws2_32.lib bcrypt.lib dwmapi.lib comctl32.lib uxtheme.lib shcore.lib
if errorlevel 1 exit /b 1
echo Built "%CD%\build\RealClock.exe"
