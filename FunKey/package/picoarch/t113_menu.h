/* Included by main.c. Startup owns the overlay and stops the emulator
 * while drawing. Queue commands to the main loop, never into retro_run. */
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>

#ifndef T113_MENU_DIR
#define T113_MENU_DIR "/run"
#endif
#ifndef T113_STARTUP
#define T113_STARTUP "/usr/bin/t113boy-startup"
#endif

static int menu_fd = -1;
static pid_t menu_child;
static char menu_socket[108], menu_slots[108];
static unsigned char menu_command[2];
static bool menu_polled;
static unsigned menu_drain;

static void t113_menu_slots(void)
{
	if (menu_fd < 0) return;
	if (!state_allowed()) {
		unlink(menu_slots);
		return;
	}
	char flags[9], temp[sizeof(menu_slots) + 5];
	for (int i = 0; i < 9; ++i)
		flags[i] = state_exists(i) ? '1' : '0';
	snprintf(temp, sizeof(temp), "%s.tmp", menu_slots);
	unlink(temp);
	int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd >= 0) {
		bool ok = write(fd, flags, sizeof(flags)) == sizeof(flags);
		if (!close(fd) && ok && !rename(temp, menu_slots)) return;
		unlink(temp);
	}
	unlink(menu_slots);
}

static void t113_menu_close(void)
{
	if (menu_fd < 0) return;
	unlink(menu_socket);
	unlink(menu_slots);
	close(menu_fd);
	menu_fd = -1;
}

static void t113_menu_init(void)
{
	struct sockaddr_un addr = {.sun_family = AF_UNIX};
	snprintf(menu_socket, sizeof(menu_socket), T113_MENU_DIR "/t113-pico-%ld.sock", (long)getpid());
	snprintf(menu_slots, sizeof(menu_slots), T113_MENU_DIR "/t113-pico-%ld.slots", (long)getpid());
	strcpy(addr.sun_path, menu_socket);
	unlink(menu_socket);
	unlink(menu_slots);
	menu_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (menu_fd >= 0) {
		mode_t mask = umask(0177);
		int ret = bind(menu_fd, (struct sockaddr *)&addr, sizeof(addr));
		umask(mask);
		if (!ret) {
			t113_menu_slots();
			return;
		}
		t113_menu_close();
	}
	PA_WARN("T113Boy: game commands unavailable\n");
}

static void t113_menu_open(void)
{
	if (menu_child > 0 || menu_drain || should_quit) return;
	toggle_fast_forward(1);
	sram_write();
	rtc_write();
	menu_child = fork();
	if (!menu_child) {
		execl(T113_STARTUP, "t113boy-startup", "--game-menu", (char *)NULL);
		_exit(127);
	}
	if (menu_child < 0)
		plat_video_set_msg("Could not open game menu", 3, 1500);
}

/* A packet is sent before SIGCONT. On the first input poll after resuming
 * suppress both SDL and evdev input consumed by the UI. Keep processing
 * events normally so SDL_QUIT and individual releases are never lost. */
static void t113_menu_receive(void)
{
	if (menu_polled || menu_fd < 0) return;
	menu_polled = true;
	unsigned char packet[3];
	if (recv(menu_fd, packet, sizeof(packet), 0) != 2) return;
	switch (packet[0]) {
	case 'S': case 'O': case 'L':
		if (packet[1] > 8) return;
		break;
	case 'C': case 'R':
		if (packet[1] != 0) return;
		break;
	default:
		return;
	}
	memcpy(menu_command, packet, sizeof(menu_command));
	menu_drain = 4;
}

void t113_menu_filter(int *actions)
{
	static int held[IN_BINDTYPE_COUNT];
	t113_menu_receive();
	for (int i = 0; i < IN_BINDTYPE_COUNT; ++i) {
		if (menu_drain || menu_child > 0)
			held[i] = actions[i];
		else
			held[i] &= actions[i];
		actions[i] &= ~held[i];
	}
	if (menu_drain) --menu_drain;
}

static void t113_menu_step(void)
{
	/* Workbench may wait for our normal SIGTERM exit. Never block on it. */
	if (menu_child > 0) {
		int status;
		pid_t done = waitpid(menu_child, &status, WNOHANG);
		if (done > 0 || (done < 0 && errno == ECHILD)) {
			menu_child = 0;
			if (done > 0 && (!WIFEXITED(status) || WEXITSTATUS(status)))
				plat_video_set_msg("Game menu unavailable", 3, 1500);
		}
	}
	/* Some cores skip input polls on repeated frames. */
	t113_menu_receive();
	menu_polled = false;
	unsigned char op = menu_command[0], slot = menu_command[1];
	if (!op || should_quit) return;
	menu_command[0] = 0;
	eaction = EACTION_NONE;
	if (op == 'C') return;
	toggle_fast_forward(1);
	if (op == 'R') {
		current_core.retro_reset();
		need_full_clear = 1;
		return;
	}
	/* Never overwrite a slot that was reported empty or replace a
	 * missing checkpoint after an overwrite confirmation. */
	bool save = op == 'S' || op == 'O';
	bool ok = state_allowed() && state_exists(slot) == (op != 'S');
	if (ok) {
		int previous = state_slot;
		state_slot = slot;
		ok = (save ? state_write() : state_read()) == 0;
		if (!ok) state_slot = previous;
	}
	if (ok && !save) need_full_clear = 1;
	t113_menu_slots();
	plat_video_set_msg(save ? (ok ? "State saved" : "Save failed") :
	                         (ok ? "State loaded" : "Load failed"), 3, 1200);
}
