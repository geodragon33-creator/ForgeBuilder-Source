@echo off
rem ==========================================================
rem  Forge Builder - builds bin\forge.exe and bin\forge-app.exe
rem  Double-click this file. Uses Visual Studio 2022 C++ tools.
rem ==========================================================
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
  echo Visual Studio C++ build tools were not found.
  pause
  exit /b 1
)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul

if not exist bin mkdir bin
if not exist build\lua mkdir build\lua
if not exist build\engine mkdir build\engine

set "TP=thirdparty"
if defined FORGE_DEPENDENCY_ROOT set "TP=%FORGE_DEPENDENCY_ROOT%"
if not exist "%TP%\filament\lib\x86_64\mt\filament.lib" (
  echo Build dependencies are missing. Follow docs\BUILDING.md.
  if "%1"=="" pause
  exit /b 1
)
set INC=/I"%TP%\SDL3\include" /I"%TP%\SDL3_ttf\include" /I"%TP%\SDL3_image\include" /I"%TP%\lua" /I"%TP%\filament\include" /I"%TP%\SDL3_mixer\include" /I"%TP%\webview2\include"
set CFLAGS=/nologo /c /O2 /MT /utf-8 /D_CRT_SECURE_NO_WARNINGS

rem ---- Lua (built once) ----
if not exist build\lua.lib (
  echo Building Lua...
  for %%f in ("%TP%\lua\l*.c") do (
    if /i not "%%~nf"=="lua" if /i not "%%~nf"=="ltests" if /i not "%%~nf"=="luac" (
      cl %CFLAGS% /Fobuild\lua\ "%%f" >nul || goto :fail
    )
  )
  lib /nologo /OUT:build\lua.lib build\lua\*.obj || goto :fail
)

rem ---- Engine ----
echo Building engine...
cl %CFLAGS% /EHsc /std:c++20 /W3 /permissive- /DNOMINMAX %INC% /Fobuild\engine\ engine\src\draw.cpp engine\src\lua_api.cpp engine\src\runtime.cpp engine\src\tools.cpp engine\src\render3d.cpp engine\src\audio.cpp engine\src\web.cpp engine\src\net.cpp engine\src\extras.cpp engine\src\desktop.cpp engine\src\main.cpp || goto :fail
cl %CFLAGS% /EHsc /std:c++20 /W3 %INC% /DFORGE_WINDOWED /Fobuild\engine\main_app.obj engine\src\main.cpp || goto :fail
rc /nologo /fo build\forge.res engine\res\forge.rc || goto :fail

set OBJS=build\engine\draw.obj build\engine\lua_api.obj build\engine\runtime.obj build\engine\tools.obj build\engine\render3d.obj build\engine\audio.obj build\engine\web.obj build\engine\net.obj build\engine\extras.obj build\engine\desktop.obj
set FL=%TP%\filament\lib\x86_64\mt
set FILAMENT=/LIBPATH:"%FL%" gltfio_core.lib uberarchive.lib filament.lib backend.lib bluegl.lib bluevk.lib filabridge.lib filaflat.lib utils.lib geometry.lib smol-v.lib ibl-lite.lib ktxreader.lib image.lib basis_transcoder.lib stb.lib dracodec.lib meshoptimizer.lib mikktspace.lib uberzlib.lib zstd.lib abseil.lib perfetto.lib
set LIBS=build\lua.lib "%TP%\SDL3\lib\x64\SDL3.lib" "%TP%\SDL3_ttf\lib\x64\SDL3_ttf.lib" "%TP%\SDL3_image\lib\x64\SDL3_image.lib" "%TP%\SDL3_mixer\lib\x64\SDL3_mixer.lib" %FILAMENT% user32.lib shell32.lib gdi32.lib opengl32.lib shlwapi.lib ole32.lib oleaut32.lib advapi32.lib ws2_32.lib version.lib dwmapi.lib "%TP%\webview2\lib\x64\WebView2LoaderStatic.lib" build\forge.res

rem Programs that are running (e.g. Claude using "forge mcp", Forge Hub, widgets) can't be overwritten,
rem but they can be renamed: move them aside, then clean up old copies that are no longer in use.
del /q bin\*.old-*.exe >nul 2>&1
for %%e in (forge forge-app ForgeHub) do if exist bin\%%e.exe move /y bin\%%e.exe bin\%%e.old-%RANDOM%%RANDOM%.exe >nul 2>&1

link /nologo /OPT:REF /IGNORE:4099 /IGNORE:4098 /OUT:bin\forge.exe /SUBSYSTEM:CONSOLE %OBJS% build\engine\main.obj %LIBS% || goto :fail
link /nologo /OPT:REF /IGNORE:4099 /IGNORE:4098 /OUT:bin\forge-app.exe /SUBSYSTEM:WINDOWS %OBJS% build\engine\main_app.obj %LIBS% || goto :fail

copy /y "%TP%\SDL3\lib\x64\SDL3.dll" bin\ >nul 2>&1
copy /y "%TP%\SDL3_ttf\lib\x64\SDL3_ttf.dll" bin\ >nul 2>&1
copy /y "%TP%\SDL3_image\lib\x64\SDL3_image.dll" bin\ >nul 2>&1
copy /y "%TP%\SDL3_mixer\lib\x64\SDL3_mixer.dll" bin\ >nul 2>&1
copy /y "%TP%\SDL3_mixer\lib\x64\optional\*.dll" bin\ >nul 2>&1
if not exist bin\assets\ibl mkdir bin\assets\ibl
copy /y "%TP%\filament\bin\assets\ibl\lightroom_14b\lightroom_14b_ibl.ktx" bin\assets\ibl\default_ibl.ktx >nul
copy /y "%TP%\filament\bin\assets\ibl\lightroom_14b\lightroom_14b_skybox.ktx" bin\assets\ibl\default_skybox.ktx >nul

rem ---- engine Lua libraries (require "forge.ui") ----
xcopy /E /I /Y /Q engine\lua bin\lua >nul

rem ---- Forge Hub launcher: a copy of the runtime that opens the hub project ----
copy /y bin\forge-app.exe bin\ForgeHub.exe >nul
> bin\ForgeHub.project echo ..\hub
bin\forge.exe icon bin\ForgeHub.exe engine\res\forge_icon.png >nul

echo.
echo  Build OK:  %CD%\bin\forge.exe
echo  Hub:       %CD%\bin\ForgeHub.exe
echo.
if "%1"=="" pause
exit /b 0

:fail
echo.
echo  BUILD FAILED - see the messages above.
if "%1"=="" pause
exit /b 1
