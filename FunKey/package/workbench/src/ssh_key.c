/* Accept exactly one ordinary OpenSSH Ed25519 public key. Discard the
 * comment and never copy options, filenames or shell text into root's keys. */
#define _GNU_SOURCE
#include "connections.h"
#include <fcntl.h>
#include <glib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool read_public(const char *path, char encoded[69], char fingerprint[51])
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st;
    char line[1025];
    bool valid = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 &&
        st.st_size < (off_t)sizeof line;
    ssize_t n = valid ? read(fd, line, sizeof line) : -1;
    close(fd);
    if (n < 1 || n != st.st_size || memchr(line, 0, n)) return false;
    if (line[n-1] == '\n') --n;
    if (n && line[n-1] == '\r') --n;
    line[n] = 0;
    if (strpbrk(line, "\r\n") || strncmp(line, "ssh-ed25519", 11) ||
        (line[11] != ' ' && line[11] != '\t')) return false;
    char *body = line + 11;
    body += strspn(body, " \t");
    if (strcspn(body, " \t") != 68) return false;
    body[68] = 0;

    gsize size;
    g_autofree guchar *blob = g_base64_decode(body, &size);
    static const unsigned char prefix[] = "\0\0\0\013ssh-ed25519\0\0\0\040";
    if (size != sizeof(prefix)-1 + 32 || memcmp(blob, prefix, sizeof(prefix)-1)) return false;
    g_autofree char *canonical = g_base64_encode(blob, size);
    if (strcmp(body, canonical)) return false;
    GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
    unsigned char digest[32];
    g_checksum_update(sum, blob, size);
    size = sizeof digest;
    g_checksum_get_digest(sum, digest, &size);
    g_checksum_free(sum);
    g_autofree char *hash = g_base64_encode(digest, size);
    g_snprintf(fingerprint, 51, "SHA256:%.43s", hash);
    strcpy(encoded, canonical);
    return true;
}

void ssh_import(const char *path, const struct request *r, struct connections *out)
{
    char encoded[69], fingerprint[51];
    if (!read_public(path, encoded, fingerprint)) {
        strcpy(out->message, "Copy one Ed25519 public key to t113boy.pub");
    } else if (r->op == KEY_PREVIEW) {
        strcpy(out->fingerprint, fingerprint);
    } else if (r->op != KEY_INSTALL || strcmp(r->fingerprint, fingerprint)) {
        strcpy(out->message, "Key changed. Review it again.");
    } else {
        g_autofree char *reply = NULL;
        int status;
        if (!g_spawn_sync("/", (char *[]){"/usr/bin/t113-ssh","authorize",encoded,NULL},
                NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL,NULL,&reply,NULL,&status,NULL) ||
                !reply || !*reply)
            strcpy(out->message, "Could not install SSH key");
        else g_strlcpy(out->message, g_strstrip(reply), sizeof out->message);
    }
}
