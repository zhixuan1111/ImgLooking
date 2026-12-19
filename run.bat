@echo off
rem Start ImgLooking (adds Qt DLLs to PATH automatically)
setlocal
set QTDIR=E://Qt//5.15.2//mingw81_64
set TOOLCHAIN=E://Qt//Tools//mingw810_64
set PATH=%QTDIR%\bin;%TOOLCHAIN%\bin;%PATH%
if not exist "%~dp0build\ImgLooking.exe" (
    echo Not built yet. Run build.bat first.
    pause
    exit /b 1
)
start "" "%~dp0build\ImgLooking.exe" %*
endlocal
