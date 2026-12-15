@echo off
rem webc build entry for Windows (MinGW/MSYS2).
rem
rem Mirrors build.sh: compile nob if it is not there yet, then let nob drive
rem the rest of the build (tt templates, tailwind, sqlite3, coroutine, webc).
rem Run it from the repository root.
rem
rem Requirements on PATH:
rem   gcc            MinGW-w64 (x86_64-w64-mingw32-gcc or the MSYS2 gcc)
rem   tailwindcss-windows-x64.exe   the tailwind v4 CLI for this platform
rem Optional (features turn on when present):
rem   pkg-config     with libmariadb / openssl .pc files
rem
rem Tests stay POSIX-only: test/run.sh needs bash + python3 (Git Bash or
rem WSL run it); `webc serve` itself does not.

setlocal
if not exist "build\bin" mkdir "build\bin"

if exist "build\bin\nob.exe" goto run_nob

gcc -O3 -Wall -Wextra -o "build\bin\nob.exe" nob.c
if errorlevel 1 (
    echo FAILED: could not compile nob.c - is gcc on PATH?
    exit /b 1
)

:run_nob
"build\bin\nob.exe"
exit /b %errorlevel%
