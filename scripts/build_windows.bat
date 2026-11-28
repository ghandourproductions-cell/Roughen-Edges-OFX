@echo off
rem Build and install the plug-in for DaVinci Resolve on Windows.
rem Needs: Visual Studio 2019/2022 (or Build Tools) with "Desktop development with C++", and CMake.
rem Run from an *Administrator* "x64 Native Tools Command Prompt for VS" so the install step can write to Program Files.
cd /d "%~dp0\.."
cmake -S . -B build -A x64 || goto :error
cmake --build build --config Release --parallel || goto :error
set DEST=C:\Program Files\Common Files\OFX\Plugins
if not exist "%DEST%" mkdir "%DEST%"
if exist "%DEST%\RoughenEdges.ofx.bundle" rmdir /s /q "%DEST%\RoughenEdges.ofx.bundle"
xcopy /e /i /y "build\RoughenEdges.ofx.bundle" "%DEST%\RoughenEdges.ofx.bundle" || goto :error
echo Done. Restart DaVinci Resolve.
goto :eof
:error
echo Build or install failed.
exit /b 1
