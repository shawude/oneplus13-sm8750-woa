@echo off

if exist "X:\Op13Touch\Op13TouchInstall.cmd" start /b "" cmd.exe /c "X:\Op13Touch\Op13TouchInstall.cmd"

for /f "delims=" %%a in ('whoami ^| find /i "system"') do set is_system=%%a

if not "%is_system%"=="" ( 
    call :SystemCode
    call :AdminCode
) else (
    call :AdminCode
)
start "" powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -Command "& '%ProgramFiles%\StartAllBack\StartAllBack.ps1'"
start "" powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File "%SystemRoot%\System32\open_taskmgr_perf.ps1"
goto :EOF

:SystemCode
    WimMountAdkSetupArm64.exe /Install /q
    start /b "" "%ProgramFiles%\imdisk\imdisk.cmd"
    echo 127.0.0.1 www.aomeitech.com >> %SystemRoot%\System32\drivers\etc\hosts
    reg add "HKLM\SYSTEM\Setup" /f /v "SystemSetupInProgress" /t REG_DWORD /d 0
    net start netprofm
    net start WlanSvc
    net start upnphost
    net start SENS
    reg.exe import "%ProgramFiles%\SYSTEM.reg"
    robocopy "%ProgramFiles%\StartAllBack\WinX" "%USERPROFILE%\AppData\Local\Microsoft\Windows\WinX" /e
    xcopy "%PROGRAMFILES%\StartAllBack\SendTo" "%USERPROFILE%\AppData\Roaming\Microsoft\Windows\SendTo"  /s /e /h /y 
    robocopy "%ProgramFiles%\StartAllBack\Google" %SystemRoot%\temp\Google /E /COPYALL /R:0 /W:0
    robocopy "%ProgramFiles%\StartAllBack\Microsoft" %SystemRoot%\temp\Microsoft /E /COPYALL /R:0 /W:0
    attrib +R "%SystemRoot%\temp\Google\Chrome\User Data\*" /S
    attrib +R "%SystemRoot%\temp\Microsoft\Edge\User Data\*" /S
    net user administrator /active:no
    net user admin "" /add
    net localgroup Users admin /add
    net localgroup Administrators admin /add
    net user guest /active:yes
    powercfg /s 8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c 
    start "" "%ProgramFiles%\StartAllBack\MyDrive.cmd"
goto :EOF

:AdminCode
    start "" "%ProgramFiles%\WinXShell\WinXShell.exe" -hidewindow -notrayicon -ui -jcfg wxsUI\\UI_WIFI.zip
    start "" "%ProgramFiles%\WinXShell\WinXShell.exe" -regist -daemon
    start /b "" "%ProgramFiles%\StartAllBack\regedit.cmd"
    start "" "%ProgramFiles%\StartAllBack\WinPE Shell.exe" -RefreshCursor -su ctfmon.exe
    Wpeutil SetKeyboardLayout 0409:00000409
    Wpeutil SetKeyboardLayout 0804:00000804
    net start Browser
    net start Schedule
    net start Spooler
    net start NfsClnt
    robocopy "%ProgramFiles%\StartAllBack\Google" %Userprofile%\AppData\Local\Google /E /COPYALL /R:0 /W:0
    robocopy "%ProgramFiles%\StartAllBack\Microsoft" %Userprofile%\AppData\Local\Microsoft /E /COPYALL /R:0 /W:0
    attrib +R "%Userprofile%\AppData\Local\Google\Chrome\User Data\*" /S
    attrib +R "%Userprofile%\AppData\Local\Microsoft\Edge\User Data\*" /S
    powershell -Command "Set-LocalUser -Name $env:UserName -PasswordNeverExpires $true" >nul
    timeout /t 3 /nobreak >nul
    start "" "X:\Windows\ChangeDisplay.exe"
    del /f /q /a X:\Users\Default\Desktop\desktop.ini
    wmic process where "caption='explorer.exe' and  not commandline like '%factory%'" call terminate 
goto :EOF
