@echo off
rem ===========================================================================
rem  PCB_lightgraph build + package (Windows / MSVC / Qt6)
rem
rem  Usage:  scripts\build-and-package.bat [buildDir] [distDir]
rem  Defaults: buildDir=build-package  distDir=dist
rem
rem  Requirements (must be installed by the user):
rem    - Qt 6.9.x msvc2022_64 kit
rem      NOTE: Qt 6.5.x is NOT compatible with MSVC 14.4x+ (link errors around
rem      QList/stdext). Do not pair Qt 6.5.x with a recent MSVC.
rem    - Visual Studio 2022/2026 build tools (MSVC + Windows SDK)
rem
rem  Overrides:
rem    QTDIR   Qt kit root containing bin\qmake.exe
rem    VCVARS  full path to vcvars64.bat
rem ===========================================================================
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
pushd "%ROOT%" || exit /b 1

set "BUILD_DIR=%~1"
if "%BUILD_DIR%"=="" set "BUILD_DIR=build-package"
set "DIST_DIR=%~2"
if "%DIST_DIR%"=="" set "DIST_DIR=dist"

rem ---------- 1. locate Qt ----------
if "%QTDIR%"=="" (
    for %%D in (
        "C:\Qt\6.9.3\msvc2022_64"
        "C:\software\Qt\6.9.3\msvc2022_64"
        "D:\Qt\6.9.3\msvc2022_64"
        "C:\Qt\6.9.2\msvc2022_64"
    ) do (
        if exist "%%~D\bin\qmake.exe" if "!QTDIR!"=="" set "QTDIR=%%~D"
    )
)
if "%QTDIR%"=="" (
    echo [ERROR] Qt not found. Set QTDIR to the kit dir containing bin\qmake.exe
    popd & exit /b 2
)
if not exist "%QTDIR%\bin\qmake.exe" (
    echo [ERROR] No bin\qmake.exe under QTDIR=%QTDIR%
    popd & exit /b 2
)
echo [1/4] Qt = %QTDIR%

rem ---------- 2. load MSVC environment ----------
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
    echo [ERROR] vcvars64.bat not found. Set VCVARS to its full path.
    popd & exit /b 3
)
echo [2/4] MSVC = %VCVARS%
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [ERROR] vcvars64.bat failed
    popd & exit /b 3
)
set "PATH=%QTDIR%\bin;%PATH%"

rem ---------- 3. qmake + nmake ----------
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"
pushd "%BUILD_DIR%"
if errorlevel 1 (popd & exit /b 4)
if exist Makefile del /q Makefile
echo [3/4] qmake ...
qmake "%ROOT%\PCB_lightgraph.pro" CONFIG+=release
if errorlevel 1 (
    echo [ERROR] qmake failed
    popd & popd & exit /b 4
)
echo [3/4] nmake ...
nmake /NOLOGO
if errorlevel 1 (
    echo [ERROR] nmake failed
    popd & popd & exit /b 5
)

set "EXE="
if exist "release\PCB_lightgraph.exe" set "EXE=%CD%\release\PCB_lightgraph.exe"
if "!EXE!"=="" if exist "PCB_lightgraph.exe" set "EXE=%CD%\PCB_lightgraph.exe"
if "!EXE!"=="" (
    echo [ERROR] PCB_lightgraph.exe not found after build
    popd & popd & exit /b 5
)
echo       exe = !EXE!
popd

rem ---------- 4. windeployqt ----------
if exist "%DIST_DIR%" rmdir /s /q "%DIST_DIR%"
mkdir "%DIST_DIR%"
if errorlevel 1 (popd & exit /b 6)
copy /y "!EXE!" "%DIST_DIR%\" >nul
if errorlevel 1 (
    echo [ERROR] failed to copy exe
    popd & exit /b 6
)
echo [4/4] windeployqt ...
"%QTDIR%\bin\windeployqt.exe" --release --no-translations --no-system-d3d-compiler "%DIST_DIR%\PCB_lightgraph.exe"
if errorlevel 1 (
    echo [ERROR] windeployqt failed
    popd & exit /b 7
)

echo.
rem ---------- 5. staleness guard ----------
rem  This script rebuilds from the CURRENT tree, so a stale dist/ means someone
rem  edited sources after packaging. Stamp HEAD next to the exe so a later check
rem  can tell whether the package still matches the source.
for /f "delims=" %%C in ('git -C "%ROOT%" rev-parse --short HEAD 2^>nul') do set "HEADCOMMIT=%%C"
if not "%HEADCOMMIT%"=="" (
    > "%DIST_DIR%\BUILD_COMMIT.txt" echo %HEADCOMMIT%
) else (
    echo [5/5] git not available; skipped commit stamp
)

echo [DONE] distributable: %CD%\%DIST_DIR%
echo        Verify by running %DIST_DIR%\PCB_lightgraph.exe (Qt install not required).
echo        Run scripts\check-dist-freshness.bat to confirm the package matches HEAD.
echo        For software OpenGL fallback, copy opengl32sw.dll into that folder manually.
popd
endlocal
exit /b 0
