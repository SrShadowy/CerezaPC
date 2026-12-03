@echo off
rem ==============================================================================
rem CerezaPC — Script de Inicialização do Launcher (Windows)
rem ==============================================================================
setlocal enabledelayedexpansion

cd /d "%~dp0"

where python >nul 2>nul
if %errorlevel% neq 0 (
    echo [ERRO] Python nao foi encontrado no PATH. Instale o Python 3.10+ do python.org.
    pause
    exit /b 1
)

set "VENV_DIR=%~dp0.venv"
set "VENV_PYTHON=%VENV_DIR%\Scripts\python.exe"
set "VENV_PIP=%VENV_DIR%\Scripts\pip.exe"

rem Cria o ambiente virtual caso nao exista
if not exist "%VENV_DIR%" (
    echo [INFO] Criando ambiente virtual Python (.venv)...
    python -m venv "%VENV_DIR%"
    if %errorlevel% neq 0 (
        echo [ERRO] Falha ao criar o ambiente virtual.
        pause
        exit /b 1
    )
)

rem Verifica se o PyQt6 esta instalado; se nao estiver, instala
"%VENV_PYTHON%" -c "import PyQt6, lz4" >nul 2>nul
if %errorlevel% neq 0 (
    echo [INFO] Instalando dependencias do Launcher (PyQt6)...
    "%VENV_PIP%" install -q -r launcher\requirements.txt
    if %errorlevel% neq 0 (
        echo [ERRO] Falha ao instalar dependencias.
        pause
        exit /b 1
    )
)

echo [INFO] Iniciando CerezaPC Launcher...
"%VENV_PYTHON%" launcher\main.py %*
if %errorlevel% neq 0 (
    pause
)
