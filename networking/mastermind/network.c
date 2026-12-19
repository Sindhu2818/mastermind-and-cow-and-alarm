
#include "network.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_MESSAGE_PAYLOAD 4096

/* Send all bytes, handling partial writes and interruptions. */
static int
send_all(int fd, const void *buffer, size_t length)
{
    const unsigned char *data = buffer;
    size_t sent = 0;

    while (sent < length) {
        ssize_t n = send(fd, data + sent, length - sent,
                         MSG_NOSIGNAL);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }

        if (n == 0)
            return -1;

        sent += (size_t)n;
    }

    return 0;
}

/*
 Receive exactly the requested number of bytes.
 */
static int
recv_all(int fd, void *buffer, size_t length)
{
    unsigned char *data = buffer;
    size_t received = 0;

    while (received < length) {
        ssize_t n = recv(fd, data + received,
                         length - received, 0);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }

        if (n == 0) {
            if (received == 0)
                return 0;
            return -1;
        }

        received += (size_t)n;
    }

    return 1;
}

/*
 Create a TCP listening socket on the specified port.
 */
int
network_listen(Network *net, uint16_t port)
{
    if (net == NULL || port == 0)
        return -1;

    net->fd = -1;
    net->listen_fd = -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    int opt = 1;

    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR,
                   &opt, sizeof(opt)) < 0) {
        close(fd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));

    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }

    if (listen(fd, 5) < 0) {
        close(fd);
        return -1;
    }

    net->listen_fd = fd;
    return 0;
}

/*
Wait for an incoming TCP connection.
The listening socket remains open until network_close().
 */
int
network_accept(Network *net)
{
    if (net == NULL || net->listen_fd < 0)
        return -1;

    for (;;) {
        int fd = accept(net->listen_fd, NULL, NULL);

        if (fd >= 0) {
            if (net->fd >= 0)
                close(net->fd);

            net->fd = fd;
            return 0;
        }

        if (errno == EINTR)
            continue;

        return -1;
    }
}

/*
 Connect to a discovered peer using its source IP
 and advertised TCP listening port.
 */
int
network_connect(Network *net, const PeerInfo *peer)
{
    if (net == NULL || peer == NULL || peer->port == 0)
        return -1;

    net->fd = -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    struct sockaddr_in addr = peer->address;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(peer->port);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }

    net->fd = fd;
    return 0;
}

/*
Send one framed message over the persistent TCP connection.
payload is a C string.
 */
int
network_send_message(Network *net, MessageType type,
                     const char *payload)
{
    if (net == NULL || net->fd < 0)
        return -1;

    if ((int)type < MSG_HELLO || (int)type > MSG_DISCONNECT)
        return -1;

    if (payload == NULL)
        payload = "";

    size_t length = strlen(payload);

    if (length > MAX_MESSAGE_PAYLOAD)
        return -1;

    unsigned char header[5];
    header[0] = (unsigned char)type;

    uint32_t length_net = htonl((uint32_t)length);
    memcpy(header + 1, &length_net, sizeof(length_net));

    if (send_all(net->fd, header, sizeof(header)) < 0)
        return -1;

    if (length > 0 &&
        send_all(net->fd, payload, length) < 0)
        return -1;

    return 0;
}

/*
Receive one framed message.
 */
int
network_receive_message(Network *net, MessageType *type,
                        char *payload, size_t payload_size)
{
    if (net == NULL || net->fd < 0 ||
        type == NULL || payload == NULL || payload_size == 0)
        return -1;

    unsigned char header[5];

    int rc = recv_all(net->fd, header, sizeof(header));

    if (rc <= 0)
        return rc;

    unsigned char received_type = header[0];

    if (received_type < MSG_HELLO ||
        received_type > MSG_DISCONNECT)
        return -1;

    uint32_t length_net;
    memcpy(&length_net, header + 1, sizeof(length_net));

    uint32_t length = ntohl(length_net);

    if (length > MAX_MESSAGE_PAYLOAD)
        return -1;

    /*
    Read the complete payload even when the caller's buffer
    is too small, so the next message remains correctly framed.
     */
    unsigned char data[MAX_MESSAGE_PAYLOAD];

    if (length > 0) {
        rc = recv_all(net->fd, data, (size_t)length);

        if (rc <= 0)
            return -1;
    }

    if ((size_t)length >= payload_size) {
        payload[0] = '\0';
        return -1;
    }

    if (length > 0)
        memcpy(payload, data, (size_t)length);

    payload[length] = '\0';
    *type = (MessageType)received_type;

    return 1;
}

/*
Close the connected socket and listening socket.
 */
void
network_close(Network *net)
{
    if (net == NULL)
        return;

    if (net->fd >= 0) {
        close(net->fd);
        net->fd = -1;
    }

    if (net->listen_fd >= 0) {
        close(net->listen_fd);
        net->listen_fd = -1;
    }
}
