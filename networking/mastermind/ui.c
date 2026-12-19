
#include "ui.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

int
ui_read_line(const char *prompt, char *buffer, size_t size)
{
    if (buffer == NULL || size == 0)
        return 0;

    if (prompt != NULL) {
        printf("%s", prompt);
        fflush(stdout);
    }

    if (fgets(buffer, (int)size, stdin) == NULL)
        return 0;

    size_t len = strlen(buffer);

    if (len > 0 && buffer[len - 1] == '\n') {
        buffer[--len] = '\0';
    } else {
        int ch;
        while ((ch = getchar()) != '\n' && ch != EOF)
            ;
    }

    if (len > 0 && buffer[len - 1] == '\r')
        buffer[len - 1] = '\0';

    return 1;
}

int
ui_read_code(const char *prompt, Code *code)
{
    char input[128];

    if (code == NULL)
        return 0;

    for (;;) {
        if (!ui_read_line(prompt, input, sizeof(input)))
            return 0;

        if (!game_valid_code(input)) {
            printf("Invalid code. Enter exactly 5 digits (0-9).\n");
            continue;
        }

        memcpy(code->digits, input, CODE_LENGTH);
        code->digits[CODE_LENGTH] = '\0';
        return 1;
    }
}

void
ui_print_players(const OnlinePlayer *players,
                 size_t count,
                 const char *own_name,
                 uint16_t listen_port)
{
    (void)own_name;

    printf("\nPlayers Online:\n");
    printf("%-8s %-32s %-15s %-7s %s\n",
           "ID", "Name", "IP Addr", "Port", "Last Seen");

    for (size_t i = 0; i < count; i++) {
        char ip[INET_ADDRSTRLEN] = "?";

        inet_ntop(AF_INET,
                  &players[i].peer.address.sin_addr,
                  ip, sizeof(ip));

        time_t age = time(NULL) - players[i].last_seen;
        if (age < 0)
            age = 0;

        printf("%-8zu %-32s %-15s %-7u %ld s. ago\n",
               i + 1,
               players[i].peer.name,
               ip,
               (unsigned int)players[i].peer.port,
               (long)age);
    }

    printf("____________________________________________________\n");
    printf("Your listening port: %u\n", (unsigned int)listen_port);
    printf("> ");
    fflush(stdout);
}

static void
print_feedback(const Feedback *feedback)
{
    int exact = feedback->exact;
    int misplaced = feedback->misplaced;
    int absent = feedback->absent;

    for (int i = 0; i < exact; i++)
        printf("\033[32mx\033[0m");

    for (int i = 0; i < misplaced; i++)
        printf("\033[33mo\033[0m");

    for (int i = 0; i < absent; i++)
        printf("\033[31m-\033[0m");
}

void
ui_print_board(const GameState *game,
               int show_secret,
               const char *secret,
               int reveal_secret)
{
    if (game == NULL)
        return;

    printf("\n");
    printf("Mastermind\n");
    printf("========================\n");

    for (int i = 0; i < MAX_ATTEMPTS; i++) {
        if (i < game->attempts_used) {
            printf("%s  ", game->guesses[i].digits);
            print_feedback(&game->feedback[i]);
            printf("\n");
        } else {
            printf("*****  *****\n");
        }
    }

    printf("-----\n");

    if ((show_secret || reveal_secret) &&
        secret != NULL &&
        game_valid_code(secret)) {
        printf("%s\n", secret);
    } else {
        printf("*****\n");
    }

    printf("Attempts: %d/%d\n",
           game->attempts_used, MAX_ATTEMPTS);

    if (game->won)
        printf("Codebreaker wins!\n");

    printf("\n");
}

void
ui_wait_enter(const char *prompt)
{
    char input[8];
    ui_read_line(prompt != NULL ? prompt : "Press Enter to continue.",
                 input, sizeof(input));
}

void
ui_print_disconnected(const char *player_name)
{
    printf("\n%s disconnected. Press enter to go home.\n",
           player_name != NULL ? player_name : "Player");
    fflush(stdout);
}
