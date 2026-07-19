@echo off
REM Build da DLL capturadora (x86, para casar com o ProjectG 32-bit).
setlocal

set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat"
if not exist "%VCVARS%" (
    echo [!] vcvarsall.bat nao encontrado em: %VCVARS%
    echo     Ajuste o caminho no build.bat.
    exit /b 1
)

call "%VCVARS%" x86
if errorlevel 1 exit /b 1

REM vcvarsall muda o diretorio; volta pra pasta deste script
cd /d "%~dp0"

cl /nologo /LD /O2 /EHsc /MT pangya_webshot.cpp ^
   /link /OUT:pangya_webshot.dll ^
   ws2_32.lib gdiplus.lib user32.lib gdi32.lib ole32.lib

if errorlevel 1 (
    echo [!] Falha na compilacao.
    exit /b 1
)
echo [+] OK: pangya_webshot.dll gerada.
