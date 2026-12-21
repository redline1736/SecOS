#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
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
#define PIN_FILE     "/sys/code/pin.txt"
#define PIN_MAX_LEN  5

typedef unsigned __int128 u128;

/* ================= Key derivation ================= */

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
        out[i] = tmp[tlen - 1 - i];
    return len;
}

static uint64_t hash_string(const char *str)
{
    uint64_t hash = 14695981039346656037ULL;
    const uint64_t fnv_prime = 1099511628211ULL;
    while (*str) {
        hash ^= (unsigned char)(*str++);
        hash *= fnv_prime;
    }
    return hash;
}

/* ================= Console I/O ================= */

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
    if (len > 0 && buf[len - 1] == '\n') buf[len - 1] = '\0';
    return 1;
}

/* ================= PIN + password authentication ================= */

/*
 * Validate PIN against /sys/code/pin.txt, then read password.
 * For encryption we ask for the password twice (confirmation).
 * For decryption we ask once (validation happens via actual decryption).
 *
 * Returns 1 on success with key_out filled, 0 on failure.
 */
static int authenticate_and_derive(unsigned char *key_out, int is_decrypt)
{
    FILE *f = fopen(PIN_FILE, "rb");
    if (!f) {
        fprintf(stderr, "Cannot open PIN file '%s': %s\n",
                PIN_FILE, strerror(errno));
        return 0;
    }

    char pinhash[1024];
    size_t phlen = fread(pinhash, 1, sizeof(pinhash) - 1, f);
    fclose(f);
    while (phlen > 0 && (pinhash[phlen - 1] == '\n' || pinhash[phlen - 1] == '\r'))
        phlen--;
    pinhash[phlen] = '\0';

    if (phlen == 0) {
        fprintf(stderr, "PIN file '%s' is empty\n", PIN_FILE);
        return 0;
    }

    /* -------- PIN -------- */
    char pin_buf[64];
    if (!read_password("PIN (max 5 digits): ", pin_buf, sizeof(pin_buf))) {
        fprintf(stderr, "Failed to read PIN\n");
        return 0;
    }
    if (strlen(pin_buf) == 0 || strlen(pin_buf) > PIN_MAX_LEN) {
        fprintf(stderr, "PIN must be 1-%d characters\n", PIN_MAX_LEN);
        return 0;
    }

    char computed[32];
    snprintf(computed, sizeof(computed), "%llu",
             (unsigned long long)hash_string(pin_buf));

    if (strcmp(computed, pinhash) != 0) {
        fprintf(stderr, "Incorrect PIN\n");
        return 0;
    }

    /* -------- Password -------- */
    char password[256];
    if (!read_password("Password: ", password, sizeof(password))) {
        fprintf(stderr, "Failed to read password\n");
        return 0;
    }
    if (password[0] == '\0') {
        fprintf(stderr, "Empty password\n");
        return 0;
    }

    /* -------- Password confirmation (encrypt only) -------- */
    if (!is_decrypt) {
        char password2[256];
        if (!read_password("Confirm password: ", password2, sizeof(password2))) {
            fprintf(stderr, "Failed to read confirmation\n");
            memset(password, 0, sizeof(password));
            return 0;
        }
        if (strcmp(password, password2) != 0) {
            fprintf(stderr, "Passwords do not match\n");
            memset(password, 0, sizeof(password));
            memset(password2, 0, sizeof(password2));
            return 0;
        }
        memset(password2, 0, sizeof(password2));
    }

    /* -------- Derive key = f(password, pin) -------- */
    size_t pw_len  = strlen(password);
    size_t pin_len = strlen(pin_buf);

    u128 pw_num  = str_to_num((unsigned char *)password, pw_len);
    u128 pin_num = str_to_num((unsigned char *)pin_buf, pin_len);
    u128 product = pw_num * pin_num;

    unsigned char kb[64];
    size_t klen = num_to_bytes(product, kb, sizeof(kb));
    if (klen == 0) {
        fprintf(stderr, "Key derivation produced no bytes\n");
        memset(password, 0, sizeof(password));
        memset(pin_buf, 0, sizeof(pin_buf));
        return 0;
    }

    for (size_t i = 0; i < AES_KEY_SIZE; i++)
        key_out[i] = kb[i % klen];

    memset(password, 0, sizeof(password));
    memset(pin_buf, 0, sizeof(pin_buf));
    memset(kb, 0, sizeof(kb));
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

    if (!(ctx = EVP_CIPHER_CTX_new())) { ERR_print_errors_fp(stderr); goto done; }
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_cbc(), NULL, key, iv) != 1) {
        ERR_print_errors_fp(stderr); goto done;
    }
    if (!(in  = fopen(in_path,  "rb"))) { perror(in_path);  goto done; }
    if (!(out = fopen(out_path, "wb"))) { perror(out_path); goto done; }

    if (fwrite(iv, 1, AES_IV_SIZE, out) != AES_IV_SIZE) { perror("write IV"); goto done; }

    while ((n = fread(in_buf, 1, BUF_SIZE, in)) > 0) {
        if (EVP_EncryptUpdate(ctx, out_buf, &outlen, in_buf, n) != 1) {
            ERR_print_errors_fp(stderr); goto done;
        }
        if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen) {
            perror("write"); goto done;
        }
    }
    if (ferror(in)) { perror("read"); goto done; }

    if (EVP_EncryptFinal_ex(ctx, out_buf, &outlen) != 1) {
        ERR_print_errors_fp(stderr); goto done;
    }
    if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen) {
        perror("write final"); goto done;
    }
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

    if (!(ctx = EVP_CIPHER_CTX_new())) { ERR_print_errors_fp(stderr); goto done; }
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), NULL, key, iv) != 1) {
        ERR_print_errors_fp(stderr); goto done;
    }
    if (!(out = fopen(out_path, "wb"))) { perror(out_path); goto done; }

    while ((n = fread(in_buf, 1, BUF_SIZE, in)) > 0) {
        if (EVP_DecryptUpdate(ctx, out_buf, &outlen, in_buf, n) != 1) {
            ERR_print_errors_fp(stderr); goto done;
        }
        if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen) {
            perror("write"); goto done;
        }
    }
    if (ferror(in)) { perror("read"); goto done; }

    if (EVP_DecryptFinal_ex(ctx, out_buf, &outlen) != 1) {
        fprintf(stderr, "%s: decryption failed (wrong password or corrupt)\n", in_path);
        ERR_print_errors_fp(stderr);
        goto done;
    }
    if (outlen > 0 && fwrite(out_buf, 1, (size_t)outlen, out) != (size_t)outlen) {
        perror("write final"); goto done;
    }
    ret = 1;

done:
    if (in)  fclose(in);
    if (out) fclose(out);
    if (ctx) EVP_CIPHER_CTX_free(ctx);
    if (!ret) remove(out_path);
    return ret;
}

/* ================= Directory walker ================= */

static int process_dir(const char *dir_path, int decrypt,
                       const unsigned char *key, int remove_source)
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
            if (!process_dir(path, decrypt, key, remove_source)) ok = 0;
        } else if (S_ISREG(st.st_mode)) {
            size_t plen = strlen(path), elen = strlen(ENC_EXT);
            int is_enc = (plen > elen && !strcmp(path + plen - elen, ENC_EXT));

            if (decrypt) {
                if (is_enc) {
                    memcpy(out_path, path, plen - elen);
                    out_path[plen - elen] = '\0';
                    if (decrypt_file(path, out_path, key)) {
                        printf("Decrypted: %s\n", out_path);
                        if (remove_source) remove(path);
                    } else {
                        fprintf(stderr, "Failed: %s\n", path);
                        ok = 0;
                    }
                }
            } else {
                if (is_enc) { free(names[i]); continue; }
                if (snprintf(out_path, sizeof(out_path), "%s%s", path, ENC_EXT) >= (int)sizeof(out_path)) {
                    fprintf(stderr, "output path too long: %s\n", path);
                    ok = 0;
                } else if (encrypt_file(path, out_path, key)) {
                    printf("Encrypted: %s\n", out_path);
                    if (remove_source) remove(path);
                } else {
                    fprintf(stderr, "Failed: %s\n", path);
                    ok = 0;
                }
            }
        }
        free(names[i]);
    }
    free(names);
    return ok;
}

/* Does the directory contain at least one file that needs processing? */
static int dir_has_work(const char *dir_path, int decrypt)
{
    DIR *d = opendir(dir_path);
    if (!d) return 0;

    struct dirent *ent;
    char path[MAX_PATH];
    int found = 0;

    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        snprintf(path, sizeof(path), "%s/%s", dir_path, ent->d_name);

        struct stat st;
        if (lstat(path, &st) == -1) continue;
        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (dir_has_work(path, decrypt)) { found = 1; break; }
        } else if (S_ISREG(st.st_mode)) {
            size_t plen = strlen(path), elen = strlen(ENC_EXT);
            int is_enc = (plen > elen && !strcmp(path + plen - elen, ENC_EXT));
            if (decrypt && is_enc) { found = 1; break; }
            if (!decrypt && !is_enc) { found = 1; break; }
        }
    }
    closedir(d);
    return found;
}

/* ================= main ================= */

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr,
                "Usage: %s <encrypt|decrypt> <directory> [--remove-source]\n",
                argv[0]);
        return EXIT_FAILURE;
    }

    int decrypt;
    if      (!strcmp(argv[1], "encrypt")) decrypt = 0;
    else if (!strcmp(argv[1], "decrypt")) decrypt = 1;
    else { fprintf(stderr, "Unknown mode: %s\n", argv[1]); return EXIT_FAILURE; }

    int remove_source = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--remove-source")) remove_source = 1;
        else { fprintf(stderr, "Unknown option: %s\n", argv[i]); return EXIT_FAILURE; }
    }

    struct stat st;
    if (stat(argv[2], &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "%s: not a directory\n", argv[2]);
        return EXIT_FAILURE;
    }

    /* Skip if there's nothing to do (no prompt on empty dir) */
    if (!dir_has_work(argv[2], decrypt)) {
        printf("Nothing to %s in %s\n", decrypt ? "decrypt" : "encrypt", argv[2]);
        return EXIT_SUCCESS;
    }

    /* On decrypt, allow retries if the password is wrong */
    int max_attempts = decrypt ? 3 : 1;

    for (int attempt = 0; attempt < max_attempts; attempt++) {
        unsigned char key[AES_KEY_SIZE];

        if (!authenticate_and_derive(key, decrypt)) {
            if (attempt + 1 < max_attempts) {
                fprintf(stderr, "\nRetrying (attempt %d/%d)...\n\n",
                        attempt + 2, max_attempts);
                continue;
            }
            fprintf(stderr, "Authentication failed\n");
            return EXIT_FAILURE;
        }

        printf("\n%s %s ...\n",
               decrypt ? "Decrypting" : "Encrypting", argv[2]);

        int ok = process_dir(argv[2], decrypt, key, remove_source);
        memset(key, 0, sizeof(key));

        if (ok) {
            printf("%s complete.\n", decrypt ? "Decryption" : "Encryption");
            return EXIT_SUCCESS;
        }

        if (attempt + 1 < max_attempts) {
            fprintf(stderr, "\n%s failed — likely wrong password. "
                            "Retrying (attempt %d/%d)...\n\n",
                    decrypt ? "Decryption" : "Encryption",
                    attempt + 2, max_attempts);
        }
    }

    return EXIT_FAILURE;
}