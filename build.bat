@echo off
REM Requiere: Visual Studio 2022 (carga de trabajo "Desarrollo para el escritorio con C++"), CMake y Git.
cmake -B build -G "Visual Studio 17 2022" -A x64
if errorlevel 1 exit /b 1
cmake --build build --config Release
if errorlevel 1 exit /b 1
echo.
echo Listo. Copia la carpeta MediAudio.vst3 desde:
echo   build\MediAudio_artefacts\Release\VST3\MediAudio.vst3
echo a:
echo   C:\Program Files\Common Files\VST3\
pause
