\
#!/usr/bin/env bash
set -e
mkdir -p build
gcc -O2 -std=c11 -o build/trabalho src/trabalho_sequencial_indexado.c
echo "Build OK: ./build/trabalho"
