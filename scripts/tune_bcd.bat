@echo off
setlocal
set BCD=C:\Users\30807\.gemini\antigravity\scratch\oneplus13-woa\winpe-esp\efi\microsoft\boot\bcd
echo === Tuning BCD at %BCD% ===
bcdedit /store "%BCD%" /set {default} hypervisorlaunchtype off
bcdedit /store "%BCD%" /set {default} testsigning on
bcdedit /store "%BCD%" /set {default} nointegritychecks on
bcdedit /store "%BCD%" /set {default} sos on
bcdedit /store "%BCD%" /set {default} bootstatuspolicy ignoreallfailures
bcdedit /store "%BCD%" /set {default} recoveryenabled no
bcdedit /store "%BCD%" /set {bootmgr} displaybootmenu yes
bcdedit /store "%BCD%" /set {bootmgr} timeout 5
echo === Current BCD ===
bcdedit /store "%BCD%" /enum all
pause
