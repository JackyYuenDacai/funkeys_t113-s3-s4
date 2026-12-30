/* Exercise the overlay protocol with a private datagram socket only. */
#define _GNU_SOURCE
#undef NDEBUG
#define WB_PICO_PATH "./pico-%d"
#include "../src/overlay.c"
#include <assert.h>
#include <stdlib.h>

static void slots(const char *flags)
{
    FILE *f = fopen("pico-42.slots", "w");
    assert(f && fputs(flags, f) >= 0 && !fclose(f));
}

static void receive(int fd, char action, int slot)
{
    unsigned char buf[8];
    assert(recv(fd, buf, sizeof buf, MSG_DONTWAIT) == 2);
    assert(buf[0] == action && buf[1] == slot);
}

int main(void)
{
    char dir[] = "/tmp/pico-overlay-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    struct sockaddr_un addr = {.sun_family=AF_UNIX, .sun_path="./pico-42.sock"};
    assert(fd >= 0 && !bind(fd, (struct sockaddr *)&addr, sizeof addr));
    assert(!chmod(addr.sun_path, 0666) && !pico_send(42, 0));
    assert(!chmod(addr.sun_path, 0600));
    assert(!pico_send(43, 0) && pico_send(42, 0));
    receive(fd, 'C', 0);
    assert(pico_slots(42) == -1 && !pico_send(42, 10) && !pico_send(42, 20));
    assert(pico_send(42, 30));
    receive(fd, 'R', 0);
    slots("10x000000");
    assert(pico_slots(42) == -1);
    slots("00000000");
    assert(pico_slots(42) == -1);
    slots("100000001");
    assert(pico_slots(42) == 257);
    assert(!pico_send(42, 19) && !pico_send(42, 29) && !pico_send(42, 31));
    assert(!pico_send(42, 21));
    for (int i = 0; i < 9; ++i) {
        assert(pico_send(42, 10+i));
        receive(fd, i == 0 || i == 8 ? 'O' : 'S', i);
    }
    assert(pico_send(42, 28));
    receive(fd, 'L', 8);
    close(fd);
    assert(!unlink("pico-42.slots") && !unlink(addr.sun_path));
    assert(!chdir("/") && !rmdir(dir));
    return 0;
}
