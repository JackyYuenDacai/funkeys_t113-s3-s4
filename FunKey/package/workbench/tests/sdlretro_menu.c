/* Test the adapter without starting SDL, an emulator, or an overlay. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

enum { SDL_KEYDOWN=2, SDL_KEYUP=3, SDL_JOYBUTTONDOWN=10,
       SDL_JOYBUTTONUP=11, SDL_QUIT=12, SDLK_q='q' };
typedef struct {
    int type;
    struct { struct { int sym; } keysym; } key;
} SDL_Event;

static SDL_Event events[96];
static unsigned first, count, requests;
static void push(int type, int key)
{
    assert(count < sizeof events / sizeof events[0]);
    events[count++] = (SDL_Event){.type=type, .key.keysym.sym=key};
}
static int next_poll(SDL_Event *event)
{
    if (first == count) return 0;
    if (event) *event = events[first++];
    return 1;
}
static void reap_menu(void) {}
static void request_menu(void) { ++requests; }

#define SDLRETRO_MENU_TEST
#include "../src/sdlretro_menu.c"

static void expect(int type, int key)
{
    SDL_Event event;
    assert(poll_game(&event) == 1 && event.type == type && event.key.keysym.sym == key);
}

int main(void)
{
    assert(selected("/usr/games/sdlretro", "1"));
    assert(!selected("/usr/games/sdlretro", NULL));
    assert(!selected("/usr/games/sdlretro", "0"));
    assert(!selected("/usr/games/picoarch", "1"));
    assert(!selected("/usr/games/sdlretro (deleted)", "1"));
    SDL_Event event;
    push(SDL_KEYDOWN, 'a');
    push(SDL_JOYBUTTONDOWN, 10);
    push(SDL_KEYDOWN, SDLK_q);
    push(SDL_KEYDOWN, SDLK_q);
    push(SDL_KEYUP, 'a');
    push(SDL_QUIT, 0);
    assert(poll_game(NULL) == 1 && !first && !requests);
    expect(SDL_KEYDOWN, 'a');
    expect(SDL_JOYBUTTONDOWN, 10);
    expect(SDL_KEYUP, 'a');
    expect(SDL_QUIT, 0);
    assert(!poll_game(&event) && requests == 1);

    /* The bridge may have stopped the game while the Menu key was held. */
    resumed = 1;
    push(SDL_KEYUP, SDLK_q);
    push(SDL_KEYDOWN, SDLK_q);
    push(SDL_KEYUP, SDLK_q);
    push(SDL_KEYDOWN, 'b');
    push(SDL_JOYBUTTONDOWN, 1);
    push(SDL_KEYUP, 'b');
    push(SDL_JOYBUTTONUP, 1);
    push(SDL_QUIT, 0);
    expect(SDL_KEYUP, 'b');
    expect(SDL_JOYBUTTONUP, 1);
    expect(SDL_QUIT, 0);
    assert(!poll_game(&event) && requests == 1);

    push(SDL_KEYDOWN, 's');
    for (int i = 0; i < 65; i++) push(SDL_KEYDOWN, SDLK_q);
    push(SDL_KEYUP, SDLK_q);
    push(SDL_QUIT, 0);
    expect(SDL_KEYDOWN, 's');
    assert(!poll_game(&event) && requests == 2 && first < count);
    expect(SDL_QUIT, 0);
    assert(!poll_game(&event) && requests == 2);
    puts("SDLRetro menu selection, repeats, resume and SDL_QUIT passed");
    return 0;
}
