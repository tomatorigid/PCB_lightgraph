@echo off
rem ===========================================================================
rem  Check whether dist\ still matches the current source tree.
rem
rem  Exit codes: 0 = fresh, 1 = stale or missing, 2 = cannot determine (no git)
rem
rem  Why: packaging runs from whatever the tree looks like at that moment. If
rem  sources change afterwards, dist\ silently keeps shipping the old build.
rem  This happened twice (rounds 49 and 54), so it is checked, not remembered.
rem ===========================================================================
setlocal
pushd "%~dp0.." || exit /b 2

set "DIST_DIR=dist"
if not "%~1"=="" set "DIST_DIR=%~1"

if not exist "%DIST_DIR%\PCB_lightgraph.exe" (
    echo STALE: %DIST_DIR%\PCB_lightgraph.exe not found
    popd & exit /b 1
)

set "HEADCOMMIT="
for /f "delims=" %%C in ('git rev-parse --short HEAD 2^>nul') do set "HEADCOMMIT=%%C"
if "%HEADCOMMIT%"=="" (
    echo UNKNOWN: git not available, cannot compare
    popd & exit /b 2
)

set "STAMPED="
if exist "%DIST_DIR%\BUILD_COMMIT.txt" (
    for /f "usebackq delims=" %%S in ("%DIST_DIR%\BUILD_COMMIT.txt") do set "STAMPED=%%S"
)

if "%STAMPED%"=="" (
    echo STALE: %DIST_DIR%\ has no BUILD_COMMIT.txt, rebuild with scripts\build-and-package.bat
    popd & exit /b 1
)

rem  Compare against the last commit that touched production sources, not just HEAD:
rem  doc-only commits do not change the binary.
set "CODESHA="
rem  Tests never enter the package: a test-only commit must not make dist look stale.
for /f "delims=" %%H in ('git log -1 --format^=%%h -- "*.cpp" "*.h" ":(exclude)tests/*" 2^>nul') do set "CODESHA=%%H"

echo dist stamped at   : %STAMPED%
echo HEAD               : %HEADCOMMIT%
echo last code commit   : %CODESHA%

rem  Correct test: the package is fresh when the last source change is an ANCESTOR of
rem  the stamped commit (i.e. that change is already inside the build). Comparing only
rem  for equality reported a false STALE whenever a doc/test commit came after packaging.
git merge-base --is-ancestor "%CODESHA%" "%STAMPED%" >nul 2>&1
if not errorlevel 1 (
    echo FRESH ^(all source changes up to %CODESHA% are included^)
    popd & exit /b 0
)

echo STALE: %DIST_DIR%\ predates source change %CODESHA%; rebuild with scripts\build-and-package.bat
popd
exit /b 1