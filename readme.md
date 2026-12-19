Mini Project 2
CS3.301 — Operating Systems and Networks, Monsoon 2026
This README describes features present within the submitted source tree. It deliberately omits build and execution instructions.
Networking
Tempest
Location: networking/tempest/tempest.c
Design
- Creates an HTTP/1.1 GET request to wttr.is over TCP on port 80.
- URL-encodes the city argument so spaces and reserved characters are represented safely.
- Uses getaddrinfo() to resolve the host and POSIX sockets for connection and data transfer.
- Uses a send loop to handle partial writes and receives the response until the server closes the connection.
- Finds the response body using the HTTP header/body separator (\r\n\r\n). The response body is printed in normal mode.
- Checks the HTTP status line for 200 OK as the primary success signal.
- --raw prints both the outgoing request and incoming response with > and < prefixes.
- Uses a monotonic-clock deadline of 10 seconds for the network operation, together with poll() for waiting on connection readiness and incoming data.
Changed defaults
- Request timeout: 10 seconds. This is the configured default.
- The response is read until connection close; the implementation does not parse or enforce the Content-Length value.
Assumptions and limitations
- The service is assumed to be available at wttr.is over HTTP on port 80.
- HTTP status is the primary invalid-location check. A successful status from the service may still be returned for a city name that does not correspond to a real location.
- Chunked transfer decoding is not implemented.
Known issues
- In --raw mode, the program prints the raw request and response and returns success without checking the HTTP status. Therefore an unsuccessful HTTP response in raw mode does not currently produce a non-zero exit status.
- The 10-second deadline is checked around connection, send, and receive operations, but a blocking DNS lookup inside getaddrinfo() cannot itself be interrupted by this deadline.
Mastermind
Location: networking/mastermind/
Design
- main.c: player-name validation, discovery loop, peer-list maintenance, challenge acceptance/rejection, and the two player roles.
- discovery.c / discovery.h: UDP broadcast setup, beacon construction, packet validation, and discovered peer information.
- network.c / network.h: TCP listening/connection setup and framed message send/receive helpers that handle partial I/O.
- game.c / game.h: five-digit code validation, feedback calculation, guess tracking, and game-over checks.
- ui.c / ui.h: terminal input, online-player list, game board, feedback display, and disconnection messages.
- protocol.h: discovery constants and TCP message type definitions.
- Uses a single-threaded event-driven main loop with select() for standard input and the TCP listening socket.
- The mastermind manually enters feedback flow by confirming when to send the calculated feedback; the codebreaker receives that feedback over TCP.
Discovery
- Discovery UDP port: 45678.
- Broadcast interval: 2 seconds (DISCOVERY_INTERVAL_SECONDS).
- Four-byte magic: MMST.
- Payload layout: 4-byte magic, 1-byte player-name length, player-name bytes, and 2-byte TCP listening port in network byte order.
- The sender IP address is taken from the UDP packet source address; it is not included in the payload.
- The advertised TCP game port is 45679 (GAME_PORT).
- Packets with an invalid magic, name length, packet size, or zero port are ignored. The current player's own name is excluded from the displayed peer list.
- Peer entries are removed after more than 5 seconds without a refresh; the displayed last-seen age is calculated from the last received beacon.
TCP message verbs
Each TCP message has a 1-byte message type followed by a 4-byte payload length in network byte order, then the payload bytes. The message type values are defined in protocol.h.
Message	Payload and use
MSG_HELLO	Challenger's player name; sent when initiating a challenge.
MSG_READY	Accepted; sent by the challenged player after accepting.
MSG_GUESS	Five-digit guess; sent by the codebreaker for each attempt.
MSG_FEEDBACK	Five characters made from x, o, and -; sent by the mastermind after the feedback prompt.
MSG_WIN	Secret five-digit code; sent when the codebreaker wins.
MSG_LOSE	Secret five-digit code; sent when the codebreaker exhausts the attempts.
MSG_QUIT	Empty payload; sent when a player exits the game flow before completion.
MSG_ACK	INVALID_GUESS; sent when the mastermind receives an invalid guess message.
MSG_REJECT	Rejection reason; sent when a challenge is declined or the challenger name is invalid.
MSG_DISCONNECT	Recognized by the receive-side disconnect handling, but no explicit send site is present in the current source.

Reliable transfer over UDP (--cost-cutting)
- Not implemented in the submitted source. There is no --cost-cutting option, UDP chunk-transfer protocol, sequence numbering, acknowledgement/retransmission scheme, or total-chunk-count exchange. The game messages are sent over TCP.
Disconnection handling
- TCP: A closed connection, failed send/receive, or received MSG_QUIT / MSG_DISCONNECT is handled as a disconnect or end of the game flow. The code does not configure a separate challenge/game timeout.
- UDP discovery: A peer disappears from the online list after more than 5 seconds without a fresh discovery beacon. This is peer-list expiry, not an active test of a peer during a TCP game.
Changed defaults
- UDP discovery broadcast interval: 2 seconds (matches the documented default).
- Peer expiry: 5 seconds without a refresh (matches the documented default).
- UDP retransmission interval: not applicable; reliable UDP transfer is not implemented.
- --log and --cost-cutting command-line options are not present in the current main() implementation; it starts by prompting for a player name.
Assumptions and known limitations
- Players are expected to be reachable on the same local network, with UDP broadcasts and direct TCP connections permitted.
- The player name is used to avoid listing an instance as its own peer; separate instances using the same name can consequently be treated as self entries.
- The code validates that received feedback consists of five x, o, or - characters, but does not verify that the feedback truthfully corresponds to the secret code.
- No known test results are claimed here; the README describes the inspected implementation rather than asserting that every evaluation test passes.
xv6
Copy-on-write fork
- kernel/vm.c: uvmcopy() shares eligible physical pages between parent and child instead of eagerly copying each page. Writable mappings have PTE_W removed and the software-defined PTE_COW bit set. Read-only mappings are not marked copy-on-write.
- kernel/riscv.h: defines PTE_COW as bit 8.
- kernel/kalloc.c: maintains physical-page reference counts in a refcnt array indexed by physical page number. The ref_lock spinlock protects reference-count updates. krefinc() increments a shared page's count; kfree() decrements it and returns the page to the free list only when the count reaches zero.
- kernel/trap.c: handles a user store-page fault by calling cowalloc() to allocate a private copy for a copy-on-write mapping.
- kernel/vm.c: cowalloc() copies the original page, updates the faulting process's PTE to the new writable page, clears PTE_COW, and drops the reference to the old page. copyout() also resolves a copy-on-write mapping before writing into user memory.
Alarms
- kernel/proc.h: adds alarm_interval, alarm_ticks, alarm_handler, alarm_active, and alarm_trapframe to per-process state.
- kernel/proc.c: allocates and initializes a saved trapframe for alarms and releases it when the process is freed.
- kernel/sysproc.c: sys_sigalarm() registers the interval and user handler; sigalarm(0, 0) disables the alarm. sys_sigreturn() restores the saved trapframe and returns the interrupted context's saved a0 value.
- kernel/trap.c: counts timer ticks for the current process, saves the interrupted context when the interval is reached, and redirects execution to the user handler. alarm_active prevents a handler from being re-entered before sigreturn() restores the original context.
- kernel/syscall.h, kernel/syscall.c, user/user.h, and user/usys.pl: add the system-call numbers, dispatch entries, declarations, and user stubs for sigalarm and sigreturn.
Assumptions and known issues
- The alarm handler is expected to call sigreturn() to resume the interrupted program.
- The submitted source contains the copy-on-write and alarm implementations, but this README does not claim that tests passed; test outcomes should be based on the evaluator's run or separately recorded test results.
AI Usage
See [`ai-usage.md`](ai-usage.md) for the project's AI-use notes.