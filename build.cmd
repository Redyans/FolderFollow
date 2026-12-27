@echo off
setlocal EnableExtensions DisableDelayedExpansion
if not "%~2"=="" goto usage
if not "%~1"=="" if /i not "%~1"=="build" goto usage
pushd "%~dp0" || exit /b 1

if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto compile
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto missing
set "VSROOT="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT goto missing
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || goto failed

:compile
if not exist "build\" mkdir "build" || goto failed
rc /nologo /i . /i src /i assets /fo build\FolderFollow.res src\FolderFollow.rc || goto failed
cl /nologo /std:c++17 /permissive- /utf-8 /W4 /WX /EHsc /DNDEBUG /DUNICODE /D_UNICODE /DNOMINMAX ^
    /O1 /GL /Gw /Gy /GR- /MT /Fobuild\ src\*.cpp build\FolderFollow.res /Febuild\FolderFollow.exe ^
    /link /MACHINE:X64 /SUBSYSTEM:WINDOWS /LTCG /INCREMENTAL:NO /OPT:REF,ICF /DYNAMICBASE /NXCOMPAT ^
    /HIGHENTROPYVA /MANIFEST:EMBED /MANIFESTUAC:"level='asInvoker' uiAccess='false'" ^
    advapi32.lib gdi32.lib user32.lib comctl32.lib shell32.lib ole32.lib oleaut32.lib ^
    oleacc.lib uuid.lib shlwapi.lib uiautomationcore.lib || goto failed
echo Built "%CD%\build\FolderFollow.exe"
if /i "%~1"=="build" goto done

rem Preserve a running copy, including one launched from a portable directory.
set "OUTPUT=dist"
"%SystemRoot%\System32\tasklist.exe" /fi "IMAGENAME eq FolderFollow.exe" /nh | "%SystemRoot%\System32\find.exe" /i "FolderFollow.exe" >nul
if errorlevel 2 goto failed
if not errorlevel 1 (
    set "OUTPUT=build\pending-%RANDOM%-%RANDOM%"
    echo FolderFollow is running. Keeping dist unchanged.
)
if not exist "%OUTPUT%\" mkdir "%OUTPUT%" || goto failed
copy /b /y "build\FolderFollow.exe" "%OUTPUT%\FolderFollow.exe" >nul || goto failed
echo Published "%CD%\%OUTPUT%\FolderFollow.exe"

:done
popd
exit /b 0

:missing
echo Install Visual Studio C++ x64 Build Tools and Windows SDK.
:failed
popd
exit /b 1

:usage
echo Usage: build.cmd [build]
exit /b 2
