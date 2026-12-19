#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <glib.h>
#include "connections.h"

#define KEY "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAUsKPrhKz+mot4mm1iLWxdqduhyt3xcx8NE5TlITZZh"

int main(void)
{
    char name[] = "/tmp/t113-key-XXXXXX";
    int fd = g_mkstemp(name);
    assert(fd >= 0);
    close(fd);
    struct request r = {.op=KEY_PREVIEW};
    struct connections out = {0};
    assert(g_file_set_contents(name,KEY " demo@pc\r\n",-1,NULL));
    ssh_import(name, &r, &out);
    assert(!strcmp(out.fingerprint,"SHA256:9Worlqeo4M52EujmWqYE1ezXA50tmH+pc6Sx8BRpA68"));
    /* A stale or missing confirmation cannot authorize even a valid key. */
    r.op = KEY_INSTALL;
    ssh_import(name, &r, &out);
    assert(strstr(out.message, "changed"));
    r.op = KEY_PREVIEW;
    const char *bad[] = {"", "-----BEGIN OPENSSH PRIVATE KEY-----", KEY "\n" KEY,
                         "restrict " KEY, KEY "x", "ssh-ed25519 AAAA", "ssh-rsa abc"};
    for (unsigned i=0; i<G_N_ELEMENTS(bad); i++) {
        assert(g_file_set_contents(name,bad[i],-1,NULL));
        out = (struct connections){0};
        ssh_import(name,&r,&out);
        assert(!*out.fingerprint && *out.message);
    }
    assert(!unlink(name));
}
