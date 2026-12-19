
#ifndef UI_H
#define UI_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "game.h"
#include "discovery.h"

#define UI_MAX_PLAYERS 64

typedef struct {
    PeerInfo peer;
    time_t last_seen;
} OnlinePlayer;

/* Read a line of input. Returns 1 on success, 0 on EOF. */
int ui_read_line(const char *prompt, char *buffer, size_t size);

/* Prompt until a valid five-digit code is entered. */
int ui_read_code(const char *prompt, Code *code);

/* Display the discovery homepage and available players. */
void ui_print_players(
    const OnlinePlayer *players,
    size_t count,
    const char *own_name,
    uint16_t listen_port
);

/* Render the complete 12-attempt board. */
void ui_print_board(
    const GameState *game,
    int show_secret,
    const char *secret,
    int reveal_secret
);

/* Wait for Enter before continuing. */
void ui_wait_enter(const char *prompt);

/* Display the connection failure message. */
void ui_print_disconnected(const char *player_name);

#endif
