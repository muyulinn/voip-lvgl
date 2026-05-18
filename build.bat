@echo off
title ipcall — build (MSYS2 UCRT64)
set "MSYS2=C:\msys64"
set "BASH=%MSYS2%\usr\bin\bash.exe"

if not exist "%BASH%" (
    echo [ERROR] MSYS2 not found at %MSYS2%
    echo         Install MSYS2 or edit the MSYS2 variable in this file.
    pause
    exit /b 1
)

rem Convert Windows path to MSYS2 POSIX path
for /f "delims=" %%P in ('"%BASH%" -c "cygpath -u \"%~dp0\""') do set "POSIX_DIR=%%P"

set MSYSTEM=UCRT64
"%BASH%" --login -c "cd \"%POSIX_DIR%\" && bash build.sh"
set BUILD_EXIT=%ERRORLEVEL%

echo.
if %BUILD_EXIT% neq 0 (
    echo [FAILED] Build exited with code %BUILD_EXIT%
) else (
    echo [OK] Build completed.
)
pause
exit /b %BUILD_EXIT%
