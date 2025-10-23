# Trabalho I — Organização Sequencial-Indexada (C) — Projeto VS Code

## Estrutura
```
sequencial-indexado-c/
  ├─ .vscode/
  │   ├─ tasks.json       # build
  │   └─ launch.json      # debug (Linux/WSL) ou (Windows Mingw + C/C++ Ext)
  ├─ src/
  │   └─ trabalho_sequencial_indexado.c
  ├─ Makefile
  ├─ build.sh
  ├─ build.bat
  ├─ .gitignore
  └─ jewelry.csv          # coloque aqui seu CSV (não versionado)
```

## Pré-requisitos
- **GCC** disponível no PATH (MinGW no Windows, ou GCC no Linux/WSL).
- Extensão **C/C++** da Microsoft no VS Code (para debug/IntelliSense).

## Como abrir no VS Code
1. Abra o VS Code → **File > Open Folder...** → selecione `sequencial-indexado-c`.
2. Coloque seu `jewelry.csv` na raiz do projeto.
3. **Build**:
   - Pelo terminal:
     - Linux/WSL: `./build.sh` ou `make`
     - Windows: `build.bat` ou `mingw32-make` se tiver Make.
   - Ou use **Terminal > Run Build Task...** (usa `.vscode/tasks.json`).
4. **Executar**:
   - Linux/WSL: `./build/trabalho`
   - Windows: `.uild\trabalho.exe`
5. **Debug (opcional)**: aperte **F5** e escolha a configuração correspondente ao seu SO.

## O programa
Gera e utiliza arquivos binários de registros de tamanho fixo + `\n`:
- `jewels.dat` / `jewels.idx` (ordenado por `product_id`, índice parcial a cada 128 reg.)
- `purchases.dat` / `purchases.idx` (ordenado por `purchase_item_id`, índice parcial)

Menu interativo:
```
1) Construir a partir de CSV (gera .dat/.idx)
2) Buscar joia por product_id
3) Buscar compra por purchase_item_id
4) Somar quantidade vendida por product_id
5) Inserir/atualizar joia
6) Remover joia (logico)
7) Remover joia (compactar)
8) Mostrar primeiros N registros de jewels.dat
9) Mostrar primeiros N registros de purchases.dat
0) Sair
```

> CSV parser simples (sem vírgulas entre aspas dentro dos campos). Se o seu CSV tiver isso, ajuste o parser.

## Comandos rápidos
- Linux/WSL:
  ```bash
  chmod +x build.sh
  ./build.sh
  ./build/trabalho
  ```
- Windows (MinGW no PATH):
  ```bat
  build.bat
  build\trabalho.exe
  ```
