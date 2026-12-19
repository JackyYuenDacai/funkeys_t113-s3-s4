#define _GNU_SOURCE
#include "connections.h"
#include <arpa/inet.h>
#include <errno.h>
#include <glib.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static GPid ftp;
static int lifetime = -1;
static char host[16], password[13];

static void release_ftp(void)
{
    if (lifetime >= 0) close(lifetime);
    lifetime = -1;
    if (ftp) g_spawn_close_pid(ftp);
    ftp = 0;
    host[0] = 0;
    memset(password, 0, sizeof password);
}

bool connection_ftp_alive(void)
{
    if (!ftp) return false;
    pid_t result = waitpid(ftp, NULL, WNOHANG);
    if (!result || (result < 0 && errno == EINTR)) return true;
    release_ftp();
    return false;
}

void connection_ftp_stop(void)
{
    if (!ftp) return;
    close(lifetime);
    lifetime = -1;
    for (int i = 0; i < 100 && connection_ftp_alive(); i++) g_usleep(10000);
    if (ftp) {
        kill(ftp, SIGKILL);
        while (waitpid(ftp, NULL, 0) < 0 && errno == EINTR) {}
        release_ftp();
    }
}

/* No session credentials in command arguments, environment or persistent
 * settings. The server exits on EOF even if Startup is interrupted. */
void connection_ftp(enum operation op, struct connections *out)
{
    if (op == FTP_STOP) {
        connection_ftp_stop();
        sync();
        return;
    }
    if (!connection_ftp_alive() && op == FTP_START) {
        int pipefd;
        if (!g_spawn_async_with_pipes("/", (char *[]){"/usr/bin/t113-ftp", NULL}, NULL,
                G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_CLOEXEC_PIPES | G_SPAWN_STDERR_TO_DEV_NULL,
                NULL, NULL, &ftp, &lifetime, &pipefd, NULL, NULL)) {
            strcpy(out->message, "Cannot start FTP helper");
            return;
        }
        struct pollfd p = {.fd=pipefd, .events=POLLIN};
        char line[48] = {0};
        struct in_addr ip;
        bool ready = poll(&p, 1, 3000) > 0 && read(pipefd,line,sizeof line-1) > 0 &&
            sscanf(line,"%15s %12s",host,password) == 2 && strlen(password) == 12 &&
            inet_pton(AF_INET,host,&ip) == 1;
        close(pipefd);
        if (!ready) {
            connection_ftp_stop();
            strcpy(out->message, "Connect Wi-Fi and check that port 2121 is free");
            return;
        }
    }
    if (ftp) {
        strcpy(out->ftp_host,host);
        strcpy(out->ftp_password,password);
    }
}

void connection_ssh(const struct request *request, struct connections *out)
{
    char *op = request->op != POWER ? "status" : request->enable ? "start" : "stop";
    g_autofree char *reply = NULL;
    int status;
    if (!g_spawn_sync("/", (char *[]){"/usr/bin/t113-ssh",op,NULL}, NULL,
            G_SPAWN_STDERR_TO_DEV_NULL, NULL,NULL,&reply,NULL,&status,NULL) || !reply) {
        strcpy(out->message, "SSH service unavailable");
        return;
    }
    g_strstrip(reply);
    out->powered = status == 0 && *reply;
    if (status != 0) g_strlcpy(out->message,reply,sizeof out->message);
    if (out->powered) g_snprintf(out->status,sizeof out->status,"ssh -p 2222 root@%.15s",reply);
    else strcpy(out->status, "Off    /    Wi-Fi, public key only");
}
