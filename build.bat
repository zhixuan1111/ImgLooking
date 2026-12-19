@echo off
rem One-shot build for ImgLooking (C++ / Qt 5.15.2 MinGW 8.1)
setlocal
set QTDIR=E://Qt//5.15.2//mingw81_64
set TOOLCHAIN=E://Qt//Tools//mingw810_64
set NINJA=E://Qt//Tools//Ninja

if not exist build (
    echo [1/2] Configuring CMake...
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=%QTDIR% -DCMAKE_CXX_COMPILER=%TOOLCHAIN%\bin\g++.exe -DCMAKE_MAKE_PROGRAM=%NINJA%\ninja.exe
    if errorlevel 1 exit /b 1
)
echo [2/2] Building...
cmake --build build
if errorlevel 1 exit /b 1

rem Qt 5.15 uses OpenSSL 1.1 for HTTPS (AI OCR / translate). Qt does not ship
rem it, so copy a set next to build\ImgLooking.exe for local runs.
set OPENSSL_SRC=E:\Qt\5.15.2\mingw81_64\bin
if not exist "%OPENSSL_SRC%\libssl-1_1-x64.dll" set OPENSSL_SRC=E:\Qt\Tools\QtCreator\bin
if exist "%OPENSSL_SRC%\libssl-1_1-x64.dll" (
    copy /y "%OPENSSL_SRC%\libssl-1_1-x64.dll" "%~dp0build" >nul
    copy /y "%OPENSSL_SRC%\libcrypto-1_1-x64.dll" "%~dp0build" >nul
) else (
    echo [WARN] OpenSSL 1.1 runtime not found - HTTPS ^(AI^) will not work.
)
echo.
echo Done: build\ImgLooking.exe  (start it with run.bat)
endlocal
