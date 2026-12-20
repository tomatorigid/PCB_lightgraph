@echo off
rem ===========================================================================
rem  Build every Qt unit-test suite under tests\ (13 suites).
rem
rem  Usage:  scripts\build-tests.bat [--run]
rem          --run   also execute each suite offscreen and print its Totals line
rem
rem  Refresh list from the .pro files actually present in tests\.
rem
rem  Overrides: QTDIR (Qt kit root), VCVARS (vcvars64.bat full path)
rem ===========================================================================
setlocal EnableDelayedExpansion

set "RUN_TESTS=0"
if /i "%~1"=="--run" set "RUN_TESTS=1"

set "ROOT=%~dp0.."
pushd "%ROOT%" || exit /b 1

rem ---------- locate Qt ----------
if "%QTDIR%"=="" (
    for %%D in (
        "C:\Qt\6.9.3\msvc2022_64"
        "C:\software\Qt\6.9.3\msvc2022_64"
        "D:\Qt\6.9.3\msvc2022_64"
    ) do (
        if exist "%%~D\bin\qmake.exe" if "!QTDIR!"=="" set "QTDIR=%%~D"
    )
)
if "%QTDIR%"=="" (
    echo [ERROR] Qt not found. Set QTDIR.
    popd & exit /b 2
)

rem ---------- load MSVC ----------
if "%VCVARS%"=="" (
    for %%P in (
        "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    ) do (
        if exist "%%~P" if "!VCVARS!"=="" set "VCVARS=%%~P"
    )
)
if "%VCVARS%"=="" (
    echo [ERROR] vcvars64.bat not found. Set VCVARS.
    popd & exit /b 3
)
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [ERROR] vcvars64.bat failed
    popd & exit /b 3
)
set "PATH=%QTDIR%\bin;%PATH%"

rem ---------- build each suite ----------
set /a built=0
set /a failed=0
for %%P in (tests\*.pro) do (
    set "PRO=%%~fP"
    set "NAME=%%~nP"
    if not exist "build-tests\!NAME!" mkdir "build-tests\!NAME!"
    pushd "build-tests\!NAME!"
    qmake "!PRO!" CONFIG+=release >nul
    if errorlevel 1 (
        echo [FAIL] qmake   !NAME!
        set /a failed+=1
    ) else (
        nmake /NOLOGO >nul 2>&1
        if errorlevel 1 (
            echo [FAIL] nmake   !NAME!
            set /a failed+=1
        ) else (
            set /a built+=1
            echo [ OK ] !NAME!
        )
    )
    popd
)

echo.
echo Built !built! suite^(s^), failed !failed!.
if "!RUN_TESTS!"=="1" (
    echo.
    echo ---- running ----
    for %%P in (tests\*.pro) do (
        set "NAME=%%~nP"
        set "EXE=build-tests\!NAME!\release\!NAME!.exe"
        if exist "!EXE!" (
            pushd "build-tests\!NAME!\release"
            set "QT_QPA_PLATFORM=offscreen"
            "!NAME!.exe" -o out.txt -txt >nul 2>&1
            for /f "delims=" %%L in ('findstr /c:"Totals:" out.txt') do echo !NAME!: %%L
            popd
        )
    )
)

popd
if !failed! GTR 0 exit /b 5
endlocal
exit /b 0
