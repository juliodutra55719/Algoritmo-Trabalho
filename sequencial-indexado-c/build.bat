\
@echo off
if not exist build mkdir build
gcc -O2 -std=c11 -o build\trabalho.exe src\trabalho_sequencial_indexado.c
if %errorlevel% neq 0 (
  echo Compilacao falhou. Verifique se o GCC (MinGW) esta no PATH.
  exit /b 1
)
echo Build OK: build\trabalho.exe
