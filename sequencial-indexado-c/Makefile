\
# Makefile simples
OS := $(shell uname -s 2>/dev/null || echo Windows)
CC ?= gcc
CFLAGS ?= -O2 -std=c11
SRC = src/trabalho_sequencial_indexado.c
OUTDIR = build

ifeq ($(OS),Windows)
OUT = $(OUTDIR)/trabalho.exe
else
OUT = $(OUTDIR)/trabalho
endif

all: $(OUT)

$(OUT): $(SRC)
	@mkdir -p $(OUTDIR)
	$(CC) $(CFLAGS) -o $(OUT) $(SRC)

clean:
	rm -rf $(OUTDIR)
