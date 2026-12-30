/* Included once by in_sdl.c. Use Linux button codes for USB and Bluetooth
 * controllers, independent of SDL 1.2 joystick enumeration and reconnects. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <unistd.h>
#include "gamepad.h"

static const SDLKey pad_keys[PAD_COUNT] = {
	SDLK_u, SDLK_d, SDLK_l, SDLK_r, SDLK_b, SDLK_a, SDLK_x, SDLK_y,
	SDLK_m, SDLK_n, SDLK_v, SDLK_o, SDLK_s, SDLK_k, SDLK_q
};

/* The same DS4 may have a short Bluetooth name and a vendor-prefixed USB
 * name. Keep exact legacy names for compatible pads with non-Sony IDs. */
static int ds4_name(const char *name)
{
	return !strcasecmp(name, "Wireless Controller") ||
	       !strcasecmp(name, "T113Boy Wireless Controller") ||
	       !strcasecmp(name, "Pocket 74 DS4") ||
	       !strcasecmp(name, "Sony Computer Entertainment Wireless Controller") ||
	       !strcasecmp(name, "Sony Interactive Entertainment Wireless Controller") ||
	       !strcasecmp(name, "DualShock 4 Wireless Controller") ||
	       !strcasecmp(name, "DualShock 4");
}

static int ds4_id(unsigned vendor, unsigned product)
{
	return vendor == 0x054c && (product == 0x05c4 || product == 0x09cc || product == 0x0ba0);
}

/* The auxiliary nodes share the pad's VID/PID. Never open them on the
 * game thread: closing an unrelated evdev descriptor can stall a frame. */
static int pad_auxiliary(const char *name)
{
	return strstr(name, "Touchpad") || strstr(name, "Motion Sensors") ||
	       strstr(name, "Accelerometer") || strstr(name, "Gyroscope");
}

static int pad_attribute(int i, const char *attr, char *out, size_t size)
{
	char path[80];
	snprintf(path, sizeof(path), "/sys/class/input/event%d/device/%s", i, attr);
	FILE *info = fopen(path, "r");
	if (!info) return 0;
	int ok = fgets(out, size, info) != NULL;
	fclose(info);
	if (ok) out[strcspn(out, "\r\n")] = 0;
	return ok;
}

/* SDL 1.2 exposes only a name. Look up unfamiliar aliases by input ID
 * during SDL enumeration and use the same selection for evdev hotplug. */
enum { PAD_EVENT_LIMIT = 32 };
static int pad_candidate(int i, const char *wanted)
{
	char name[128], id[16];
	if (!pad_attribute(i, "name", name, sizeof(name))) return 0;
	/* When filtering SDL, exclude Sony's auxiliary joystick nodes too.
	 * When choosing the evdev pad, always skip those nodes. */
	if (wanted ? strcmp(name, wanted) != 0 : pad_auxiliary(name)) return 0;
	if (ds4_name(name)) return 1;
	unsigned vendor, product;
	return pad_attribute(i, "id/vendor", id, sizeof(id)) &&
	       sscanf(id, "%4x", &vendor) == 1 && vendor == 0x054c &&
	       pad_attribute(i, "id/product", id, sizeof(id)) &&
	       sscanf(id, "%4x", &product) == 1 && ds4_id(vendor, product);
}

static int wireless_pad(const char *name)
{
	if (!name || !*name) return 0;
	if (ds4_name(name)) return 1;
	for (int i = 0; i < PAD_EVENT_LIMIT; i++)
		if (pad_candidate(i, name)) return 1;
	return 0;
}

static int open_pad(struct gamepad *pad)
{
	for (int i = 0; i < PAD_EVENT_LIMIT; i++) {
		char path[48], name[128] = {0};
		if (!pad_candidate(i, NULL)) continue;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		/* Recheck the open descriptor in case the event number was reused.
		 * pad_probe also requires both face buttons on this exact node. */
		struct input_id id;
		if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0 &&
		    !pad_auxiliary(name) && (ds4_name(name) ||
		    (!ioctl(fd, EVIOCGID, &id) && ds4_id(id.vendor, id.product))) &&
		    pad_probe(fd, pad)) {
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
