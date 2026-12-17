/* Included once by in_sdl.c. Use Linux button codes for the Bluetooth
 * controller, independent of SDL 1.2 joystick enumeration and reconnects. */
#include <errno.h>
#include <fcntl.h>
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

static unsigned read_pad(int menu)
{
	static struct gamepad pad;
	static int fd = -1;
	static Uint32 retry;
	if (fd < 0) {
		Uint32 now = SDL_GetTicks();
		if (retry && (Sint32)(now - retry) < 0) return 0;
		fd = open_pad(&pad);
		retry = now + 1000;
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
