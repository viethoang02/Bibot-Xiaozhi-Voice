@echo off
setlocal
set IDF_TOOLS_PATH=C:\Espressif
set IDF_PATH=C:\Espressif\frameworks\esp-idf-v5.5.6
set PATH=C:\Espressif\tools\idf-python\3.11.2;C:\Espressif\tools\idf-git\2.44.0\cmd;%PATH%
call C:\Espressif\frameworks\esp-idf-v5.5.6\export.bat
cd /d "%~dp0"
if "%~1"=="" (
    echo Dang tu dong tim cong COM va nap toan bo firmware + assets...
    idf.py flash
) else (
    echo Dang nap toan bo firmware + assets qua cong %~1...
    idf.py -p %~1 flash
)
pause
