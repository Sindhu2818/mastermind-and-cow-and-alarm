#ifndef NETWORK_H
#define NETWORK_H

#include <stddef.h>
#include <stdint.h>
#include "discovery.h"
#include "protocol.h"

typedef struct {
    int fd;//connected socket
    int listen_fd;//listening socket
} Network;

int network_listen(Network *net, uint16_t port);

int network_accept(Network *net);

int network_connect(Network *net, const PeerInfo *peer);

int network_send_message(
    Network *net,
    MessageType type,
    const char *payload
);

int network_receive_message(
    Network *net,
    MessageType *type,
    char *payload,
    size_t payload_size
);

void network_close(Network *net);

#endif