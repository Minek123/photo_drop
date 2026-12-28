@echo off
rem Builds ..\photo_drop_bc45.exe with Borland C++ 4.5 from C:\bin\CC\BC45
setlocal
set PATH=C:\bin\CC\BC45\BIN;%PATH%
set OUT=%TEMP%\photo_drop_bc45_build
if not exist "%OUT%" mkdir "%OUT%"
pushd "%~dp0"
bcc32 -P -WC -WM -O2 -w-ccc -IC:\bin\CC\BC45\INCLUDE -LC:\bin\CC\BC45\LIB -n"%OUT%" -ephoto_drop_bc45.exe photo_drop.c
if errorlevel 1 goto fail
copy /y "%OUT%\photo_drop_bc45.exe" "%~dp0..\photo_drop_bc45.exe" >nul
if errorlevel 1 goto fail
rmdir /s /q "%OUT%"
popd
echo Built photo_drop_bc45.exe
exit /b 0
:fail
popd
echo BUILD FAILED
exit /b 1
