@echo off
rem Native Inkwell Files build for Windows (clang-cl 23+, no CMake, no third-party dependencies).
rem   build.bat                       debug: build\debug\files.exe (ASan + UBSan, IW_DEBUG=1, IW_DEV=1)
rem   build.bat debug                 same as build.bat
rem   build.bat release               lean stripped shipping build\release\files.exe (IW_DEBUG=0, IW_DEV=0)
rem   build.bat tests [filter...]     build and run build\tests\debug\files_tests.exe
rem   build.bat debug tests [...]     same as build.bat tests
rem   build.bat release tests [...]   build and run build\tests\release\files_tests.exe
rem
rem Environment:
rem   INKWELL_DIR      path to inkwell checkout (default: deps\inkwell)
rem   IW_LLVM          optional LLVM 23+ bin folder (e.g. %LOCALAPPDATA%\Programs\clang+llvm-23.1.7-x86_64-pc-windows-msvc\bin)
rem   IW_APP_VERSION   optional version string baked into IW_APP_VERSION (default: 0.1.0-dev)
rem
rem Never name a variable LINK or CL here: link.exe, lld-link and clang-cl read those as extra options.
setlocal disabledelayedexpansion
cd /d "%~dp0"
setlocal enabledelayedexpansion

set CONFIG=debug
if /i "%~1"=="release" set CONFIG=release
set TESTS_ONLY=
set TEST_ARGS=
if /i "%~1"=="tests" set TESTS_ONLY=1
if /i "%~2"=="tests" if /i "%~1"=="release" set TESTS_ONLY=1
if /i "%~2"=="tests" if /i "%~1"=="debug" set TESTS_ONLY=1
if defined TESTS_ONLY call :test_args %*

if not defined INKWELL_DIR set "INKWELL_DIR=deps\inkwell"
if exist "%INKWELL_DIR%\src\inkwell.cpp" goto :inkwell_ok
echo error: Inkwell library not found at "%INKWELL_DIR%\src\inkwell.cpp"
echo Set INKWELL_DIR to an inkwell checkout or place it at deps\inkwell.
exit /b 1
:inkwell_ok

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if defined VCToolsInstallDir goto :vs_ok
set VSDIR=
for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if defined VSDIR goto :vs_found
echo error: Visual Studio C++ build tools not found
exit /b 1
:vs_found
call "!VSDIR!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if defined VCToolsInstallDir goto :vs_ok
echo error: vcvars64.bat failed
exit /b 1
:vs_ok

if not exist build mkdir build

set LLVM_BIN=
set LLVM_SKIPPED=
set LLVM_SEEN=0
if defined IW_LLVM (set "LLVM_TRY=!IW_LLVM!" & call :llvm_candidate)
if not defined LLVM_BIN for /f "delims=" %%i in ('where clang-cl 2^>nul') do if not defined LLVM_BIN (set "LLVM_TRY=%%~dpi" & call :llvm_candidate)
if not defined LLVM_BIN for /d %%d in ("%LOCALAPPDATA%\Programs\clang+llvm-*") do (set "LLVM_TRY=%%d\bin" & call :llvm_candidate)
if not defined LLVM_BIN (
  for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath`) do (
    set "LLVM_TRY=%%i\VC\Tools\Llvm\x64\bin"
    call :llvm_candidate
  )
)
if defined LLVM_BIN goto :llvm_ok
if defined LLVM_SKIPPED echo error: clang-cl 23 or newer not found ^(skipped !LLVM_SKIPPED:~2!^).
if not defined LLVM_SKIPPED echo error: clang-cl not found.
echo Set IW_LLVM to the bin folder of LLVM 23.1.7, for example %%LOCALAPPDATA%%\Programs\clang+llvm-23.1.7-x86_64-pc-windows-msvc\bin
exit /b 1
:llvm_ok
set "CC=%LLVM_BIN%\clang-cl.exe"

if defined TESTS_ONLY (
  set "OUT=build\tests\%CONFIG%"
) else (
  set "OUT=build\%CONFIG%"
)
if not exist "%OUT%\gen" mkdir "%OUT%\gen"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"

set "FXC=fxc"
where fxc >nul 2>nul || set "FXC=%WindowsSdkVerBinPath%x64\fxc.exe"
set FXCFLAGS=/nologo /WX /O3 /Qstrip_reflect /Qstrip_debug
set SHADER_STALE=0
if not exist "%OUT%\gen\quad_vs.h" set SHADER_STALE=1
if not exist "%OUT%\gen\quad_vs_plain.h" set SHADER_STALE=1
if not exist "%OUT%\gen\quad_ps.h" set SHADER_STALE=1
if not exist "%OUT%\gen\quad_ps_side_border.h" set SHADER_STALE=1
if not exist "%OUT%\gen\quad_ps_effects.h" set SHADER_STALE=1
if not exist "%OUT%\gen\quad_ps_plain.h" set SHADER_STALE=1
if "!SHADER_STALE!"=="0" (
  for /f %%n in ('xcopy /d /l /y "%INKWELL_DIR%\src\gpu\shaders\*" "%OUT%\gen\shaders\" ^| find /c /i "shaders"') do set SHADER_STALE=%%n
)
if "!SHADER_STALE!"=="0" goto :shaders_done
"%FXC%" %FXCFLAGS% /T vs_4_0 /E vs_main /Vn kQuadVS /Fh "%OUT%\gen\quad_vs.h" "%INKWELL_DIR%\src\gpu\shaders\quad.hlsl" >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T vs_4_0 /E vs_plain /Vn kQuadVSPlain /Fh "%OUT%\gen\quad_vs_plain.h" "%INKWELL_DIR%\src\gpu\shaders\quad.hlsl" >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_main /Vn kQuadPS /Fh "%OUT%\gen\quad_ps.h" "%INKWELL_DIR%\src\gpu\shaders\quad.hlsl" >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_side_border /Vn kQuadPSSideBorder /Fh "%OUT%\gen\quad_ps_side_border.h" "%INKWELL_DIR%\src\gpu\shaders\quad.hlsl" >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_effects /Vn kQuadPSEffects /Fh "%OUT%\gen\quad_ps_effects.h" "%INKWELL_DIR%\src\gpu\shaders\quad.hlsl" >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_plain /Vn kQuadPSPlain /Fh "%OUT%\gen\quad_ps_plain.h" "%INKWELL_DIR%\src\gpu\shaders\quad.hlsl" >nul || exit /b 1
if not exist "%INKWELL_DIR%\tools\check_quad_temps.bat" goto :skip_quad_temps
call "%INKWELL_DIR%\tools\check_quad_temps.bat" "%OUT%\gen\quad_ps_effects.h" 11 || exit /b 1
call "%INKWELL_DIR%\tools\check_quad_temps.bat" "%OUT%\gen\quad_ps.h" 14 || exit /b 1
:skip_quad_temps
xcopy /d /y /q "%INKWELL_DIR%\src\gpu\shaders\*" "%OUT%\gen\shaders\" >nul || exit /b 1
:shaders_done

if "%CONFIG%"=="debug" (
  for /d %%v in ("%LLVM_BIN%\..\lib\clang\*") do (
    if exist "%%v\lib\windows\clang_rt.asan_dynamic-x86_64.dll" copy /y "%%v\lib\windows\clang_rt.asan_dynamic-x86_64.dll" "%OUT%\" >nul
  )
)

"%CC%" --version | findstr /b "clang"

set "BASE_FLAGS=/nologo /std:c++20 /W4 /WX /GR- /EHs-c- /utf-8 /I src /I "%INKWELL_DIR%\src" /I "%OUT%\gen" -fuse-ld=lld -Wno-missing-field-initializers /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS"
if defined IW_APP_VERSION (
  set "BASE_FLAGS=!BASE_FLAGS! /D"IW_APP_VERSION=\"!IW_APP_VERSION!\"""
)

if defined TESTS_ONLY goto :build_tests

set "RC=rc"
where rc >nul 2>nul || set "RC=%WindowsSdkVerBinPath%x64\rc.exe"
"%RC%" /nologo /fo "%OUT%\obj\files.res" assets\files.rc || exit /b 1

if not "%CONFIG%"=="debug" goto :build_release
set "CFLAGS=!BASE_FLAGS! /Z7 /Od /MD /DIW_DEBUG=1 /DIW_DEV=1 -fsanitize=address,undefined -fsanitize-address-use-after-return=always -fno-sanitize-recover=all"
set "RTFLAGS=/nologo -fuse-ld=lld /MD -fsanitize=address,undefined"
set "LFLAGS=/link /DEBUG /INCREMENTAL:NO /STACK:8388608 /SUBSYSTEM:CONSOLE user32.lib gdi32.lib dwmapi.lib"
"%CC%" !CFLAGS! /c src\inkwell_debug.cpp "/Fo%OUT%\obj\inkwell_debug.obj" || exit /b 1
"%CC%" !CFLAGS! /c src\files.cpp "/Fo%OUT%\obj\files.obj" || exit /b 1
"%CC%" !RTFLAGS! "%OUT%\obj\files.obj" "%OUT%\obj\inkwell_debug.obj" "%OUT%\obj\files.res" "/Fe%OUT%\files.exe" !LFLAGS! || exit /b 1
goto :build_app_done

:build_release
set "PREFIX_FLAGS=/clang:-ffile-prefix-map=%CD%=. /clang:-ffile-prefix-map=%INKWELL_DIR%=deps/inkwell"
set "CFLAGS=!BASE_FLAGS! !PREFIX_FLAGS! /O2 /MT /DIW_DEBUG=0 /DIW_DEV=0 /Gw /Gy /clang:-march=x86-64-v2"
set "RTFLAGS=/nologo -fuse-ld=lld /MT"
set "LFLAGS=/link /DEBUG:NONE /INCREMENTAL:NO /STACK:8388608 /OPT:REF /OPT:ICF /ENTRY:iw_entry /alternatename:iw_crt_start=mainCRTStartup "%OUT%\obj\x86_64_v2.obj" /SUBSYSTEM:WINDOWS user32.lib gdi32.lib dwmapi.lib"
"%CC%" /nologo /c /O2 /MT /GS- /W4 /WX !PREFIX_FLAGS! /clang:-march=x86-64 "%INKWELL_DIR%\src\platform\x86_64_v2.cpp" "/Fo%OUT%\obj\x86_64_v2.obj" || exit /b 1
"%CC%" !CFLAGS! /c src\inkwell_ship.cpp "/Fo%OUT%\obj\inkwell_ship.obj" || exit /b 1
"%CC%" !CFLAGS! /c src\files.cpp "/Fo%OUT%\obj\files.obj" || exit /b 1
"%CC%" !RTFLAGS! "%OUT%\obj\files.obj" "%OUT%\obj\inkwell_ship.obj" "%OUT%\obj\files.res" "/Fe%OUT%\files.exe" !LFLAGS! || exit /b 1

:build_app_done
for %%f in ("%OUT%\files.exe") do echo %OUT%\files.exe: %%~zf bytes
exit /b 0

:build_tests
set "TEST_INC=/I tests /I "%INKWELL_DIR%\tests" "/clang:--embed-dir=%INKWELL_DIR%\tests""
if not "%CONFIG%"=="debug" goto :build_tests_release
set "CFLAGS=!BASE_FLAGS! !TEST_INC! /Z7 /Od /MD /DIW_DEBUG=1 /DIW_DEV=1 -fsanitize=address,undefined -fsanitize-address-use-after-return=always -fno-sanitize-recover=all"
set "RTFLAGS=/nologo -fuse-ld=lld /MD -fsanitize=address,undefined"
set "LFLAGS=/link /DEBUG /INCREMENTAL:NO /STACK:8388608 /SUBSYSTEM:CONSOLE user32.lib gdi32.lib dwmapi.lib"
"%CC%" !CFLAGS! /c tests\files_tests.cpp "/Fo%OUT%\obj\files_tests.obj" || exit /b 1
"%CC%" !RTFLAGS! "%OUT%\obj\files_tests.obj" "/Fe%OUT%\files_tests.exe" !LFLAGS! || exit /b 1
goto :run_tests

:build_tests_release
set "CFLAGS=!BASE_FLAGS! !TEST_INC! /Z7 /O2 /MT /DIW_DEBUG=0 /DIW_DEV=1 /Gw /Gy /clang:-march=x86-64-v2"
set "RTFLAGS=/nologo -fuse-ld=lld /MT"
set "LFLAGS=/link /DEBUG /INCREMENTAL:NO /STACK:8388608 /OPT:REF /OPT:ICF /ENTRY:iw_entry /alternatename:iw_crt_start=mainCRTStartup "%OUT%\obj\x86_64_v2.obj" /SUBSYSTEM:CONSOLE user32.lib gdi32.lib dwmapi.lib"
"%CC%" /nologo /c /O2 /MT /GS- /Z7 /W4 /WX /clang:-march=x86-64 "%INKWELL_DIR%\src\platform\x86_64_v2.cpp" "/Fo%OUT%\obj\x86_64_v2.obj" || exit /b 1
"%CC%" !CFLAGS! /c tests\files_tests.cpp "/Fo%OUT%\obj\files_tests.obj" || exit /b 1
"%CC%" !RTFLAGS! "%OUT%\obj\files_tests.obj" "/Fe%OUT%\files_tests.exe" !LFLAGS! || exit /b 1

:run_tests
"%OUT%\files_tests.exe"!TEST_ARGS! || exit /b 1
exit /b 0

:test_args
if "%~1"=="" exit /b 0
if /i "%~1"=="tests" goto :test_args_next
shift
goto :test_args
:test_args_next
shift
if "%~1"=="" exit /b 0
set "TEST_ARGS=!TEST_ARGS! %1"
goto :test_args_next

:llvm_candidate
set "LLVM_TRY=%LLVM_TRY%"
if not defined LLVM_TRY exit /b 0
if "!LLVM_TRY:~-1!"=="\" if not "!LLVM_TRY:~-2!"==":\" set "LLVM_TRY=!LLVM_TRY:~0,-1!"
if "!LLVM_TRY:~-1!"=="\" (set "LLVM_EXE=!LLVM_TRY!clang-cl.exe") else set "LLVM_EXE=!LLVM_TRY!\clang-cl.exe"
if not exist "!LLVM_EXE!" exit /b 0
for /l %%n in (1,1,%LLVM_SEEN%) do if /i "!LLVM_SEEN_%%n!"=="!LLVM_TRY!" exit /b 0
set /a LLVM_SEEN+=1
set "LLVM_SEEN_%LLVM_SEEN%=!LLVM_TRY!"
set LLVM_VERSION=
set LLVM_FAILED=
set LLVM_DIR=
for /l %%n in (1,1,50) do if not defined LLVM_DIR (
  set "LLVM_NEXT=build\clang-probe-!RANDOM!"
  mkdir "!LLVM_NEXT!" 2>nul && set "LLVM_DIR=!LLVM_NEXT!"
)
if not defined LLVM_DIR (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, no folder under build to probe !LLVM_TRY!"
  exit /b 0
)
"!LLVM_EXE!" --version >"!LLVM_DIR!\version.txt" 2>nul <nul || set LLVM_FAILED=1
if not defined LLVM_FAILED for /f "usebackq delims=" %%l in ("!LLVM_DIR!\version.txt") do (
  set "LLVM_LINE=%%l"
  if not defined LLVM_VERSION if not "!LLVM_LINE:clang version =!"=="!LLVM_LINE!" set "LLVM_VERSION=!LLVM_LINE:*clang version =!"
)
rmdir /s /q "!LLVM_DIR!" 2>nul
set LLVM_MAJOR=
if defined LLVM_VERSION for /f "tokens=1" %%v in ("!LLVM_VERSION!") do set "LLVM_VERSION=%%v"
if defined LLVM_VERSION for /f "delims=." %%m in ("!LLVM_VERSION!") do set "LLVM_MAJOR=%%m"
if defined LLVM_MAJOR if "!LLVM_VERSION:~0,1!"=="." set LLVM_MAJOR=
set LLVM_NUM=
if defined LLVM_MAJOR set /a "LLVM_NUM=!LLVM_MAJOR!" 2>nul
if not "!LLVM_NUM!"=="!LLVM_MAJOR!" set LLVM_NUM=
if defined LLVM_FAILED (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, clang-cl --version failed in !LLVM_TRY!"
) else if not defined LLVM_NUM (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, no clang version from clang-cl in !LLVM_TRY!"
) else if !LLVM_NUM! GEQ 23 (
  set "LLVM_BIN=!LLVM_TRY!"
) else (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, clang !LLVM_VERSION! in !LLVM_TRY!"
)
exit /b 0
