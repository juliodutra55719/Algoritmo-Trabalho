#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>

/*
 * Trabalho: Arquivos de dados com índices parciais (Organização sequencial-indexada)
 * Linguagem: C (único arquivo)
 *
 * Arquivos gerados:
 *   - jewels.dat  (67 bytes por registro)  [ordenado por product_id]
 *   - jewels.idx  (texto: "<product_id>\t<offset>\n" a cada BLOCK_SIZE registros)
 *   - purchases.dat (78 bytes por registro) [ordenado por purchase_item_id]
 *   - purchases.idx (texto: "<purchase_item_id>\t<offset>\n")
 *
 * Observações:
 *   - Campos são de tamanho fixo e registros terminados com '\n', gravados em modo binário.
 *   - Busca: usa índice parcial para delimitar faixa + pesquisa binária direta no arquivo via fseek.
 *   - Inserção/remoção realizadas no arquivo de JOIAS (jewels.dat); reconstruímos o índice após alteração.
 *   - CSV: leitura simples (campos sem vírgulas internas/aspas). Adeque se seu CSV usar aspas/virgulas em texto.
 */

#define DATA_JEWELS_DAT "jewels.dat"
#define DATA_JEWELS_IDX "jewels.idx"
#define DATA_PURCHASES_DAT "purchases.dat"
#define DATA_PURCHASES_IDX "purchases.idx"

#define BLOCK_SIZE 128

/* Larguras - JEWELS */
#define J_STATUS_W 1
#define J_PRODUCT_ID_W 10
#define J_CATEGORY_ID_W 6
#define J_CATEGORY_ALIAS_W 20
#define J_BRAND_W 20
#define J_GENDER_W 1
#define J_PRICE_W 8
#define J_NEWLINE_W 1
#define J_REC_LEN (J_STATUS_W+J_PRODUCT_ID_W+J_CATEGORY_ID_W+J_CATEGORY_ALIAS_W+J_BRAND_W+J_GENDER_W+J_PRICE_W+J_NEWLINE_W)

/* Larguras - PURCHASES */
#define P_ITEM_ID_W 12
#define P_ORDER_ID_W 12
#define P_TS_W 19
#define P_PRODUCT_ID_W 10
#define P_SKU_QTY_W 4
#define P_USER_ID_W 12
#define P_PRICE_W 8
#define P_NEWLINE_W 1
#define P_REC_LEN (P_ITEM_ID_W+P_ORDER_ID_W+P_TS_W+P_PRODUCT_ID_W+P_SKU_QTY_W+P_USER_ID_W+P_PRICE_W+P_NEWLINE_W)

/* --------- Utilidades --------- */

static void zpad(char *dst, int width, long long value) {
    char fmt[32];
    snprintf(fmt, sizeof(fmt), "%%0%dlld", width);
    /* usamos long long para números até 12 dígitos */
    snprintf(dst, width+1, fmt, value);
}

static void spad(char *dst, int width, const char *src) {
    int i, n = 0;
    if (src) {
        n = (int)strlen(src);
        if (n > width) n = width;
        memcpy(dst, src, n);
    }
    for (i=n;i<width;i++) dst[i] = ' ';
    dst[width] = '\0';
}

/* trim simples */
static void rstrip(char *s) {
    int n = (int)strlen(s);
    while (n>0 && (s[n-1]=='\r' || s[n-1]=='\n' || s[n-1]==' ' || s[n-1]=='\t')) { s[n-1]='\0'; n--; }
}

/* --------- Estruturas temporárias para build a partir do CSV --------- */
typedef struct {
    long long product_id;
    long long category_id;
    char category_alias[J_CATEGORY_ALIAS_W+1];
    char brand[J_BRAND_W+1];
    char gender; /* 'M','F','U' ou ' ' */
    long long price_cents;
} JewelRow;

typedef struct {
    long long order_id;
    long long product_id;
    char timestamp[P_TS_W+1];
    int qty;
    long long user_id;
    long long price_cents;
} PurchaseRow;

/* CSV helpers: leitura simples por vírgula (sem aspas internas) */
static char *csv_next(char **linep) {
    char *s = *linep;
    if (!s) return NULL;
    char *comma = strchr(s, ',');
    if (!comma) { *linep = NULL; return s; }
    *comma = '\0';
    *linep = comma + 1;
    return s;
}

static long long parse_ll(const char *s) {
    if (!s) return 0;
    while (*s==' '||*s=='\t') s++;
    if (*s=='\0') return 0;
    return atoll(s);
}

static int parse_int(const char *s) {
    if (!s) return 0;
    while (*s==' '||*s=='\t') s++;
    if (*s=='\0') return 0;
    return atoi(s);
}

static long long parse_price_cents(const char *s) {
    if (!s) return 0;
    /* remove símbolos e trocar vírgula por ponto */
    char buf[128]; int j=0;
    for (int i=0; s[i] && j<120; i++) {
        char c = s[i];
        if (c==',') c='.';
        if ((c>='0'&&c<='9') || c=='.') buf[j++]=c;
    }
    buf[j]='\0';
    if (buf[0]=='\0') return 0;
    double v = atof(buf);
    long long cents = (long long)(v*100.0 + 0.5);
    return cents;
}

/* Timestamp normalizador: se vier maior/menor, truncamos/padronizamos
 * Espera "YYYY-MM-DD HH:MM:SS" ou algo curto; faremos pad/trunc. */
static void ts19(char out[P_TS_W+1], const char *in) {
    char tmp[64]={0};
    if (in && *in) {
        strncpy(tmp, in, sizeof(tmp)-1);
        rstrip(tmp);
    }
    /* Se conter 'T', trocamos por espaço e removemos 'Z' final */
    for (int i=0; tmp[i]; i++) {
        if (tmp[i]=='T') tmp[i]=' ';
        if (tmp[i]=='Z') tmp[i]='\0';
    }
    /* pad/trunc para P_TS_W */
    int n = (int)strlen(tmp);
    if (n >= P_TS_W) {
        memcpy(out, tmp, P_TS_W);
        out[P_TS_W]='\0';
    } else {
        memcpy(out, tmp, n);
        for (int i=n;i<P_TS_W;i++) out[i]=' ';
        out[P_TS_W]='\0';
    }
}

/* --------- Vetores dinâmicos simples --------- */
typedef struct {
    JewelRow *v;
    size_t n, cap;
} VecJ;

typedef struct {
    PurchaseRow *v;
    size_t n, cap;
} VecP;

static void vecj_push(VecJ *x, JewelRow r) {
    if (x->n==x->cap) {
        x->cap = x->cap? x->cap*2 : 1024;
        x->v = (JewelRow*)realloc(x->v, x->cap*sizeof(JewelRow));
    }
    x->v[x->n++] = r;
}
static void vecp_push(VecP *x, PurchaseRow r) {
    if (x->n==x->cap) {
        x->cap = x->cap? x->cap*2 : 2048;
        x->v = (PurchaseRow*)realloc(x->v, x->cap*sizeof(PurchaseRow));
    }
    x->v[x->n++] = r;
}

/* --------- Ordenações --------- */
static int cmp_jewel_by_pid(const void *a, const void *b) {
    const JewelRow *x=(const JewelRow*)a, *y=(const JewelRow*)b;
    if (x->product_id<y->product_id) return -1;
    if (x->product_id>y->product_id) return 1;
    return 0;
}

/* --------- Escrita dos arquivos de dados e índices --------- */
static int build_from_csv(const char *csv_path) {
    FILE *f = fopen(csv_path, "rb");
    if (!f) { fprintf(stderr, "Erro abrindo CSV %s: %s\n", csv_path, strerror(errno)); return 0; }

    /* Ler cabeçalho */
    char line[8192];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return 0; }
    rstrip(line);

    /* Mapeamento de colunas por nome simples (lowercase) */
    /* Esperamos nomes como: order_id, product_id, sku_qty, category_id, category_alias, brand, price, user_id, gender, time/date/datetime */
    int idx_order=-1, idx_product=-1, idx_qty=-1, idx_catid=-1, idx_catali=-1, idx_brand=-1, idx_price=-1, idx_user=-1, idx_gender=-1, idx_time=-1;
    {
        char header[8192]; strncpy(header, line, sizeof(header)-1); header[sizeof(header)-1]='\0';
        char *p = header; int col=0;
        while (p) {
            char *tok = csv_next(&p);
            if (!tok) break;
            for (char *q=tok; *q; q++) *q=(char)tolower((unsigned char)*q);
            if (strstr(tok,"order_id")||strstr(tok,"orderid")||strstr(tok,"order-id")) idx_order=col;
            else if (strstr(tok,"product_id")||strstr(tok,"productid")||strstr(tok,"product-id")) idx_product=col;
            else if (strstr(tok,"sku_qty")||strstr(tok,"quantity")||strstr(tok,"qty")) idx_qty=col;
            else if (strstr(tok,"category_id")) idx_catid=col;
            else if (strstr(tok,"category_alias")||strstr(tok,"category")) idx_catali=col;
            else if (strstr(tok,"brand")) idx_brand=col;
            else if (strstr(tok,"price_usd")||strstr(tok,"unit_price")||strstr(tok,"price")) idx_price=col;
            else if (strstr(tok,"user_id")) idx_user=col;
            else if (strstr(tok,"gender")) idx_gender=col;
            else if (strstr(tok,"datetime")||strstr(tok,"time")||strstr(tok,"date")) idx_time=col;
            col++;
        }
    }

    VecJ vj={0}; VecP vp={0};
    long long purchase_item_seq = 0;

    while (fgets(line, sizeof(line), f)) {
        rstrip(line);
        if (line[0]=='\0') continue;
        /* Split campos rápido */
        char buf[8192]; strncpy(buf, line, sizeof(buf)-1); buf[sizeof(buf)-1]='\0';
        char *p = buf;
        char *cols[128]; int ccount=0;
        while (p && ccount<128) { cols[ccount++] = csv_next(&p); }
        /* Extrair valores por índice */
        const char *s_order  = (idx_order>=0 && idx_order<ccount)? cols[idx_order]  : "";
        const char *s_prod   = (idx_product>=0 && idx_product<ccount)? cols[idx_product] : "";
        const char *s_qty    = (idx_qty>=0 && idx_qty<ccount)? cols[idx_qty] : "1";
        const char *s_catid  = (idx_catid>=0 && idx_catid<ccount)? cols[idx_catid] : "0";
        const char *s_catali = (idx_catali>=0 && idx_catali<ccount)? cols[idx_catali] : "";
        const char *s_brand  = (idx_brand>=0 && idx_brand<ccount)? cols[idx_brand] : "";
        const char *s_price  = (idx_price>=0 && idx_price<ccount)? cols[idx_price] : "0";
        const char *s_user   = (idx_user>=0 && idx_user<ccount)? cols[idx_user] : "0";
        const char *s_gender = (idx_gender>=0 && idx_gender<ccount)? cols[idx_gender] : "";
        const char *s_time   = (idx_time>=0 && idx_time<ccount)? cols[idx_time] : "";

        long long order_id = parse_ll(s_order);
        long long product_id = parse_ll(s_prod);
        int qty = parse_int(s_qty);
        long long category_id = parse_ll(s_catid);
        long long user_id = parse_ll(s_user);
        long long price_cents = parse_price_cents(s_price);

        /* purchases */
        PurchaseRow pr = {0};
        pr.order_id = order_id;
        pr.product_id = product_id;
        ts19(pr.timestamp, s_time);
        pr.qty = qty;
        pr.user_id = user_id;
        pr.price_cents = price_cents;
        vecp_push(&vp, pr);

        /* jewels (manter última ocorrência por produto; resolvemos no pós-processamento) */
        JewelRow jr = {0};
        jr.product_id = product_id;
        jr.category_id = category_id;
        spad(jr.category_alias, J_CATEGORY_ALIAS_W, s_catali);
        jr.category_alias[J_CATEGORY_ALIAS_W]='\0';
        spad(jr.brand, J_BRAND_W, s_brand);
        jr.brand[J_BRAND_W]='\0';
        jr.gender = (s_gender && *s_gender) ? (char)toupper((unsigned char)s_gender[0]) : ' ';
        if (jr.gender!='M' && jr.gender!='F' && jr.gender!='U' && jr.gender!=' ') jr.gender='U';
        jr.price_cents = price_cents;
        vecj_push(&vj, jr);
    }
    fclose(f);

    /* --- Construir JEWELS: ordenar por product_id e reduzir para únicos (última ocorrência vence) --- */
    qsort(vj.v, vj.n, sizeof(JewelRow), cmp_jewel_by_pid);
    /* compactar para únicos mantendo última info por id */
    size_t ucount = 0;
    for (size_t i=0; i<vj.n; ) {
        size_t j=i;
        while (j<vj.n && vj.v[j].product_id==vj.v[i].product_id) j++;
        /* pegar o último do bloco [i..j-1] */
        vj.v[ucount++] = vj.v[j-1];
        i = j;
    }
    vj.n = ucount;

    /* --- Gravar JEWELS.DAT + JEWELS.IDX --- */
    FILE *fj = fopen(DATA_JEWELS_DAT, "wb");
    if (!fj) { fprintf(stderr, "Erro criando %s: %s\n", DATA_JEWELS_DAT, strerror(errno)); return 0; }
    FILE *fjx = fopen(DATA_JEWELS_IDX, "wb");
    if (!fjx) { fprintf(stderr, "Erro criando %s: %s\n", DATA_JEWELS_IDX, strerror(errno)); fclose(fj); return 0; }

    long long offset = 0;
    for (size_t i=0;i<vj.n;i++) {
        char line[J_REC_LEN+1];
        int pos=0;
        line[pos++]='A';
        {
            char tmp[32]; zpad(tmp, J_PRODUCT_ID_W, vj.v[i].product_id);
            memcpy(line+pos, tmp, J_PRODUCT_ID_W); pos+=J_PRODUCT_ID_W;
        }
        {
            char tmp[32]; zpad(tmp, J_CATEGORY_ID_W, vj.v[i].category_id);
            memcpy(line+pos, tmp, J_CATEGORY_ID_W); pos+=J_CATEGORY_ID_W;
        }
        {
            memcpy(line+pos, vj.v[i].category_alias, J_CATEGORY_ALIAS_W); pos+=J_CATEGORY_ALIAS_W;
        }
        {
            memcpy(line+pos, vj.v[i].brand, J_BRAND_W); pos+=J_BRAND_W;
        }
        {
            line[pos++] = vj.v[i].gender;
        }
        {
            char tmp[32]; zpad(tmp, J_PRICE_W, vj.v[i].price_cents);
            memcpy(line+pos, tmp, J_PRICE_W); pos+=J_PRICE_W;
        }
        line[pos++] = '\n';
        if (pos!=J_REC_LEN) { fprintf(stderr, "JEWELS rec len mismatch %d != %d\n", pos, J_REC_LEN); }
        fwrite(line, 1, J_REC_LEN, fj);

        if ((i % BLOCK_SIZE)==0) {
            char key[J_PRODUCT_ID_W+1];
            zpad(key, J_PRODUCT_ID_W, vj.v[i].product_id);
            fprintf(fjx, "%s\t%lld\n", key, offset);
        }
        offset += J_REC_LEN;
    }
    fclose(fj); fclose(fjx);

    /* --- Gravar PURCHASES.DAT + PURCHASES.IDX --- */
    FILE *fp = fopen(DATA_PURCHASES_DAT, "wb");
    if (!fp) { fprintf(stderr, "Erro criando %s: %s\n", DATA_PURCHASES_DAT, strerror(errno)); return 0; }
    FILE *fpx = fopen(DATA_PURCHASES_IDX, "wb");
    if (!fpx) { fprintf(stderr, "Erro criando %s: %s\n", DATA_PURCHASES_IDX, strerror(errno)); fclose(fp); return 0; }

    offset = 0;
    for (size_t i=0;i<vp.n;i++) {
        long long item_id = (long long)(i+1); /* sequencial */
        char line[P_REC_LEN+1];
        int pos=0;
        {
            char tmp[32]; zpad(tmp, P_ITEM_ID_W, item_id);
            memcpy(line+pos, tmp, P_ITEM_ID_W); pos+=P_ITEM_ID_W;
        }
        {
            char tmp[32]; zpad(tmp, P_ORDER_ID_W, vp.v[i].order_id);
            memcpy(line+pos, tmp, P_ORDER_ID_W); pos+=P_ORDER_ID_W;
        }
        {
            memcpy(line+pos, vp.v[i].timestamp, P_TS_W); pos+=P_TS_W;
        }
        {
            char tmp[32]; zpad(tmp, P_PRODUCT_ID_W, vp.v[i].product_id);
            memcpy(line+pos, tmp, P_PRODUCT_ID_W); pos+=P_PRODUCT_ID_W;
        }
        {
            char tmp[16]; zpad(tmp, P_SKU_QTY_W, vp.v[i].qty);
            memcpy(line+pos, tmp, P_SKU_QTY_W); pos+=P_SKU_QTY_W;
        }
        {
            char tmp[32]; zpad(tmp, P_USER_ID_W, vp.v[i].user_id);
            memcpy(line+pos, tmp, P_USER_ID_W); pos+=P_USER_ID_W;
        }
        {
            char tmp[32]; zpad(tmp, P_PRICE_W, vp.v[i].price_cents);
            memcpy(line+pos, tmp, P_PRICE_W); pos+=P_PRICE_W;
        }
        line[pos++] = '\n';
        if (pos!=P_REC_LEN) { fprintf(stderr, "PURCHASES rec len mismatch %d != %d\n", pos, P_REC_LEN); }
        fwrite(line, 1, P_REC_LEN, fp);

        if ((i % BLOCK_SIZE)==0) {
            char key[P_ITEM_ID_W+1];
            zpad(key, P_ITEM_ID_W, item_id);
            fprintf(fpx, "%s\t%lld\n", key, offset);
        }
        offset += P_REC_LEN;
    }
    fclose(fp); fclose(fpx);

    free(vj.v); free(vp.v);
    printf("Build concluido.\n");
    return 1;
}

/* --------- Índice: carregar em memória --------- */
typedef struct {
    char key[32];
    long long offset;
} IndexEntry;

typedef struct {
    IndexEntry *v;
    size_t n, cap;
} VecIdx;

static void vecidx_push(VecIdx *x, const char *key, long long off) {
    if (x->n==x->cap) {
        x->cap = x->cap? x->cap*2 : 256;
        x->v = (IndexEntry*)realloc(x->v, x->cap*sizeof(IndexEntry));
    }
    strncpy(x->v[x->n].key, key, sizeof(x->v[x->n].key)-1);
    x->v[x->n].key[sizeof(x->v[x->n].key)-1]='\0';
    x->v[x->n].offset = off;
    x->n++;
}

static int load_index_file(const char *path, VecIdx *idx) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        rstrip(line);
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        long long off = atoll(tab+1);
        vecidx_push(idx, line, off);
    }
    fclose(f);
    return 1;
}

/* encontrar faixa [start, end) em bytes para buscar a chave (textual com zero-pad) */
static void bisect_range(VecIdx *idx, const char *key, long long file_size, long long *start_off, long long *end_off) {
    *start_off = 0; *end_off = file_size;
    for (size_t i=0;i<idx->n;i++) {
        if (strcmp(idx->v[i].key, key) <= 0) {
            *start_off = idx->v[i].offset;
            if (i+1<idx->n) *end_off = idx->v[i+1].offset;
            else *end_off = file_size;
        } else break;
    }
}

/* --------- Leitura de um registro arbitrário (fixo) --------- */
static int read_record_at(FILE *f, long long pos, int rec_len, char *buf) {
    if (fseek(f, pos, SEEK_SET)!=0) return 0;
    size_t n = fread(buf, 1, rec_len, f);
    return (n==(size_t)rec_len);
}

/* --------- Busca binária em JEWELS --------- */
static int search_jewel(long long product_id) {
    FILE *fd = fopen(DATA_JEWELS_DAT, "rb");
    if (!fd) { printf("Nao abriu %s\n", DATA_JEWELS_DAT); return 0; }
    VecIdx idx={0};
    if (!load_index_file(DATA_JEWELS_IDX, &idx)) { fclose(fd); printf("Nao abriu %s\n", DATA_JEWELS_IDX); return 0; }

    char key[J_PRODUCT_ID_W+1]; zpad(key, J_PRODUCT_ID_W, product_id);
    long long size;
    fseek(fd, 0, SEEK_END); size = ftell(fd);
    long long lo, hi;
    bisect_range(&idx, key, size, &lo, &hi);
    lo = (lo / J_REC_LEN) * J_REC_LEN;
    hi = (hi / J_REC_LEN) * J_REC_LEN;

    char rec[J_REC_LEN+1];
    while (lo < hi) {
        long long mid = ((lo + hi) / (2*J_REC_LEN)) * J_REC_LEN;
        if (!read_record_at(fd, mid, J_REC_LEN, rec)) break;
        /* comparar chave na posicao 1..10 */
        int cmp = strncmp(rec+1, key, J_PRODUCT_ID_W);
        if (cmp==0) {
            if (rec[0]=='D') { printf("Registro %lld esta marcado como removido.\n", product_id); fclose(fd); free(idx.v); return 1; }
            /* parse e mostrar */
            char category_id[ J_CATEGORY_ID_W+1]; memcpy(category_id, rec+1+J_PRODUCT_ID_W, J_CATEGORY_ID_W); category_id[J_CATEGORY_ID_W]='\0';
            int base = 1+J_PRODUCT_ID_W+J_CATEGORY_ID_W;
            char category_alias[J_CATEGORY_ALIAS_W+1]; memcpy(category_alias, rec+base, J_CATEGORY_ALIAS_W); category_alias[J_CATEGORY_ALIAS_W]='\0'; base+=J_CATEGORY_ALIAS_W;
            char brand[J_BRAND_W+1]; memcpy(brand, rec+base, J_BRAND_W); brand[J_BRAND_W]='\0'; base+=J_BRAND_W;
            char gender = rec[base]; base+=J_GENDER_W;
            char price[J_PRICE_W+1]; memcpy(price, rec+base, J_PRICE_W); price[J_PRICE_W]='\0';
            printf("JEWEL product_id=%lld | category_id=%s | category_alias='%-.*s' | brand='%-.*s' | gender=%c | price_cents=%s\n",
                   product_id, category_id, J_CATEGORY_ALIAS_W, category_alias, J_BRAND_W, brand, gender, price);
            fclose(fd); free(idx.v); return 1;
        } else if (cmp<0) {
            lo = mid + J_REC_LEN;
        } else {
            hi = mid;
        }
    }
    printf("product_id %lld nao encontrado.\n", product_id);
    fclose(fd); free(idx.v);
    return 0;
}

/* --------- Busca binária em PURCHASES por purchase_item_id --------- */
static int search_purchase(long long item_id) {
    FILE *fd = fopen(DATA_PURCHASES_DAT, "rb");
    if (!fd) { printf("Nao abriu %s\n", DATA_PURCHASES_DAT); return 0; }
    VecIdx idx={0};
    if (!load_index_file(DATA_PURCHASES_IDX, &idx)) { fclose(fd); printf("Nao abriu %s\n", DATA_PURCHASES_IDX); return 0; }

    char key[P_ITEM_ID_W+1]; zpad(key, P_ITEM_ID_W, item_id);
    long long size; fseek(fd,0,SEEK_END); size=ftell(fd);
    long long lo, hi; bisect_range(&idx, key, size, &lo, &hi);
    lo = (lo / P_REC_LEN) * P_REC_LEN;
    hi = (hi / P_REC_LEN) * P_REC_LEN;

    char rec[P_REC_LEN+1];
    while (lo < hi) {
        long long mid = ((lo + hi) / (2*P_REC_LEN)) * P_REC_LEN;
        if (!read_record_at(fd, mid, P_REC_LEN, rec)) break;
        int cmp = strncmp(rec, key, P_ITEM_ID_W);
        if (cmp==0) {
            int base=0;
            char order_id[P_ORDER_ID_W+1]; memcpy(order_id, rec+base+P_ITEM_ID_W, P_ORDER_ID_W); order_id[P_ORDER_ID_W]='\0'; base+=P_ITEM_ID_W+P_ORDER_ID_W;
            char ts[P_TS_W+1]; memcpy(ts, rec+base, P_TS_W); ts[P_TS_W]='\0'; base+=P_TS_W;
            char product_id[P_PRODUCT_ID_W+1]; memcpy(product_id, rec+base, P_PRODUCT_ID_W); product_id[P_PRODUCT_ID_W]='\0'; base+=P_PRODUCT_ID_W;
            char qty[P_SKU_QTY_W+1]; memcpy(qty, rec+base, P_SKU_QTY_W); qty[P_SKU_QTY_W]='\0'; base+=P_SKU_QTY_W;
            char user_id[P_USER_ID_W+1]; memcpy(user_id, rec+base, P_USER_ID_W); user_id[P_USER_ID_W]='\0'; base+=P_USER_ID_W;
            char price[P_PRICE_W+1]; memcpy(price, rec+base, P_PRICE_W); price[P_PRICE_W]='\0';
            printf("PURCHASE item_id=%lld | order_id=%s | ts='%-.*s' | product_id=%s | qty=%s | user_id=%s | price_cents=%s\n",
                   item_id, order_id, P_TS_W, ts, product_id, qty, user_id, price);
            fclose(fd); free(idx.v); return 1;
        } else if (cmp<0) {
            lo = mid + P_REC_LEN;
        } else {
            hi = mid;
        }
    }
    printf("purchase_item_id %lld nao encontrado.\n", item_id);
    fclose(fd); free(idx.v);
    return 0;
}

/* --------- Somar quantidade vendida por product_id (varredura streaming) --------- */
static long long count_qty_for_product(long long product_id) {
    FILE *fd = fopen(DATA_PURCHASES_DAT, "rb");
    if (!fd) { printf("Nao abriu %s\n", DATA_PURCHASES_DAT); return -1; }
    long long total = 0;
    long long size; fseek(fd, 0, SEEK_END); size = ftell(fd);
    long long pos = 0;
    char rec[P_REC_LEN+1];
    char pidkey[P_PRODUCT_ID_W+1]; zpad(pidkey, P_PRODUCT_ID_W, product_id);

    while (pos < size) {
        if (!read_record_at(fd, pos, P_REC_LEN, rec)) break;
        int base = P_ITEM_ID_W + P_ORDER_ID_W + P_TS_W;
        if (strncmp(rec+base, pidkey, P_PRODUCT_ID_W)==0) {
            base += P_PRODUCT_ID_W;
            char qty[P_SKU_QTY_W+1]; memcpy(qty, rec+base, P_SKU_QTY_W); qty[P_SKU_QTY_W]='\0';
            total += atoll(qty);
        }
        pos += P_REC_LEN;
    }
    fclose(fd);
    return total;
}

/* --------- Reconstruir índice de JEWELS --------- */
static int rebuild_jewels_index(void) {
    FILE *fd = fopen(DATA_JEWELS_DAT, "rb");
    if (!fd) { printf("Nao abriu %s\n", DATA_JEWELS_DAT); return 0; }
    FILE *fx = fopen(DATA_JEWELS_IDX, "wb");
    if (!fx) { printf("Nao criou %s\n", DATA_JEWELS_IDX); fclose(fd); return 0; }
    long long size; fseek(fd,0,SEEK_END); size=ftell(fd);
    long long off=0; size_t i=0;
    char rec[J_REC_LEN+1];
    while (off < size) {
        if (!read_record_at(fd, off, J_REC_LEN, rec)) break;
        if ((i % BLOCK_SIZE)==0) {
            char key[J_PRODUCT_ID_W+1]; memcpy(key, rec+1, J_PRODUCT_ID_W); key[J_PRODUCT_ID_W]='\0';
            fprintf(fx, "%s\t%lld\n", key, off);
        }
        i++; off += J_REC_LEN;
    }
    fclose(fd); fclose(fx);
    printf("jewels.idx reconstruido.\n");
    return 1;
}

/* --------- Inserção/Atualização em JEWELS (mantendo ordem) --------- */
static int insert_jewel(long long product_id, long long category_id, const char *category_alias, const char *brand, char gender, long long price_cents) {
    FILE *fin = fopen(DATA_JEWELS_DAT, "rb");
    if (!fin) { printf("Nao abriu %s\n", DATA_JEWELS_DAT); return 0; }
    FILE *fout = fopen("jewels.tmp", "wb");
    if (!fout) { printf("Nao criou jewels.tmp\n"); fclose(fin); return 0; }

    char key[J_PRODUCT_ID_W+1]; zpad(key, J_PRODUCT_ID_W, product_id);
    char newrec[J_REC_LEN+1];
    {
        int pos=0;
        newrec[pos++]='A';
        {
            char tmp[32]; zpad(tmp, J_PRODUCT_ID_W, product_id);
            memcpy(newrec+pos, tmp, J_PRODUCT_ID_W); pos+=J_PRODUCT_ID_W;
        }
        {
            char tmp[32]; zpad(tmp, J_CATEGORY_ID_W, category_id);
            memcpy(newrec+pos, tmp, J_CATEGORY_ID_W); pos+=J_CATEGORY_ID_W;
        }
        {
            char tmp[J_CATEGORY_ALIAS_W+1]; spad(tmp, J_CATEGORY_ALIAS_W, category_alias?category_alias:"");
            memcpy(newrec+pos, tmp, J_CATEGORY_ALIAS_W); pos+=J_CATEGORY_ALIAS_W;
        }
        {
            char tmp[J_BRAND_W+1]; spad(tmp, J_BRAND_W, brand?brand:"");
            memcpy(newrec+pos, tmp, J_BRAND_W); pos+=J_BRAND_W;
        }
        {
            char g = toupper((unsigned char)gender);
            if (g!='M'&&g!='F'&&g!='U'&&g!=' ') g='U';
            newrec[pos++] = g;
        }
        {
            char tmp[32]; zpad(tmp, J_PRICE_W, price_cents);
            memcpy(newrec+pos, tmp, J_PRICE_W); pos+=J_PRICE_W;
        }
        newrec[pos++]='\n';
    }

    long long size; fseek(fin,0,SEEK_END); size=ftell(fin);
    long long off=0; int inserted=0;
    char rec[J_REC_LEN+1];
    while (off < size) {
        if (!read_record_at(fin, off, J_REC_LEN, rec)) break;
        char curkey[J_PRODUCT_ID_W+1]; memcpy(curkey, rec+1, J_PRODUCT_ID_W); curkey[J_PRODUCT_ID_W]='\0';

        if (!inserted && strcmp(key, curkey) < 0) {
            fwrite(newrec, 1, J_REC_LEN, fout);
            inserted=1;
        }
        if (strcmp(key, curkey)==0) {
            /* substitui (update) */
            fwrite(newrec, 1, J_REC_LEN, fout);
        } else {
            fwrite(rec, 1, J_REC_LEN, fout);
        }
        off += J_REC_LEN;
    }
    if (!inserted) {
        fwrite(newrec, 1, J_REC_LEN, fout);
    }

    fclose(fin); fclose(fout);
    /* substituir */
    remove(DATA_JEWELS_DAT);
    rename("jewels.tmp", DATA_JEWELS_DAT);
    rebuild_jewels_index();
    printf("Inserido/atualizado product_id=%lld\n", product_id);
    return 1;
}

/* --------- Remover em JEWELS --------- */
static int remove_jewel(long long product_id, int compact) {
    char key[J_PRODUCT_ID_W+1]; zpad(key, J_PRODUCT_ID_W, product_id);
    FILE *f = fopen(DATA_JEWELS_DAT, "r+b");
    if (!f) { printf("Nao abriu %s\n", DATA_JEWELS_DAT); return 0; }

    if (!compact) {
        long long size; fseek(f,0,SEEK_END); size=ftell(f);
        long long off=0; char rec[J_REC_LEN+1];
        int marked=0;
        while (off < size) {
            if (!read_record_at(f, off, J_REC_LEN, rec)) break;
            if (strncmp(rec+1, key, J_PRODUCT_ID_W)==0 && rec[0]=='A') {
                fseek(f, off, SEEK_SET);
                fputc('D', f);
                marked=1;
                break;
            }
            off += J_REC_LEN;
        }
        fclose(f);
        if (marked) { rebuild_jewels_index(); printf("Remocao logica feita.\n"); return 1; }
        else { printf("Chave nao encontrada para remocao.\n"); return 0; }
    }

    /* compactar: regrava sem deletados e sem a chave */
    fclose(f);
    FILE *fin = fopen(DATA_JEWELS_DAT, "rb");
    FILE *fout = fopen("jewels.tmp", "wb");
    if (!fin||!fout) { if(fin)fclose(fin); if(fout)fclose(fout); printf("Erro compactacao.\n"); return 0; }
    long long size; fseek(fin,0,SEEK_END); size=ftell(fin);
    long long off=0; char rec[J_REC_LEN+1];
    while (off < size) {
        if (!read_record_at(fin, off, J_REC_LEN, rec)) break;
        if (strncmp(rec+1, key, J_PRODUCT_ID_W)!=0 && rec[0]=='A') {
            fwrite(rec, 1, J_REC_LEN, fout);
        }
        off += J_REC_LEN;
    }
    fclose(fin); fclose(fout);
    remove(DATA_JEWELS_DAT);
    rename("jewels.tmp", DATA_JEWELS_DAT);
    rebuild_jewels_index();
    printf("Remocao com compactacao concluida.\n");
    return 1;
}

/* --------- Utilitários de exibição --------- */
static void show_first_n(const char *path, int rec_len, int n) {
    FILE *f = fopen(path, "rb");
    if (!f) { printf("Nao abriu %s\n", path); return; }
    long long size; fseek(f,0,SEEK_END); size=ftell(f);
    long long pos=0; char rec[256];
    int i=0;
    while (pos < size && i<n) {
        if (!read_record_at(f, pos, rec_len, rec)) break;
        fwrite(rec, 1, rec_len, stdout); /* imprime como está (padded + \n) */
        pos += rec_len; i++;
    }
    fclose(f);
}

/* --------- CLI --------- */
static void menu(void) {
    printf("\n=== Menu ===\n");
    printf("1) Construir a partir de CSV (gera .dat/.idx)\n");
    printf("2) Buscar joia por product_id\n");
    printf("3) Buscar compra por purchase_item_id\n");
    printf("4) Somar quantidade vendida por product_id\n");
    printf("5) Inserir/atualizar joia\n");
    printf("6) Remover joia (logico)\n");
    printf("7) Remover joia (compactar)\n");
    printf("8) Mostrar primeiros N registros de jewels.dat\n");
    printf("9) Mostrar primeiros N registros de purchases.dat\n");
    printf("0) Sair\n> ");
}

int main(void) {
    int op;
    for (;;) {
        menu();
        if (scanf("%d", &op)!=1) return 0;
        if (op==0) break;
        if (op==1) {
            char path[512];
            printf("Caminho do CSV: ");
            scanf("%s", path);
            build_from_csv(path);
        } else if (op==2) {
            long long pid; printf("product_id: "); scanf("%lld", &pid);
            search_jewel(pid);
        } else if (op==3) {
            long long iid; printf("purchase_item_id: "); scanf("%lld", &iid);
            search_purchase(iid);
        } else if (op==4) {
            long long pid; printf("product_id: "); scanf("%lld", &pid);
            long long tot = count_qty_for_product(pid);
            if (tot>=0) printf("Total qty vendida para product_id %lld = %lld\n", pid, tot);
        } else if (op==5) {
            long long pid, catid, pricec; char calias[256], brand[256], g;
            printf("product_id: "); scanf("%lld", &pid);
            printf("category_id: "); scanf("%lld", &catid);
            printf("category_alias (sem espacos, use_underscore): "); scanf("%255s", calias);
            printf("brand (sem espacos, use_underscore): "); scanf("%255s", brand);
            printf("gender (M/F/U): "); scanf(" %c", &g);
            printf("price_cents (ex: 25990): "); scanf("%lld", &pricec);
            insert_jewel(pid, catid, calias, brand, g, pricec);
        } else if (op==6) {
            long long pid; printf("product_id: "); scanf("%lld", &pid);
            remove_jewel(pid, 0);
        } else if (op==7) {
            long long pid; printf("product_id: "); scanf("%lld", &pid);
            remove_jewel(pid, 1);
        } else if (op==8) {
            int n; printf("N: "); scanf("%d", &n);
            show_first_n(DATA_JEWELS_DAT, J_REC_LEN, n);
        } else if (op==9) {
            int n; printf("N: "); scanf("%d", &n);
            show_first_n(DATA_PURCHASES_DAT, P_REC_LEN, n);
        }
    }
    return 0;
}
