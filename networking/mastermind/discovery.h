#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <stdint.h>
#include <netinet/in.h>
#include "protocol.h"

typedef struct {
    char name[MAX_PLAYER_NAME + 1];
    struct sockaddr_in address;
    uint16_t port;
} PeerInfo;
//the discovery socket
int discovery_init(void);
//to send a discovery announcement
int discovery_send_beacon(
    const char *player_name,
    uint16_t listen_port
);
//for receiving and validating peer announcement
int discovery_receive_peer(PeerInfo *peer);
//to close the socket
void discovery_close(void);

#endif