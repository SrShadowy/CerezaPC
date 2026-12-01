@echo off
rem CerezaPC — compila o alvo Windows e gera dist\CerezaPC-windows-<data>.zip
rem Uso: build_windows.bat               (compila e empacota)
rem      build_windows.bat --skip-build  (so empacota o build-win\ atual)
rem Requer Python 3 e a toolchain MSYS2 clang64 / LLVM-MinGW (docs: ROADMAP.md, Fase 8.1).
setlocal
cd /d "%~dp0"

where py >nul 2>nul && (set "PY=py -3") || (set "PY=python")
%PY% --version >nul 2>nul
if errorlevel 1 (
    echo [ERRO] Python 3 nao encontrado. Instale o Python ou rode no shell MSYS2 clang64.
    pause
    exit /b 1
)

%PY% tools\build\package_windows.py %*
if errorlevel 1 (
    echo [ERRO] Build/empacotamento falhou. Veja as mensagens acima.
    pause
    exit /b 1
)
echo [OK] Pacote gerado em dist\
endlocal
