/* spk-verify - periksa tanda tangan ed25519 sebuah berkas.
 *
 *   spk-verify KUNCI_PUBLIK_HEX BERKAS BERKAS.sig
 *
 * Keluar 0 bila tanda tangan (64 byte, ed25519 murni / RFC 8032) cocok.
 * Memakai TweetNaCl (public domain): crypto_sign_open memeriksa sig||pesan.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tweetnacl.h"

/* tidak dipakai (hanya untuk membuat kunci), tapi dirujuk tweetnacl.c */
void randombytes(unsigned char *p, unsigned long long n) { (void)p; (void)n; abort(); }

static unsigned char *slurp(const char *path, size_t *len, size_t extra)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    size_t cap = 65536, n = 0;
    unsigned char *b = malloc(cap + extra);
    for (;;) {
        if (n == cap) { cap *= 2; b = realloc(b, cap + extra); }
        size_t r = fread(b + extra + n, 1, cap - n, f);
        if (r == 0) break;
        n += r;
    }
    fclose(f);
    *len = n;
    return b;
}

int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "pakai: spk-verify KUNCI_HEX BERKAS BERKAS.sig\n"); return 2; }
    unsigned char pk[32];
    if (strlen(argv[1]) < 64) goto badkey;
    for (int i = 0; i < 32; i++) {
        unsigned v;
        if (sscanf(argv[1] + 2 * i, "%2x", &v) != 1) goto badkey;
        pk[i] = (unsigned char)v;
    }
    size_t mlen, slen;
    unsigned char *sm = slurp(argv[2], &mlen, 64);     /* ruang 64 byte di depan untuk sig */
    unsigned char *sig = slurp(argv[3], &slen, 0);
    if (slen != 64) { fprintf(stderr, "spk-verify: tanda tangan harus 64 byte\n"); return 1; }
    memcpy(sm, sig, 64);
    unsigned char *m = malloc(mlen + 64);
    unsigned long long out;
    if (crypto_sign_open(m, &out, sm, mlen + 64, pk) != 0) {
        fprintf(stderr, "spk-verify: TANDA TANGAN TIDAK VALID: %s\n", argv[2]);
        return 1;
    }
    return 0;
badkey:
    fprintf(stderr, "spk-verify: kunci publik tidak valid\n");
    return 2;
}
