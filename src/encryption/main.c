#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <termios.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/err.h>

#define AES_KEY_SIZE 32
#define AES_IV_SIZE  16
#define BUF_SIZE     65536
#define ENC_EXT      ".enc"
#define MAX_PATH     4096
#define PIN_FILE     "sys/code/pin.txt"

typedef unsigned __int128 u128;   /* GCC/Clang extension */

/* ================= Key derivation ================= */

/* "first char *1000, add next char, repeat" */
static u128 str_to_num(const unsigned char *s, size_t len)
{
    if (len == 0) return 0;
    u128 v = (u128)s[0] * 1000;
    for (size_t i = 1; i < len; i++) {
        v += s[i];
        if (i < len - 1) v *= 1000;
    }
    return v;
}

/* Reverse: base-1000 decomposition, MSB-first */
static size_t num_to_bytes(u128 n, unsigned char *out, size_t max)
{
    unsigned char tmp[64];
    size_t tlen = 0;
    while (n > 0 && tlen < sizeof(tmp)) {
        unsigned int d = (unsigned int)(n % 1000);
        tmp[tlen++] = (unsigned char)(d & 0xFF);
        n /= 1000;
    }
    size_t len = tlen < max ? tlen : max;
    for (size_t i = 0; i < len; i++)
        out[i] = tmp[tlen - 1 - i];        /* reverse order */
    return len;
}

static uint64_t hash_string(const char *str) {
    uint64_t hash = 14695981039346656037ULL; // FNV offset basis
    const uint64_t fnv_prime = 1099511628211ULL;

    while (*str) {
        hash ^= (unsigned char)(*str++);
        hash *= fnv_prime;
    }

    return hash;
}

static int derive_key(const char *password, unsigned char *key_out)
{
    FILE *f = fopen(PIN_FILE, "rb");
    if (!f) {
        fprintf(stderr, "Cannot open PIN file '%s': %s\n",
                PIN_FILE, strerror(errno));
        return 0;
    }
    char pinhash[1024];
    char pin[6];
    if (!read_password("Pin: ", pin, sizeof(pin))){
        fprintf(stderr, "Failed to read pin\n");
        return EXIT_FAILURE;
    } 
    
    
    size_t pin_len = fread(pinhash, 1, sizeof(pinhash) - 1, f);
    fclose(f);
    while (pin_len > 0 && (pinhash[pin_len-1] == '\n' || pinhash[pin_len-1] == '\r'))
        pin_len--;
    if (pin_len == 0) {
        fprintf(stderr, "PIN file '%s' is empty or invalid\n", PIN_FILE);
        return 0;
    }
    if (strcmp(hash_string(pin), pinhash) != 0){
        printf("Incorrect pin");
        retutn 1;
    }
    size_t pw_len = strlen(password);
    if (pw_len == 0) { fprintf(stderr, "Empty password\n"); return 0; }

    u128 pw_num  = str_to_num((unsigned char *)password, pw_len);
    u128 pin_num = str_to_num((unsigned char *)pin,      pin_len);
    u128 product = pw_num * pin_num;

    unsigned char kb[64];
    size_t klen = num_to_bytes(product, kb, sizeof(kb));
    if (klen == 0) {
        fprintf(stderr, "Key derivation produced no bytes\n");
        return 0;
    }

    for (size_t i = 0; i < AES_KEY_SIZE; i++)
        key_out[i] = kb[i % klen];         /* cyclic fill */
    return 1;
}

/* ================= Password input (no echo) ================= */

static int read_password(const char *prompt, char *buf, size_t bufsize)
{
    struct termios oldt, newt;
    int used_tty = 0;

    fprintf(stderr, "%s", prompt);
    fflush(stderr);

    if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &oldt) == 0) {
        newt = oldt;
        newt.c_lflag &= ~ECHO;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &newt) == 0) used_tty = 1;
    }

    if (!fgets(buf, (int)bufsize, stdin)) {
        if (used_tty) tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
        return 0;
    }
    if (used_tty) {
        tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
        fprintf(stderr, "\n");
    }

    size_t len = strlen(buf);
    if (len > 0 && buf[len-1] == '\n') buf[len-1] = '\0';
    return 1;
}

/* ================= File crypto ================= */

static int encrypt_file(const char *in_path, const char *out_path,
                        const unsigned char *key)
{
    EVP_CIPHER_CTX *ctx = NULL;
    FILE *in = NULL, *out = NULL;
    unsigned char iv[AES_IV_SIZE];
    unsigned char in_buf[BUF_SIZE], out_buf[BUF_SIZE + EVP_MAX_BLOCK_LENGTH];
    int n, outlen, ret = 0;

    if (RAND_bytes(iv, AES_IV_SIZE) != 1) { ERR_print_errors_fp(stderr); return 0; }

    if (!(ctx = EVP_CIPHER_CTX_new()))                             { ERR_print_errors_fp(stderr); goto done; }
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_cbc(), NULL, key, iv) != 1)
                                                                   { ERR_print_errors_fp(stderr); goto done; }
    if (!(in  = fopen(in_path,  "rb"))) { perror(in_path);  goto done; }
    if (!(out = fopen(out_path, "wb"))) { perror(out_path); goto done; }

    if (fwrite(iv, 1, AES_IV_SIZE, out) != AES_IV_SIZE) { perror("write IV"); goto done; }

    while ((n = fread(in_buf, 1, BUF_SIZE, in)) > 0) {
        if (EVP_EncryptUpdate(ctx, out_buf, &outlen, in_buf, n) != 1)
                                                              { ERR_print_errors_fp(stderr); goto done; }
        if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen)
                                                              { perror("write"); goto done; }
    }
    if (ferror(in)) { perror("read"); goto done; }

    if (EVP_EncryptFinal_ex(ctx, out_buf, &outlen) != 1)          { ERR_print_errors_fp(stderr); goto done; }
    if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen)
                                                                  { perror("write final"); goto done; }
    ret = 1;

done:
    if (in)  fclose(in);
    if (out) fclose(out);
    if (ctx) EVP_CIPHER_CTX_free(ctx);
    if (!ret) remove(out_path);
    return ret;
}

static int decrypt_file(const char *in_path, const char *out_path,
                        const unsigned char *key)
{
    EVP_CIPHER_CTX *ctx = NULL;
    FILE *in = NULL, *out = NULL;
    unsigned char iv[AES_IV_SIZE];
    unsigned char in_buf[BUF_SIZE], out_buf[BUF_SIZE + EVP_MAX_BLOCK_LENGTH];
    int n, outlen, ret = 0;

    if (!(in = fopen(in_path, "rb"))) { perror(in_path); goto done; }
    if (fread(iv, 1, AES_IV_SIZE, in) != AES_IV_SIZE) {
        fprintf(stderr, "%s: truncated header\n", in_path);
        goto done;
    }

    if (!(ctx = EVP_CIPHER_CTX_new()))                             { ERR_print_errors_fp(stderr); goto done; }
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), NULL, key, iv) != 1)
                                                                   { ERR_print_errors_fp(stderr); goto done; }
    if (!(out = fopen(out_path, "wb"))) { perror(out_path); goto done; }

    while ((n = fread(in_buf, 1, BUF_SIZE, in)) > 0) {
        if (EVP_DecryptUpdate(ctx, out_buf, &outlen, in_buf, n) != 1)
                                                              { ERR_print_errors_fp(stderr); goto done; }
        if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen)
                                                              { perror("write"); goto done; }
    }
    if (ferror(in)) { perror("read"); goto done; }

    if (EVP_DecryptFinal_ex(ctx, out_buf, &outlen) != 1) {
        fprintf(stderr, "%s: decryption failed (wrong password/PIN or corrupt)\n", in_path);
        ERR_print_errors_fp(stderr);
        goto done;
    }
    if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen)
                                                                  { perror("write final"); goto done; }
    ret = 1;

done:
    if (in)  fclose(in);
    if (out) fclose(out);
    if (ctx) EVP_CIPHER_CTX_free(ctx);
    if (!ret) remove(out_path);
    return ret;
}

/* ================= Directory walker ================= */

static int process_dir(const char *dir_path, int decrypt, const unsigned char *key)
{
    DIR *d = opendir(dir_path);
    if (!d) { perror(dir_path); return 0; }

    size_t cap = 32, count = 0;
    char **names = malloc(cap * sizeof(*names));
    if (!names) { closedir(d); return 0; }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        if (count == cap) {
            cap *= 2;
            char **t = realloc(names, cap * sizeof(*names));
            if (!t) { free(names); closedir(d); return 0; }
            names = t;
        }
        names[count++] = strdup(ent->d_name);
    }
    closedir(d);

    int ok = 1;
    char path[MAX_PATH], out_path[MAX_PATH];

    for (size_t i = 0; i < count; i++) {
        if (snprintf(path, sizeof(path), "%s/%s", dir_path, names[i]) >= (int)sizeof(path)) {
            fprintf(stderr, "path too long: %s\n", names[i]);
            free(names[i]); ok = 0; continue;
        }

        struct stat st;
        if (lstat(path, &st) == -1) { perror(path); free(names[i]); ok = 0; continue; }
        if (S_ISLNK(st.st_mode)) { free(names[i]); continue; }

        if (S_ISDIR(st.st_mode)) {
            if (!process_dir(path, decrypt, key)) ok = 0;
        } else if (S_ISREG(st.st_mode)) {
            if (decrypt) {
                size_t plen = strlen(path), elen = strlen(ENC_EXT);
                if (plen > elen && !strcmp(path + plen - elen, ENC_EXT)) {
                    memcpy(out_path, path, plen - elen);
                    out_path[plen - elen] = '\0';
                    if (decrypt_file(path, out_path, key)) printf("Decrypted: %s\n", out_path);
                    else { fprintf(stderr, "Failed: %s\n", path); ok = 0; }
                }
            } else {
                size_t plen = strlen(path), elen = strlen(ENC_EXT);
                if (plen > elen && !strcmp(path + plen - elen, ENC_EXT)) {
                    free(names[i]); continue;          /* skip already-encrypted */
                }
                if (snprintf(out_path, sizeof(out_path), "%s%s", path, ENC_EXT) >= (int)sizeof(out_path)) {
                    fprintf(stderr, "output path too long: %s\n", path); ok = 0;
                } else if (encrypt_file(path, out_path, key)) {
                    printf("Encrypted: %s\n", out_path);
                } else {
                    fprintf(stderr, "Failed: %s\n", path); ok = 0;
                }
            }
        }
        free(names[i]);
    }
    free(names);
    return ok;
}

/* ================= main ================= */

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <encrypt|decrypt> <directory>\n", argv[0]);
        return EXIT_FAILURE;
    }

    int decrypt;
    if      (!strcmp(argv[1], "encrypt")) decrypt = 0;
    else if (!strcmp(argv[1], "decrypt")) decrypt = 1;
    else { fprintf(stderr, "Unknown mode: %s\n", argv[1]); return EXIT_FAILURE; }

    struct stat st;
    if (stat(argv[2], &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "%s: not a directory\n", argv[2]);
        return EXIT_FAILURE;
    }

    char password[256];
    if (!read_password("Password: ", password, sizeof(password))) {
        fprintf(stderr, "Failed to read password\n");
        return EXIT_FAILURE;
    }

    unsigned char key[AES_KEY_SIZE];
    if (!derive_key(password, key)) {
        fprintf(stderr, "Key derivation failed\n");
        return EXIT_FAILURE;
    }
    memset(password, 0, sizeof(password));

    int ok = process_dir(argv[2], decrypt, key);
    memset(key, 0, sizeof(key));
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}