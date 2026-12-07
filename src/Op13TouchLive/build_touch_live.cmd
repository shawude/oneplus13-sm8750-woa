@echo off
setlocal
if not defined OP13_SIGN_SHA1 exit /b 2
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat" amd64_arm64 >nul || exit /b 1
set "WDK=D:\op13-woa\downloads\wdk-arm64\c"
set "SDK=C:\Program Files (x86)\Windows Kits\10"
set "VER=10.0.26100.0"
set "CC=C:\Program Files\LLVM\bin\clang-cl.exe"
set "OUT=D:\op13-woa\Op13TouchLive"

"%CC%" --target=aarch64-pc-windows-msvc /nologo /c /kernel /O2 /GS- /W3 ^
  /D_ARM64_ /DWINVER=0x0A00 /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000008 ^
  /imsvc"%WDK%\Include\%VER%\km" ^
  /imsvc"%WDK%\Include\%VER%\km\crt" ^
  /imsvc"%WDK%\Include\%VER%\shared" ^
  /imsvc"%SDK%\Include\%VER%\shared" ^
  /imsvc"%SDK%\Include\%VER%\ucrt" ^
  /imsvc"%SDK%\Include\%VER%\um" ^
  /Fo"%OUT%\syna_tcm.obj" "D:\op13-woa\Op13SynaTouch\protocol\syna_tcm.c" || exit /b 1

"%CC%" --target=aarch64-pc-windows-msvc /nologo /c /kernel /O2 /GS- /W3 ^
  /D_ARM64_ /DWINVER=0x0A00 /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000008 ^
  /imsvc"%WDK%\Include\%VER%\km" ^
  /imsvc"%WDK%\Include\%VER%\km\crt" ^
  /imsvc"%WDK%\Include\%VER%\shared" ^
  /imsvc"%SDK%\Include\%VER%\shared" ^
  /imsvc"%SDK%\Include\%VER%\ucrt" ^
  /imsvc"%SDK%\Include\%VER%\um" ^
  /Fo"%OUT%\Op13TouchLive.obj" "%OUT%\Op13TouchLive.c" || exit /b 1

link /nologo /machine:arm64 /driver /subsystem:native,10.0 /integritycheck /nodefaultlib /release ^
  /entry:DriverEntry /out:"%OUT%\Op13TouchLive.sys" ^
  "%OUT%\Op13TouchLive.obj" "%OUT%\syna_tcm.obj" ^
  "%WDK%\Lib\%VER%\km\arm64\ntoskrnl.lib" ^
  "%WDK%\Lib\%VER%\km\arm64\hal.lib" ^
  "%WDK%\Lib\%VER%\km\arm64\bufferoverflowfastfailk.lib" ^
  "%WDK%\Lib\%VER%\km\arm64\libcntpr.lib" || exit /b 1

"%SDK%\bin\%VER%\x64\signtool.exe" sign /v /fd SHA256 /sha1 "%OP13_SIGN_SHA1%" "%OUT%\Op13TouchLive.sys" || exit /b 1
copy /Y "%OUT%\Op13TouchLive.sys" "D:\op13-woa\lan-debug\Op13TouchLive.sys" >nul
echo === Op13TouchLive.sys BUILT, SIGNED, AND STAGED OK ===
