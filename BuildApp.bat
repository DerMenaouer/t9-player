@echo off
set "PROJ_DIR=%~dp0"
if "%PROJ_DIR:~-1%"=="\" set "PROJ_DIR=%PROJ_DIR:~0,-1%"
if not exist "%PROJ_DIR%\arm" mkdir "%PROJ_DIR%\arm"

set "SDK_DIR=C:\Program Files (x86)\MRE SDK V3.0.00"
set "GCC_BIN=C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\11.2 2022.02\bin\arm-none-eabi-gcc.exe"

REM Precheck the Resource
"%SDK_DIR%\tools\ResEditor\CmdShell.exe" save "%PROJ_DIR%\t9-player.vcproj"

REM Compile gccmain.c
"%GCC_BIN%" -c -fpic -mcpu=arm7tdmi-s -fvisibility=hidden -mthumb -mlittle-endian -Os -D__MRE_COMPILER_GCC__ -fno-exceptions -fno-non-call-exceptions -o "%PROJ_DIR%\arm\gccmain.o" "%SDK_DIR%\lib\MRE30\src\gccmain.c" -D _MINIGUI_LIB_ -D _USE_MINIGUIENTRY -D _NOUNIX_ -D _FOR_WNC -D __MRE_SDK__ -D __MRE_VENUS_NORMAL__ -D __MMI_MAINLCD_240X320__ -I "%SDK_DIR%\include" -I "%SDK_DIR%\include\service" -I "%PROJ_DIR%\ResID" -I "%PROJ_DIR%"

REM Compile t9-player.c
"%GCC_BIN%" -c -fpic -mcpu=arm7tdmi-s -fvisibility=hidden -mthumb -mlittle-endian -Os -D__MRE_COMPILER_GCC__ -fno-exceptions -fno-non-call-exceptions -o "%PROJ_DIR%\arm\t9-player.o" "%PROJ_DIR%\t9-player.c" -D _MINIGUI_LIB_ -D _USE_MINIGUIENTRY -D _NOUNIX_ -D _FOR_WNC -D __MRE_SDK__ -D __MRE_VENUS_NORMAL__ -D __MMI_MAINLCD_240X320__ -I "%SDK_DIR%\include" -I "%SDK_DIR%\include\service" -I "%PROJ_DIR%\ResID" -I "%PROJ_DIR%"

REM Link app (keep MRE PIC symbols intact + audio & bitstream libs)
"%GCC_BIN%" -o "%PROJ_DIR%\t9-player.axf" "%PROJ_DIR%\arm\gccmain.o" "%PROJ_DIR%\arm\t9-player.o" -nostartfiles --specs=nosys.specs -fpic -pie -T "%SDK_DIR%\lib\MRE30\armgcc\scat.ld" "%SDK_DIR%\lib\MRE30\armgcc\percommon.a" "%SDK_DIR%\lib\MRE30\armgcc\perfile.a" "%SDK_DIR%\lib\MRE30\armgcc\persysfile.a" "%SDK_DIR%\lib\MRE30\armgcc\persysstorage.a" "%SDK_DIR%\lib\MRE30\armgcc\peraudio.a" "%SDK_DIR%\lib\MRE30\armgcc\perbitstream.a"

REM Pack resource to app
"%SDK_DIR%\tools\ResEditor\CmdShell.exe" pack -silent -resolution 240x320 -o "%PROJ_DIR%\t9-player.pkd" -e AXF "%PROJ_DIR%\t9-player.vcproj" "%PROJ_DIR%\t9-player.axf"

REM Add tag information and produce final .vxp
"%SDK_DIR%\tools\PackDigist.exe" "%PROJ_DIR%\t9-player.vcproj" "t9-player" "0.1.0" "RDZDX-Fork" "0" "SupportBg" "Not Support rotate" "t9-player" "t9-player" "t9-player" "9246012102087182" "content" " File SysFile SysStorage Audio BitStream" "vxp" "GCC" "PKD" "UnCompress" "NoVPI" "Adaptable" "15728960" "UnSysMemAble" "    " "-1" "UNPUSH" "-1" "" "UnAutoStart" "UnTransferImg" "NoIdleShortcut" "%PROJ_DIR%\arm" "%PROJ_DIR%\build.log"
pause