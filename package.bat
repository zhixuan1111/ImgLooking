@echo off
rem Build release and deploy a portable folder (exe + Qt DLLs, NOT one big exe).
rem Output: dist\ImgLooking\ImgLooking.exe  +  dist\ImgLooking-win64.zip
rem Note: windeployqt misdetects MinGW Qt plugins as debug builds, so we copy
rem the runtime by hand - smaller and fully predictable.
setlocal
set QTDIR=E:\Qt\5.15.2\mingw81_64
set MINGW=E:\Qt\Tools\mingw810_64\bin
set OUTDIR=%~dp0dist\ImgLooking

echo [1/3] Building (Release)...
call "%~dp0build.bat"
if errorlevel 1 exit /b 1

echo [2/3] Deploying runtime...
if exist "%OUTDIR%" rmdir /s /q "%OUTDIR%"
mkdir "%OUTDIR%" 2>nul
mkdir "%OUTDIR%\platforms" 2>nul
mkdir "%OUTDIR%\imageformats" 2>nul
mkdir "%OUTDIR%\iconengines" 2>nul
copy /y "%~dp0build\ImgLooking.exe" "%OUTDIR%" >nul
if errorlevel 1 exit /b 1
copy /y "%QTDIR%\bin\Qt5Core.dll"    "%OUTDIR%" >nul || exit /b 1
copy /y "%QTDIR%\bin\Qt5Gui.dll"     "%OUTDIR%" >nul || exit /b 1
copy /y "%QTDIR%\bin\Qt5Widgets.dll" "%OUTDIR%" >nul || exit /b 1
copy /y "%QTDIR%\bin\Qt5Svg.dll"     "%OUTDIR%" >nul || exit /b 1
copy /y "%QTDIR%\bin\Qt5Network.dll" "%OUTDIR%" >nul || exit /b 1
rem merman native Mermaid renderer (optional; app falls back to mmdc if missing)
if exist "%~dp0build\merman_ffi.dll" copy /y "%~dp0build\merman_ffi.dll" "%OUTDIR%" >nul
rem OpenSSL 1.1 runtime: Qt 5.15 needs it for every HTTPS request. Without it
rem all HTTPS calls fail with "TLS initialization failed". Qt's own package does
rem not ship it, so take the copy bundled with QtCreator.
set OPENSSL_SRC=%QTDIR%\bin
if not exist "%OPENSSL_SRC%\libssl-1_1-x64.dll" set OPENSSL_SRC=E:\Qt\Tools\QtCreator\bin
if not exist "%OPENSSL_SRC%\libssl-1_1-x64.dll" (
    echo [ERROR] OpenSSL 1.1 runtime not found ^(libssl-1_1-x64.dll^)
    echo         AI HTTPS requests would fail with "TLS initialization failed".
    exit /b 1
)
copy /y "%OPENSSL_SRC%\libssl-1_1-x64.dll"    "%OUTDIR%" >nul || exit /b 1
copy /y "%OPENSSL_SRC%\libcrypto-1_1-x64.dll" "%OUTDIR%" >nul || exit /b 1
copy /y "%MINGW%\libgcc_s_seh-1.dll"  "%OUTDIR%" >nul || exit /b 1
copy /y "%MINGW%\libstdc++-6.dll"     "%OUTDIR%" >nul || exit /b 1
copy /y "%MINGW%\libwinpthread-1.dll" "%OUTDIR%" >nul || exit /b 1
copy /y "%QTDIR%\plugins\platforms\qwindows.dll" "%OUTDIR%\platforms" >nul || exit /b 1
for %%p in (qgif qico qjpeg qsvg qwebp qtiff qwbmp qtga qicns) do (
    copy /y "%QTDIR%\plugins\imageformats\%%p.dll" "%OUTDIR%\imageformats" >nul || exit /b 1
)
copy /y "%QTDIR%\plugins\iconengines\qsvgicon.dll" "%OUTDIR%\iconengines" >nul || exit /b 1

echo [3/3] Packing zip...
powershell -NoProfile -Command "Compress-Archive -Path '%OUTDIR%' -DestinationPath '%~dp0dist\ImgLooking-win64.zip' -Force"

echo.
echo Done: %OUTDIR%\ImgLooking.exe
echo Zip : %~dp0dist\ImgLooking-win64.zip
endlocal
