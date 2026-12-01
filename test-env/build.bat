@echo off
rem Builds the Sen example packages used by the tests into test-env\build\bin.
rem Requires: SEN_RELEASE_DIR, Visual Studio with the MSVC toolset used by the Sen release (default 14.44).
setlocal
if "%SEN_MSVC_TOOLSET%"=="" set SEN_MSVC_TOOLSET=14.44
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VSROOT=%%i
call "%VSROOT%\VC\Auxiliary\Build\vcvarsall.bat" x64 -vcvars_ver=%SEN_MSVC_TOOLSET% >nul || exit /b 1
set PATH=%SEN_RELEASE_DIR%\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cd /d "%~dp0"
if not exist build\build.ninja (
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
)
cmake --build build %* || exit /b 1
