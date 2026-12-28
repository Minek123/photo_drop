@echo off
setlocal
"C:\bin\mingw64\bin\gcc.exe" -O2 -municode "%~dp0photo_drop.c" -o "%~dp0..\photo_drop.exe" -lws2_32 -lbcrypt
exit /b %errorlevel%
