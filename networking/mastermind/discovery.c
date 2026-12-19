#include "discovery.h"

#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static int discovery_fd = -1;
//initialises udp socket for network discovery and assigning all the values
int
discovery_init(void)
{
    struct sockaddr_in addr;
    int opt = 1;

    discovery_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (discovery_fd < 0)
        return -1;
    //setsockopt allows us to configure options on a socket
    if (setsockopt(discovery_fd, SOL_SOCKET, SO_BROADCAST,
                   &opt, sizeof(opt)) < 0)
        goto fail;
        //broadcast allows to send packets to a broadcast address 
    if (setsockopt(discovery_fd, SOL_SOCKET, SO_REUSEADDR,
                   &opt, sizeof(opt)) < 0)
        goto fail;
        //reuseaddr allows to reuse the local ip and port 
    struct timeval timeout = {
        .tv_sec = 0,
        .tv_usec = 200000
    };

    if (setsockopt(discovery_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)) < 0)
        goto fail;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;//specifies ipv4 adress
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(DISCOVERY_PORT);

    if (bind(discovery_fd, (struct sockaddr *)&addr,
             sizeof(addr)) < 0)
        goto fail;
        //bind assigns local ip address and port to a socket
    return 0;

fail://this happens after fail
    close(discovery_fd);
    discovery_fd = -1;
    return -1;
}

//helps broadcast a message to announce a players presence on local network
int
discovery_send_beacon(const char *player_name, uint16_t listen_port)
{
    if (discovery_fd < 0 || player_name == NULL ||
        listen_port == 0)
        return -1;

    size_t name_len = strlen(player_name);

    if (name_len == 0 || name_len > MAX_PLAYER_NAME)
        return -1;

    unsigned char packet[DISCOVERY_MAGIC_LENGTH + 1 +
                         MAX_PLAYER_NAME + 2];

    size_t pos = 0;

    memcpy(packet + pos, DISCOVERY_MAGIC,
           DISCOVERY_MAGIC_LENGTH);
    pos += DISCOVERY_MAGIC_LENGTH;

    packet[pos++] = (unsigned char)name_len;

    memcpy(packet + pos, player_name, name_len);
    pos += name_len;

    uint16_t port_net = htons(listen_port);//converts 16 bit to network style byte order
    memcpy(packet + pos, &port_net, sizeof(port_net));
    pos += sizeof(port_net);

    struct sockaddr_in broadcast_addr;
    memset(&broadcast_addr, 0, sizeof(broadcast_addr));

    broadcast_addr.sin_family = AF_INET;
    broadcast_addr.sin_port = htons(DISCOVERY_PORT);
    broadcast_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    ssize_t sent = sendto(
        discovery_fd, packet, pos, 0,
        (struct sockaddr *)&broadcast_addr,
        sizeof(broadcast_addr)
    );

    return sent == (ssize_t)pos ? 0 : -1;
}

//listens to other players udp broadcast messages and takes details
int
discovery_receive_peer(PeerInfo *peer)
{
    if (discovery_fd < 0 || peer == NULL)
        return -1;

    time_t start = time(NULL);
    unsigned char packet[
        DISCOVERY_MAGIC_LENGTH + 1 + MAX_PLAYER_NAME + 2
    ];

    while (time(NULL) - start < DISCOVERY_INTERVAL_SECONDS) {
        struct sockaddr_in source;
        socklen_t source_len = sizeof(source);

        ssize_t received = recvfrom(
            discovery_fd, packet, sizeof(packet), 0,
            (struct sockaddr *)&source, &source_len
        );

        if (received < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK ||
                errno == EINTR)
                continue;

            return -1;
        }

        size_t min_len = DISCOVERY_MAGIC_LENGTH + 1 + 1 + 2;

        if ((size_t)received < min_len)
            continue;

        if (memcmp(packet, DISCOVERY_MAGIC,
                   DISCOVERY_MAGIC_LENGTH) != 0)
            continue;

        size_t name_len = packet[DISCOVERY_MAGIC_LENGTH];

        size_t expected_len =
            DISCOVERY_MAGIC_LENGTH + 1 + name_len + 2;

        if (name_len == 0 || name_len > MAX_PLAYER_NAME ||
            (size_t)received != expected_len)
            continue;

        uint16_t port_net;

        memcpy(&port_net,
               packet + DISCOVERY_MAGIC_LENGTH + 1 + name_len,
               sizeof(port_net));

        uint16_t port = ntohs(port_net);

        if (port == 0)
            continue;

        memset(peer, 0, sizeof(*peer));

        memcpy(peer->name,
               packet + DISCOVERY_MAGIC_LENGTH + 1,
               name_len);

        peer->name[name_len] = '\0';
        peer->address = source;
        peer->port = port;

        /* Preserve the source IP but use the advertised game port. */
        peer->address.sin_port = htons(port);

        return 1;
    }

    return 0;
}
//to close
void
discovery_close(void)
{
    if (discovery_fd >= 0) {
        close(discovery_fd);
        discovery_fd = -1;
    }
}
