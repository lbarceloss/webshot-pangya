@echo off
setlocal
set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat"
call "%VCVARS%" x86 >nul
cd /d "%~dp0"
cl /nologo /O2 host_test.c /link /OUT:host_test.exe user32.lib
if errorlevel 1 ( echo [!] falha & exit /b 1 )
echo [+] host_test.exe gerado.
