@echo off
REM One-shot configure + build for TokenBall Windows client.
REM Run from a "x64 Native Tools Command Prompt for VS 2022" shell (for Ninja)
REM or a plain cmd (the Visual Studio 17 2022 generator handles tooling itself).

setlocal ENABLEDELAYEDEXPANSION

set BUILD_DIR=build
set CONFIG=Release
set GENERATOR=Visual Studio 17 2022

if "%1"=="ninja" (
    set GENERATOR=Ninja
)

if "%2"=="dcomp" (
    set EXTRA=-DTOKENBALL_USE_DCOMP=ON
) else (
    set EXTRA=
)

cmake -S . -B %BUILD_DIR% -G "%GENERATOR%" -A x64 -DCMAKE_BUILD_TYPE=%CONFIG% %EXTRA%
if errorlevel 1 goto :fail

cmake --build %BUILD_DIR% --config %CONFIG% -j
if errorlevel 1 goto :fail

echo.
echo Build OK. Artifacts:
echo   %BUILD_DIR%\%CONFIG%\TokenBall.exe
echo   %BUILD_DIR%\%CONFIG%\tokenball_cli.exe
exit /b 0

:fail
echo Build FAILED.
exit /b 1
