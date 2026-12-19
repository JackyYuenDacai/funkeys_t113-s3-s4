#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <openssl/evp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LIB "/usr/lib/miyoo64"
#define LOADER LIB "/ld-linux-armhf.so.3"
#define SAVES "/mnt/FunKey/.miyoo64"
#define ROMDIR "/mnt/N64/"
enum { UNSUPPORTED = 43, FAILED = 44 };
struct port { const char *sha1, *folder, *exe, *prefix; };
static const struct port ports[] = {
#include "ports.inc"
    /* Optional, built locally with the matching US cartridge. */
    {"6cea2d46b929a3bb347b060a77fccc83526fb855", "Kirby64", "kirby64", "DRM"},
};

/* Identify the exact revision expected by each native port. Keep the
 * original file untouched. Miyoo64 reads all three N64 byte orders. */
static const struct port *identify(FILE *fp)
{
    struct stat st;
    if (fstat(fileno(fp), &st) || !S_ISREG(st.st_mode) || st.st_size < 4 ||
        st.st_size > 64*1024*1024 || st.st_size % 4) return NULL;
    unsigned char buf[32768], digest[EVP_MAX_MD_SIZE];
    unsigned len;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx) return NULL;
    int ok = EVP_DigestInit_ex(ctx, EVP_sha1(), NULL);
    int swap = -1;
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), fp))) {
        if (n % 4) { ok = 0; break; }
        if (swap < 0) {
            if (!memcmp(buf, "\x80\x37\x12\x40", 4)) swap = 0;
            else if (!memcmp(buf, "\x37\x80\x40\x12", 4)) swap = 1;
            else if (!memcmp(buf, "\x40\x12\x37\x80", 4)) swap = 3;
            else { ok = 0; break; }
        }
        if (swap) for (size_t i = 0; i < n; i += 4) {
            unsigned char word[4];
            memcpy(word, buf+i, 4);
            for (int j = 0; j < 4; j++) buf[i+j] = word[j ^ swap];
        }
        ok = EVP_DigestUpdate(ctx, buf, n);
    }
    ok = ok && !ferror(fp) && EVP_DigestFinal_ex(ctx, digest, &len) && len == 20;
    EVP_MD_CTX_free(ctx);
    if (!ok) return NULL;
    char hex[41];
    for (unsigned i = 0; i < len; i++) snprintf(hex+2*i, 3, "%02x", digest[i]);
    for (size_t i = 0; i < sizeof(ports)/sizeof(*ports); i++)
        if (!strcmp(hex, ports[i].sha1)) return &ports[i];
    return NULL;
}

static int make_dir(const char *path)
{
    return mkdir(path, 0755) && errno != EEXIST;
}

/* The ports open recipes relative to the writable game directory. */
static int recipe(const struct port *p, const char *file)
{
    char source[256];
    snprintf(source, sizeof(source), LIB "/%s/%s", p->folder, file);
    FILE *in = fopen(source, "rb");
    if (!in) return errno != ENOENT;
    unsigned char buf[16384], old[16384];
    size_t n;
    FILE *cached = fopen(file, "rb");
    if (cached) {
        while ((n = fread(buf, 1, sizeof(buf), in)))
            if (fread(old, 1, n, cached) != n || memcmp(old, buf, n)) break;
        int same = !n && !ferror(in) && fgetc(cached) == EOF && !ferror(cached);
        fclose(cached);
        if (same) { fclose(in); return 0; }
        rewind(in);
    }
    FILE *out = fopen(".recipe.tmp", "wb");
    if (!out) { fclose(in); return 1; }
    while ((n = fread(buf, 1, sizeof(buf), in)))
        if (fwrite(buf, 1, n, out) != n) break;
    int failed = n || ferror(in) || ferror(out);
    fclose(in);
    if (fclose(out) || failed || rename(".recipe.tmp", file)) {
        unlink(".recipe.tmp");
        return 1;
    }
    return 0;
}

static void env(const char *key, const char *value)
{
    if (setenv(key, value, 1)) exit(FAILED);
}

static void option(const char *prefix, const char *name, const char *value)
{
    char key[64];
    snprintf(key, sizeof(key), "%s_%s", prefix, name);
    env(key, value);
}

int main(int argc, char **argv)
{
    char rom[PATH_MAX];
    if (argc != 2 || !realpath(argv[1], rom) || strncmp(rom, ROMDIR, strlen(ROMDIR)))
        return UNSUPPORTED;
    FILE *fp = fopen(rom, "rb");
    if (!fp) return FAILED;
    const struct port *p = identify(fp);
    fclose(fp);
    if (!p) return UNSUPPORTED;

    char dir[128], data[160], exe[160];
    snprintf(dir, sizeof(dir), SAVES "/%s", p->folder);
    snprintf(data, sizeof(data), "%s/data", dir);
    snprintf(exe, sizeof(exe), LIB "/%s/%s", p->folder, p->exe);
    if (!strcmp(p->folder, "Kirby64")) {
        if (access(exe, X_OK)) return UNSUPPORTED;
        env("DRM_SAVE_DIR", data);
        env("DRM_INTRES", "100");
        env("DRM_DYNRES", "0");
        env("DRM_2DBILIN", "0");
        env("DRM_CPUDRAW", "0");
    }
    if (access(exe, X_OK) || make_dir(SAVES) || make_dir(dir) || chdir(dir) ||
        make_dir("data") || recipe(p, "recipes.bin") || recipe(p, "embedded.bin") ||
        recipe(p, "mm_recipes.bin") || recipe(p, "hm64_recipes.bin") ||
        recipe(p, "oot_recipes.bin")) return FAILED;

    if (!freopen("data/console.log", "w", stderr) || dup2(2, 1) < 0) return FAILED;
    const char *id = p->prefix;
    env("HOME", dir);
    env("SDL_VIDEODRIVER", "t113");
    env("SDL_AUDIODRIVER", "alsa");
    env("AUDIODEV", "default");
    env("ALSA_CONFIG_PATH", "/usr/games/drastic/t113boy-alsa.conf");
    env("MIYOO_HWBLIT", "0");
    env("MIYOO_CPUCLOCK", "0");
    option(id, "ROM", rom);
    option(id, "DATA", !strcmp(id, "MK64") || !strcmp(id, "SF64") ||
           !strcmp(id, "SM64") ? dir : data);
    option(id, "MIYOO_MODE", "640x480");
    option(id, "ROTATE", "0");
    option(id, "FLIPFILL", "0");
    option(id, "CPUCLOCK", "0");
    option(id, "WATCH", "0");
    option(id, "HWBLIT", "0");
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");
    char *args[] = {LOADER, "--library-path", LIB ":/usr/games/drastic/hack/lib",
                    exe, "--basedir", dir, "--savedir", data, NULL};
    if (strcmp(id, "PD")) args[4] = NULL;
    execv(LOADER, args);
    perror("Miyoo64");
    return FAILED;
}
