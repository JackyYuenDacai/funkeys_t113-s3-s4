/* Passive FTP for the removable FAT volume. Started only by the Storage
 * screen. stdin is the lifetime pipe, stdout the private ready message. */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/magic.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef FTP_ROOT
#define FTP_ROOT "/mnt"
#endif
#define CLIENTS 4
#define TIMEOUT 180

static struct sockaddr_in local;
static uint32_t netmask;
static char password[13];
static volatile sig_atomic_t stopping;
static void stop(int signo) { (void)signo; stopping=1; }

static bool wifi(int fd,struct sockaddr_in *addr)
{
    struct ifreq req={.ifr_name="wlan0"};
    if(ioctl(fd,SIOCGIFADDR,&req)) return false;
    memcpy(addr,&req.ifr_addr,sizeof(*addr));
    if(ioctl(fd,SIOCGIFNETMASK,&req)) return false;
    struct sockaddr_in mask;
    memcpy(&mask,&req.ifr_netmask,sizeof mask);
    netmask=mask.sin_addr.s_addr;
    return netmask && addr->sin_addr.s_addr;
}

static int listener(int port)
{
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0), one=1;
    if(fd<0) return -1;
    local.sin_port=htons(port);
    setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
    if((port && setsockopt(fd,SOL_SOCKET,SO_BINDTODEVICE,"wlan0",6)) ||
       bind(fd,(struct sockaddr *)&local,sizeof local) || listen(fd,CLIENTS)) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool send_all(int fd,const char *p,size_t n)
{
    while(n && !stopping) {
        ssize_t sent=write(fd,p,n);
        if(sent<=0) return false;
        p+=sent;
        n-=sent;
    }
    return !n;
}

static int passive(int fd,bool extended)
{
    int s=listener(0);
    struct sockaddr_in addr;
    socklen_t n=sizeof addr;
    if(s<0 || getsockname(s,(struct sockaddr *)&addr,&n)) {
        if(s>=0) close(s);
        dprintf(fd,"425 No data port\r\n");
        return -1;
    }
    unsigned port=ntohs(addr.sin_port);
    const unsigned char *ip=(const unsigned char *)&addr.sin_addr.s_addr;
    if(extended) dprintf(fd,"229 Entering Extended Passive Mode (|||%u|)\r\n",port);
    else dprintf(fd,"227 Entering Passive Mode (%u,%u,%u,%u,%u,%u)\r\n",
                 ip[0],ip[1],ip[2],ip[3],port/256,port%256);
    return s;
}

static int data_socket(int s,uint32_t peer)
{
    struct pollfd p={.fd=s,.events=POLLIN};
    if(s<0 || poll(&p,1,10000)<=0) return -1;
    struct sockaddr_in from;
    socklen_t n=sizeof from;
    int data=accept(s,(struct sockaddr *)&from,&n);
    if(data>=0 && from.sin_addr.s_addr!=peer) { close(data); return -1; }
    return data;
}

static bool listing(int fd,const char *path,bool names)
{
    if(*path=='-') {
        path+=strcspn(path," ");
        while(*path==' ') ++path;
    }
    DIR *dir=opendir(*path ? path : ".");
    if(!dir) return false;
    bool ok=true;
    struct dirent *entry;
    while(!stopping && (entry=readdir(dir))) {
        const char *name=entry->d_name;
        if(!strcmp(name,".") || !strcmp(name,"..") || strpbrk(name,"\r\n")) continue;
        struct stat st;
        if(fstatat(dirfd(dir),name,&st,AT_SYMLINK_NOFOLLOW)) continue;
        char date[24];
        strftime(date,sizeof date,"%b %e %Y",gmtime(&st.st_mtime));
        int sent=names ? dprintf(fd,"%s\r\n",name) :
            dprintf(fd,"%crwxr-xr-x 1 t113boy users %lld %s %s\r\n",
                    S_ISDIR(st.st_mode)?'d':'-',(long long)st.st_size,date,name);
        if(sent<=0) { ok=false; break; }
        alarm(TIMEOUT);
    }
    closedir(dir);
    return ok && !stopping;
}

static bool transfer(int data,const char *name,bool upload,off_t offset)
{
    /* Write alongside the destination. Failed uploads leave the old file intact. */
    char tmp[PATH_MAX];
    int file;
    if(upload) {
        const char *slash=strrchr(name,'/');
        int prefix=slash ? (int)(slash-name)+1 : 0;
        if(!name[prefix] || offset ||
           snprintf(tmp,sizeof tmp,"%.*s.t113-XXXXXX",prefix,name)>=(int)sizeof tmp) return false;
        file=mkstemp(tmp);
    } else file=open(name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(file<0) return false;
    struct stat st;
    bool ok=!fstat(file,&st) && S_ISREG(st.st_mode) &&
            (!offset || (offset<=st.st_size && lseek(file,offset,SEEK_SET)==offset));
    char buf[32768];
    while(ok && !stopping) {
        alarm(TIMEOUT);
        ssize_t got=read(upload ? data : file,buf,sizeof buf);
        if(!got) break;
        ok=got>0 && send_all(upload ? file : data,buf,got);
    }
    if(upload && ok && !stopping && fsync(file)) ok=false;
    if(close(file) || stopping) ok=false;
    if(upload && (!ok || rename(tmp,name))) { unlink(tmp); return false; }
    return ok;
}

static void session(int fd,uint32_t peer)
{
    bool user=false,logged=false;
    int pasv=-1;
    char line[PATH_MAX+16], source[PATH_MAX]="";
    off_t offset=0;
    FILE *input=fdopen(fd,"r");
    if(!input) return;
    alarm(30);
    dprintf(fd,"220 T113Boy storage\r\n");
    while(!stopping && fgets(line,sizeof line,input)) {
        if(!strchr(line,'\n')) break;
        line[strcspn(line,"\r\n")]=0;
        char *arg=strchr(line,' ');
        if(arg) *arg++=0;
        else arg=line+strlen(line);
#define IS(s) (!strcasecmp(line,s))
        if(IS("QUIT")) { dprintf(fd,"221 Goodbye\r\n"); break; }
        if(IS("FEAT")) dprintf(fd,"211-Features\r\n UTF8\r\n EPSV\r\n SIZE\r\n MDTM\r\n REST STREAM\r\n211 End\r\n");
        else if(IS("USER")) {
            user=!strcasecmp(arg,"t113boy");
            logged=false;
            dprintf(fd,"331 Password required\r\n");
        } else if(IS("PASS")) {
            if(!user || strcmp(arg,password)) {
                dprintf(fd,"530 Login failed\r\n");
                break;
            }
            logged=true;
            dprintf(fd,"230 Logged in\r\n");
        } else if(!logged) dprintf(fd,"530 Login required\r\n");
        else if(IS("SYST")) dprintf(fd,"215 UNIX Type: L8\r\n");
        else if(IS("TYPE") || IS("NOOP") || IS("OPTS") || IS("MODE") || IS("STRU"))
            dprintf(fd,"200 OK\r\n");
        else if(IS("PWD") || IS("XPWD")) {
            char cwd[PATH_MAX];
            if(getcwd(cwd,sizeof cwd)) dprintf(fd,"257 \"%s\"\r\n",cwd);
            else dprintf(fd,"550 Path unavailable\r\n");
        } else if(IS("PASV") || IS("EPSV")) {
            if(pasv>=0) close(pasv);
            pasv=passive(fd,IS("EPSV"));
        } else if(IS("LIST") || IS("NLST") || IS("RETR") || IS("STOR")) {
            if(pasv<0) { dprintf(fd,"425 Use passive mode\r\n"); continue; }
            dprintf(fd,"150 Opening data connection\r\n");
            int data=data_socket(pasv,peer);
            close(pasv);
            pasv=-1;
            bool ok=data>=0 && ((IS("LIST") || IS("NLST")) ?
                listing(data,arg,IS("NLST")) : transfer(data,arg,IS("STOR"),offset));
            if(data>=0) close(data);
            offset=0;
            dprintf(fd,ok ? "226 Complete\r\n" : "550 Transfer failed\r\n");
        } else if(IS("REST")) {
            char *end;
            errno=0;
            long long n=strtoll(arg,&end,10);
            if(errno || end==arg || *end || n<0) dprintf(fd,"501 Invalid offset\r\n");
            else { offset=n; dprintf(fd,"350 Offset accepted\r\n"); }
        } else if(IS("SIZE") || IS("MDTM")) {
            struct stat st;
            if(stat(arg,&st) || !S_ISREG(st.st_mode)) dprintf(fd,"550 File unavailable\r\n");
            else if(IS("SIZE")) dprintf(fd,"213 %lld\r\n",(long long)st.st_size);
            else {
                char date[24];
                strftime(date,sizeof date,"%Y%m%d%H%M%S",gmtime(&st.st_mtime));
                dprintf(fd,"213 %s\r\n",date);
            }
        } else if(IS("RNFR") && strlen(arg)<sizeof source && !access(arg,F_OK)) {
            strcpy(source,arg);
            dprintf(fd,"350 Destination required\r\n");
        } else if(IS("MKD")) {
            if(!mkdir(arg,0755)) dprintf(fd,"257 \"%s\" created\r\n",arg);
            else dprintf(fd,"550 Cannot create directory\r\n");
        } else {
            int rc;
            if(IS("CWD")) rc=chdir(arg);
            else if(IS("CDUP")) rc=chdir("..");
            else if(IS("DELE")) rc=unlink(arg);
            else if(IS("RMD")) rc=rmdir(arg);
            else if(IS("RNTO") && *source) { rc=rename(source,arg); source[0]=0; }
            else { dprintf(fd,"502 Command unsupported\r\n"); continue; }
            dprintf(fd,rc ? "550 Operation failed\r\n" : "250 OK\r\n");
        }
        if(logged) alarm(TIMEOUT);
#undef IS
    }
    if(pasv>=0) close(pasv);
    fclose(input);
}

static time_t uptime(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    return now.tv_sec;
}

int main(void)
{
    unsigned char random[12];
    int rng=open("/dev/urandom",O_RDONLY);
    if(rng<0 || read(rng,random,sizeof random)!=sizeof random) return 1;
    close(rng);
    for(unsigned i=0;i<sizeof random;i++) password[i]="ABCDEFGHJKLMNPQRSTUVWXYZ23456789"[random[i]&31];
    int probe=socket(AF_INET,SOCK_DGRAM,0);
    if(probe<0 || !wifi(probe,&local)) return 1;
    int server=listener(2121);
    struct statfs fs;
    if(server<0 || chdir(FTP_ROOT) || statfs(".",&fs) || fs.f_type!=MSDOS_SUPER_MAGIC ||
       chroot(".") || chdir("/") || prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) return 1;
    signal(SIGPIPE,SIG_IGN);
    struct sigaction sa={.sa_handler=stop};
    sigaction(SIGTERM,&sa,NULL);
    struct pollfd events[]={{STDIN_FILENO,POLLIN,0},{server,POLLIN,0}};
    pid_t client[CLIENTS]={0};
    time_t last=uptime();
    if(dprintf(STDOUT_FILENO,"%s %s\n",inet_ntoa(local.sin_addr),password)<0) return 1;
    close(STDOUT_FILENO);
    while(!stopping) {
        int slot=-1;
        for(int i=0;i<CLIENTS;i++) {
            if(client[i] && waitpid(client[i],NULL,WNOHANG)>0) client[i]=0;
            if(!client[i]) slot=i;
            else last=uptime();
        }
        struct sockaddr_in addr;
        if(!wifi(probe,&addr) || addr.sin_addr.s_addr!=local.sin_addr.s_addr || uptime()-last>=600) break;
        int n=poll(events,2,1000);
        if(n<0 || events[0].revents) break;
        if(!n || !(events[1].revents&POLLIN)) continue;
        struct sockaddr_in peer;
        socklen_t len=sizeof peer;
        int fd=accept(server,(struct sockaddr *)&peer,&len);
        if(fd<0) continue;
        if(slot>=0 && ((peer.sin_addr.s_addr^local.sin_addr.s_addr)&netmask)==0) {
            pid_t owner=getpid(), pid=fork();
            if(!pid) {
                close(server); close(probe); close(STDIN_FILENO);
                /* FAT files belong to uid 0. Drop all capabilities before
                 * parsing client input and retain only owner permissions. */
                struct __user_cap_header_struct h={.version=_LINUX_CAPABILITY_VERSION_3};
                struct __user_cap_data_struct caps[2]={{0}};
                if(syscall(SYS_capset,&h,caps) ||
                   prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner) _exit(1);
                sigaction(SIGALRM,&sa,NULL);
                session(fd,peer.sin_addr.s_addr);
                _exit(0);
            }
            if(pid>0) client[slot]=pid;
        }
        close(fd);
    }
    close(server);
    for(int i=0;i<CLIENTS;i++) if(client[i]) kill(client[i],SIGTERM);
    for(int i=0;i<CLIENTS;i++) if(client[i]) {
        for(int j=0;j<20;j++) {
            if(waitpid(client[i],NULL,WNOHANG)!=0) break;
            usleep(10000);
        }
    }
    return 0;
}
