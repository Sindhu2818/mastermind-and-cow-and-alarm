
#include "discovery.h"
#include "game.h"
#include "network.h"
#include "protocol.h"
#include "ui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_PEERS UI_MAX_PLAYERS
#define LISTEN_PORT GAME_PORT

static OnlinePlayer players[MAX_PEERS];
static size_t player_count = 0;

/* Close only the game connection, keeping the listener alive. */
static void
close_game_connection(Network *net)
{
    if (net != NULL && net->fd >= 0) {
        close(net->fd);
        net->fd = -1;
    }
}

static int
valid_player_name(const char *name)
{
    if (name == NULL)
        return 0;

    size_t len = strlen(name);

    if (len == 0 || len > MAX_PLAYER_NAME)
        return 0;

    for (size_t i = 0; i < len; i++) {
        if (name[i] < 32 || name[i] == 127)
            return 0;
    }

    return 1;
}

static int
read_player_name(char *name, size_t size)
{
    for (;;) {
        if (!ui_read_line("Enter your player name: ", name, size))
            return 0;

        if (valid_player_name(name))
            return 1;

        printf("Name must contain 1-%d printable characters.\n",
               MAX_PLAYER_NAME);
    }
}

static void
remove_stale_players(void)
{
    time_t now = time(NULL);
    size_t write_index = 0;

    for (size_t i = 0; i < player_count; i++) {
        if (now - players[i].last_seen > 5)
            continue;

        if (write_index != i)
            players[write_index] = players[i];

        write_index++;
    }

    player_count = write_index;
}

static void
update_player(const PeerInfo *peer, const char *own_name)
{
    if (peer == NULL)
        return;

    /* Do not list this instance as another player. */
    if (strcmp(peer->name, own_name) == 0)
        return;

    for (size_t i = 0; i < player_count; i++) {
        if (players[i].peer.address.sin_addr.s_addr ==
                peer->address.sin_addr.s_addr &&
            players[i].peer.port == peer->port) {
            players[i].peer = *peer;
            players[i].last_seen = time(NULL);
            return;
        }
    }

    if (player_count >= MAX_PEERS)
        return;

    players[player_count].peer = *peer;
    players[player_count].last_seen = time(NULL);
    player_count++;
}

static void
make_feedback_string(const Feedback *feedback, char output[6])
{
    int pos = 0;

    for (int i = 0; i < feedback->exact; i++)
        output[pos++] = 'x';

    for (int i = 0; i < feedback->misplaced; i++)
        output[pos++] = 'o';

    for (int i = 0; i < feedback->absent; i++)
        output[pos++] = '-';

    output[pos] = '\0';
}

static int
parse_feedback(const char *input, Feedback *feedback)
{
    if (input == NULL || feedback == NULL ||
        strlen(input) != CODE_LENGTH)
        return 0;

    feedback->exact = 0;
    feedback->misplaced = 0;
    feedback->absent = 0;

    for (int i = 0; i < CODE_LENGTH; i++) {
        switch (input[i]) {
        case 'x':
            feedback->exact++;
            break;

        case 'o':
            feedback->misplaced++;
            break;

        case '-':
            feedback->absent++;
            break;

        default:
            return 0;
        }
    }

    return feedback->exact +
           feedback->misplaced +
           feedback->absent == CODE_LENGTH;
}

static int
receive_message_or_disconnect(Network *net,
                              MessageType *type,
                              char *payload,
                              size_t payload_size,
                              const char *peer_name)
{
    int result = network_receive_message(
        net, type, payload, payload_size
    );

    if (result <= 0) {
        ui_print_disconnected(peer_name);
        ui_wait_enter(NULL);
        return 0;
    }

    if (*type == MSG_DISCONNECT || *type == MSG_QUIT) {
        ui_print_disconnected(peer_name);
        ui_wait_enter(NULL);
        return 0;
    }

    return 1;
}

/*
 * Role: mastermind.
 *
 * The player who initiated the challenge sets the secret
 * and evaluates guesses from the accepting player.
 */
static void
play_mastermind(Network *net, const char *peer_name)
{
    Code secret;
    GameState game;

    if (!ui_read_code("Enter the master sequence: ", &secret)) {
        network_send_message(net, MSG_QUIT, "");
        return;
    }

    game_init(&game);

    printf("\nWaiting for guesses from %s...\n", peer_name);

    ui_print_board(&game, 1, secret.digits, 0);

    while (!game_is_over(&game)) {
        MessageType type;
        char payload[4097];

        if (!receive_message_or_disconnect(
                net, &type, payload, sizeof(payload), peer_name))
            return;

        if (type != MSG_GUESS || !game_valid_code(payload)) {
            network_send_message(net, MSG_ACK, "INVALID_GUESS");
            continue;
        }

        Code guess;
        memcpy(guess.digits, payload, CODE_LENGTH + 1);

        if (game_submit_guess(&game, &secret, &guess) < 0)
            continue;

        Feedback feedback =
            game.feedback[game.attempts_used - 1];

        char feedback_text[6];
        make_feedback_string(&feedback, feedback_text);

        ui_print_board(&game, 1, secret.digits, 0);

        ui_wait_enter("Press Enter to send feedback.");

        if (network_send_message(
                net, MSG_FEEDBACK, feedback_text) < 0) {
            ui_print_disconnected(peer_name);
            ui_wait_enter(NULL);
            return;
        }

        if (game_is_over(&game)) {
            MessageType ending_type =
                game.won ? MSG_WIN : MSG_LOSE;

            if (network_send_message(
                    net, ending_type, secret.digits) < 0) {
                ui_print_disconnected(peer_name);
                ui_wait_enter(NULL);
                return;
            }

            if (game.won)
                printf("The codebreaker guessed correctly!\n");
            else
                printf("The codebreaker ran out of attempts.\n");

            ui_print_board(&game, 1, secret.digits, 1);
            ui_wait_enter("Press Enter to return home.");
            return;
        }
    }
}

/*
 * Role: codebreaker.
 *
 * The player who accepts the challenge guesses the
 * secret. The secret is only revealed at the end.
 */
static void
play_codebreaker(Network *net, const char *peer_name)
{
    GameState game;
    game_init(&game);

    char revealed_secret[CODE_LENGTH + 1] = "";

    printf("\nYou are the codebreaker. Guess the master sequence!\n");
    ui_print_board(&game, 0, NULL, 0);

    while (!game_is_over(&game)) {
        Code guess;

        if (!ui_read_code("Enter your guess: ", &guess)) {
            network_send_message(net, MSG_QUIT, "");
            return;
        }

        if (network_send_message(
                net, MSG_GUESS, guess.digits) < 0) {
            ui_print_disconnected(peer_name);
            ui_wait_enter(NULL);
            return;
        }

        MessageType type;
        char payload[4097];

        if (!receive_message_or_disconnect(
                net, &type, payload, sizeof(payload), peer_name))
            return;

        if (type != MSG_FEEDBACK) {
            ui_print_disconnected(peer_name);
            ui_wait_enter(NULL);
            return;
        }

        Feedback feedback;

        if (!parse_feedback(payload, &feedback)) {
            printf("Invalid feedback received from opponent.\n");
            ui_wait_enter("Press Enter to go home.");
            return;
        }

        int index = game.attempts_used;

        game.guesses[index] = guess;
        game.feedback[index] = feedback;
        game.attempts_used++;

        if (feedback.exact == CODE_LENGTH)
            game.won = 1;

        ui_print_board(&game, 0, NULL, 0);

        if (game.won || game.attempts_used >= MAX_ATTEMPTS) {
            /*
             * The mastermind sends the secret only after
             * sending the final feedback.
             */
            if (!receive_message_or_disconnect(
                    net, &type, payload,
                    sizeof(payload), peer_name))
                return;

            if ((type != MSG_WIN && type != MSG_LOSE) ||
                !game_valid_code(payload)) {
                ui_print_disconnected(peer_name);
                ui_wait_enter(NULL);
                return;
            }

            memcpy(revealed_secret, payload, CODE_LENGTH + 1);

            ui_print_board(&game, 0, revealed_secret, 1);

            if (type == MSG_WIN)
                printf("Congratulations! You cracked the code!\n");
            else
                printf("Out of attempts. Better luck next time!\n");

            ui_wait_enter("Press Enter to return home.");
            return;
        }
    }
}

/* Process a challenge initiated by this player. */
static void
challenge_player(Network *net,
                 const PeerInfo *peer,
                 const char *own_name)
{
    if (network_connect(net, peer) < 0) {
        printf("Could not connect to %s.\n", peer->name);
        return;
    }

    if (network_send_message(net, MSG_HELLO, own_name) < 0) {
        ui_print_disconnected(peer->name);
        ui_wait_enter(NULL);
        close_game_connection(net);
        return;
    }

    MessageType type;
    char payload[4097];

    if (!receive_message_or_disconnect(
            net, &type, payload, sizeof(payload), peer->name)) {
        close_game_connection(net);
        return;
    }

    if (type == MSG_REJECT) {
        printf("%s rejected your challenge.\n", peer->name);
        close_game_connection(net);
        return;
    }

    if (type != MSG_READY) {
        printf("Unexpected response from %s.\n", peer->name);
        close_game_connection(net);
        return;
    }

    printf("%s accepted your challenge!\n", peer->name);

    /* The challenger becomes the mastermind. */
    play_mastermind(net, peer->name);

    close_game_connection(net);
}

/* Process a challenge received from another player. */
static void
handle_incoming_challenge(Network *net)
{
    if (network_accept(net) < 0)
        return;

    MessageType type;
    char payload[4097];

    int result = network_receive_message(
        net, &type, payload, sizeof(payload)
    );

    if (result <= 0 || type != MSG_HELLO ||
        !valid_player_name(payload)) {
        close_game_connection(net);
        return;
    }

    char peer_name[MAX_PLAYER_NAME + 1];

    size_t name_len = strlen(payload);

    if (name_len > MAX_PLAYER_NAME) {
        printf("Invalid player name received.\n");
        network_send_message(net, MSG_REJECT, "Invalid player name");
        close_game_connection(net);
        return;
    }

    memcpy(peer_name, payload, name_len);
    peer_name[name_len] = '\0';

    printf("\n%s has challenged you!\n", peer_name);

    char answer[32];

    for (;;) {
        if (!ui_read_line("Accept challenge? (yes/no): ",
                          answer, sizeof(answer))) {
            close_game_connection(net);
            return;
        }

        if (strcmp(answer, "yes") == 0)
            break;

        if (strcmp(answer, "no") == 0) {
            network_send_message(net, MSG_REJECT, "Rejected");
            close_game_connection(net);
            printf("Challenge rejected.\n");
            return;
        }

        printf("Please enter yes or no.\n");
    }

    if (network_send_message(net, MSG_READY, "Accepted") < 0) {
        close_game_connection(net);
        return;
    }

    /* The player who accepts becomes the codebreaker. */
    play_codebreaker(net, peer_name);

    close_game_connection(net);
}

static void
process_command(Network *net,
                const char *command,
                const char *own_name)
{
    if (strcmp(command, "quit") == 0 ||
        strcmp(command, "exit") == 0) {
        exit(0);
    }

    if (strcmp(command, "help") == 0) {
        printf("Commands:\n");
        printf("  challenge <ID>  Challenge an online player\n");
        printf("  help            Show commands\n");
        printf("  quit            Exit the game\n");
        return;
    }

    int id;
    char extra;

    if (sscanf(command, "challenge %d %c", &id, &extra) == 1) {
        if (id < 1 || (size_t)id > player_count) {
            printf("Invalid player ID.\n");
            return;
        }

        OnlinePlayer selected = players[id - 1];

        if (time(NULL) - selected.last_seen > 5) {
            printf("That player is no longer online.\n");
            return;
        }

        challenge_player(net, &selected.peer, own_name);
        return;
    }

    printf("Unknown command. Type 'help' for commands.\n");
}

int
main(void)
{
    char own_name[MAX_PLAYER_NAME + 1];

    if (!read_player_name(own_name, sizeof(own_name))) {
        fprintf(stderr, "Could not read player name.\n");
        return 1;
    }

    Network net;
    net.fd = -1;
    net.listen_fd = -1;

    if (network_listen(&net, LISTEN_PORT) < 0) {
        perror("TCP listen");
        return 1;
    }

    if (discovery_init() < 0) {
        perror("UDP discovery");
        network_close(&net);
        return 1;
    }

    printf("\nWelcome, %s!\n", own_name);
    printf("Listening on TCP port %u.\n", LISTEN_PORT);
    printf("Discovering players on your LAN...\n");

    time_t last_beacon = 0;

    for (;;) {
        time_t now = time(NULL);

        if (now - last_beacon >= DISCOVERY_INTERVAL_SECONDS) {
            if (discovery_send_beacon(own_name, LISTEN_PORT) < 0)
                perror("Discovery beacon");

            last_beacon = now;
        }

        PeerInfo discovered;

        int received = discovery_receive_peer(&discovered);

        if (received > 0)
            update_player(&discovered, own_name);
        else if (received < 0)
            perror("Discovery receive");

        remove_stale_players();

        ui_print_players(players, player_count,
                         own_name, LISTEN_PORT);

        /*
         * The discovery receive call may wait for up to two
         * seconds. Then poll stdin and the TCP listener.
         */
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        FD_SET(net.listen_fd, &readfds);

        int maxfd = net.listen_fd > STDIN_FILENO
                    ? net.listen_fd : STDIN_FILENO;

        struct timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = 200000;

        int ready = select(maxfd + 1, &readfds,
                           NULL, NULL, &timeout);

        if (ready < 0) {
            if (errno == EINTR)
                continue;

            perror("select");
            break;
        }

        if (ready == 0)
            continue;

        if (FD_ISSET(net.listen_fd, &readfds)) {
            handle_incoming_challenge(&net);
        }

        if (FD_ISSET(STDIN_FILENO, &readfds)) {
            char command[128];

            if (!ui_read_line(NULL, command, sizeof(command)))
                break;

            process_command(&net, command, own_name);
        }
    }

    discovery_close();
    network_close(&net);

    return 0;
}
