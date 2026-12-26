/* Included once by in_sdl.c. Use Linux button codes for the Bluetooth
 * controller, independent of SDL 1.2 joystick enumeration and reconnects. */
#include <errno.h>
#include <fcntl.h>
#include <sys/inotify.h>
#include <unistd.h>
#include "gamepad.h"

static const SDLKey pad_keys[PAD_COUNT] = {
	SDLK_u, SDLK_d, SDLK_l, SDLK_r, SDLK_b, SDLK_a, SDLK_x, SDLK_y,
	SDLK_m, SDLK_n, SDLK_v, SDLK_o, SDLK_s, SDLK_k, SDLK_q
};

static int wireless_pad(const char *name)
{
	return name && strcmp(name, "Wireless Controller") == 0;
}

static int open_pad(struct gamepad *pad)
{
	for (int i = 0; i < 32; i++) {
		char path[48], name[128] = {0};
		/* evdev_release waits for an RCU grace period per close. Probing
		 * every input on the game thread freezes the T113 for ~280 ms.
		 * Look up the name in sysfs, then recheck after open for hotplug. */
		snprintf(path, sizeof(path), "/sys/class/input/event%d/device/name", i);
		FILE *info = fopen(path, "r");
		if (!info) continue;
		int found = fgets(name, sizeof(name), info) != NULL;
		fclose(info);
		name[strcspn(name, "\n")] = 0;
		if (!found || !wireless_pad(name)) continue;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0 &&
		    wireless_pad(name) && pad_probe(fd, pad)) {
			fprintf(stderr, "PicoArch: %s on %s\n", name, path);
			return fd;
		}
		close(fd);
	}
	return -1;
}

static void pad_menu_changes(unsigned changed, unsigned held)
{
	for (int i = 0; i < PAD_COUNT; i++) {
		if (!(changed & (1u << i))) continue;
		SDL_Event ev = {0};
		ev.type = (held & (1u << i)) ? SDL_KEYDOWN : SDL_KEYUP;
		ev.key.state = ev.type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
		/* Match Startup's Cross confirm and Circle back in menus. */
		ev.key.keysym.sym = i == PAD_A ? SDLK_a : i == PAD_B ? SDLK_b : pad_keys[i];
		SDL_PushEvent(&ev);
	}
}

/* Pick up a newly connected controller on the next input poll. Keep a
 * fallback for devtmpfs races and kernels without inotify. Only check the
 * nonblocking watch while disconnected. */
static int pad_scan_due(Uint32 now)
{
	static int watch = -2;
	static Uint32 retry;
	if (watch == -2) {
		watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
		if (watch >= 0 && inotify_add_watch(watch, "/dev/input",
		    IN_CREATE | IN_MOVED_TO | IN_ATTRIB) < 0) {
			close(watch);
			watch = -1;
		}
	}
	char events[1024];
	int changed = watch >= 0 && read(watch, events, sizeof(events)) > 0;
	if (!changed && retry && (Sint32)(now - retry) < 0) return 0;
	retry = now + 1000;
	return 1;
}

static unsigned read_pad(int menu)
{
	static struct gamepad pad;
	static int fd = -1;
	if (fd < 0) {
		if (!pad_scan_due(SDL_GetTicks())) return 0;
		fd = open_pad(&pad);
		if (fd < 0) return 0;
	}

	/* Bound work per frame and latch taps shorter than one game frame. */
	unsigned pressed = 0;
	for (int batch = 0; batch < 4; batch++) {
		struct input_event events[32];
		ssize_t n = read(fd, events, sizeof(events));
		if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
		if (n <= 0) {
			if (menu) pad_menu_changes(pad_held(&pad), 0);
			close(fd);
			fd = -1;
			return 0;
		}
		for (int i = 0; i < n / (int)sizeof(events[0]); i++) {
			unsigned before = pad_held(&pad);
			pad_event(&pad, &events[i]);
			unsigned held = pad_held(&pad);
			pressed |= held & ~before;
			if (menu) pad_menu_changes(held ^ before, held);
		}
		if (n < (ssize_t)sizeof(events)) break;
	}
	return pad_held(&pad) | pressed;
}

void t113_pad_menu(void)
{
	read_pad(1);
}
