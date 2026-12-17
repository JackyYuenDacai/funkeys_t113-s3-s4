#define _POSIX_C_SOURCE 200809L
#include "wb.h"
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int wb_volume(void)
{
    FILE *f = popen("/usr/sbin/fw_printenv -n volume 2>/dev/null", "r");
    if (!f) return -1;
    int v;
    bool valid = fscanf(f,"%d",&v)==1 && v>=0 && v<=100;
    return pclose(f)==0 && valid ? v : -1;
}

int board_battery(void)
{
    int v;
    FILE *f = fopen("/dev/pmhid-67-soc","r");
    if (f) {
        bool valid = fscanf(f,"%d",&v)==1 && v>=0 && v<=100;
        fclose(f);
        return valid ? v : -1;
    }
    /* Only read the STM32 when declared by this board and unbound. */
    char name[32];
    f = fopen("/sys/bus/i2c/devices/0-0067/name","r");
    if (!f) return -1;
    bool pmhid = fscanf(f,"%31s",name)==1 && !strcmp(name,"pmhid");
    fclose(f);
    if (!pmhid || !access("/sys/bus/i2c/devices/0-0067/driver", F_OK)) return -1;
    int fd = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    unsigned char reg = 0x70, soc[2] = {0};
    struct i2c_msg msg[] = {{0x67,0,1,&reg},{0x67,I2C_M_RD,2,soc}};
    struct i2c_rdwr_ioctl_data transfer = {msg,2};
    int rc = ioctl(fd,I2C_RDWR,&transfer);
    close(fd);
    return rc==2 && soc[1]==0 && soc[0]<=100 ? soc[0] : -1;
}

#include "controls.h"
#include <sys/wait.h>

#define PICTURE "/sys/class/disp/disp/attr/enhance_bright"
int picture_level(void)
{
    FILE *f = fopen(PICTURE, "r");
    if (!f) return -1;
    int level;
    bool ok = fscanf(f, "%d", &level) == 1 && level >= 0 && level <= 100;
    fclose(f);
    return ok ? level : -1;
}

int adjust_control(enum action action)
{
    if (action == BRIGHTER || action == DIMMER) {
        int old = picture_level();
        if (old < 20 || old > 80) return -1;
        int value = old + (action == BRIGHTER ? 5 : -5);
        if (value < 20 || value > 80) return old;
        FILE *f = fopen(PICTURE, "w");
        if (!f) return -1;
        int n = fprintf(f, "%d\n", value);
        return fclose(f) || n < 0 ? -1 : picture_level();
    }
    if (action != LOUDER && action != QUIETER) return -1;
    int old = wb_volume();
    if (old < 0) return -1;
    int value = old + (action == LOUDER ? 15 : -15);
    value = value < 0 ? 0 : value > 100 ? 100 : value;
    if (value == old) return old;
    char arg[8];
    snprintf(arg, sizeof(arg), "%d", value);
    pid_t pid = fork();
    if (!pid) {
        execl("/usr/local/sbin/volume", "volume", "set", arg, (char *)NULL);
        _exit(127);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || status) return -1;
    return wb_volume() == value ? value : -1;
}
