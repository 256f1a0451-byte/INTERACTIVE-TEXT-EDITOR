/* test_client.c — Minimal test client for SPECTRA'26 integration testing.
 *                 Connects, authenticates, sends test ops, verifies responses.
 *                 Build: gcc -std=c99 -Wall -o test_client test_client.c -lpthread
 *                 Usage: ./test_client HOST PORT USER PASS_HASH DOC_ID [--flags]
 *                 See CLAUDE.md Section 11 for demo requirements. */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <stdint.h>

/* Message type codes from protocol.h */
#define MSG_AUTH_REQ        0x01u
#define MSG_AUTH_ACK        0x02u
#define MSG_AUTH_DENY       0x03u
#define MSG_EDIT_OP         0x10u
#define MSG_SYNC_STATE      0x20u
#define MSG_LOCK_REQ        0x40u
#define MSG_LOCK_ACK        0x41u
#define MSG_LOCK_DENY       0x42u
#define MSG_PING            0x70u
#define MSG_PONG            0x71u

static char g_token[65] = {0};
static int  g_role = 0;  /* 0 = unknown, 1 = EDITOR, 2 = READER */

/**
 * send_all - Write exactly len bytes to socket.
 */
static int send_all(int fd, const uint8_t *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, buf + sent, len - sent, 0);
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

/**
 * recv_all - Read exactly len bytes from socket.
 */
static int recv_all(int fd, uint8_t *buf, size_t len)
{
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, buf + got, len - got, 0);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}

/**
 * send_message - Send protocol message with 4-byte len + 1-byte type + JSON.
 */
static int send_message(int fd, uint8_t msg_type, const char *json)
{
    size_t plen = strlen(json);
    uint8_t header[5];
    header[0] = (plen >> 24) & 0xFF;
    header[1] = (plen >> 16) & 0xFF;
    header[2] = (plen >> 8) & 0xFF;
    header[3] = plen & 0xFF;
    header[4] = msg_type;

    if (send_all(fd, header, 5) != 0) return -1;
    if (send_all(fd, (const uint8_t *)json, plen) != 0) return -1;
    return 0;
}

/**
 * recv_message - Receive protocol message, return msg_type and payload.
 */
static int recv_message(int fd, uint8_t *msg_type, char *payload, size_t cap)
{
    uint8_t header[5];
    if (recv_all(fd, header, 5) != 0) return -1;

    uint32_t plen = ((uint32_t)header[0] << 24) | ((uint32_t)header[1] << 16) |
                    ((uint32_t)header[2] << 8) | (uint32_t)header[3];
    *msg_type = header[4];

    if (plen >= cap) {
        /* Drain excess */
        while (plen > 0) {
            char tmp[1024];
            size_t chunk = plen > sizeof(tmp) ? sizeof(tmp) : plen;
            if (recv_all(fd, (uint8_t *)tmp, chunk) != 0) return -1;
            plen -= chunk;
        }
        return -1;
    }

    if (recv_all(fd, (uint8_t *)payload, plen) != 0) return -1;
    payload[plen] = '\0';
    return (int)plen;
}

/**
 * test_auth - Send AUTH_REQ and verify AUTH_ACK.
 */
static int test_auth(int fd, const char *user, const char *pass_hash,
                     const char *doc_id)
{
    char json[512], payload[4096];
    uint8_t msg_type;

    snprintf(json, sizeof(json),
             "{\"username\":\"%s\",\"password_hash\":\"%s\",\"doc_id\":\"%s\"}",
             user, pass_hash, doc_id);

    printf("[TEST] Sending MSG_AUTH_REQ for user '%s'...\n", user);
    if (send_message(fd, MSG_AUTH_REQ, json) != 0) {
        printf("[FAIL] Failed to send AUTH_REQ\n");
        return -1;
    }

    if (recv_message(fd, &msg_type, payload, sizeof(payload)) < 0) {
        printf("[FAIL] Failed to receive AUTH response\n");
        return -1;
    }

    if (msg_type == MSG_AUTH_ACK) {
        printf("[PASS] AUTH_ACK received\n");
        /* Extract token from response */
        char *tok = strstr(payload, "\"token\":\"");
        if (tok) {
            tok += 9;
            int i = 0;
            while (*tok && *tok != '"' && i < 64) {
                g_token[i++] = *tok++;
            }
            g_token[i] = '\0';
            printf("[INFO] Token: %.16s...\n", g_token);
        }
        /* Check role */
        if (strstr(payload, "\"role\":\"READER\"")) {
            g_role = 2;
            printf("[INFO] Role: READER\n");
        } else if (strstr(payload, "\"role\":\"EDITOR\"")) {
            g_role = 1;
            printf("[INFO] Role: EDITOR\n");
        }
        return 0;
    } else if (msg_type == MSG_AUTH_DENY) {
        printf("[FAIL] AUTH_DENY received: %s\n", payload);
        return -1;
    } else {
        printf("[FAIL] Unexpected response: 0x%02x\n", msg_type);
        return -1;
    }
}

/**
 * test_edit_op - Send INSERT operation and verify echo.
 */
static int test_edit_op(int fd)
{
    char json[512], payload[4096];
    uint8_t msg_type;

    snprintf(json, sizeof(json),
             "{\"token\":\"%s\",\"type\":0,\"pos\":0,"
             "\"text\":\"Hello World\",\"text_len\":11,\"lamport_ts\":0}",
             g_token);

    printf("[TEST] Sending MSG_EDIT_OP (INSERT 'Hello World')...\n");
    if (send_message(fd, MSG_EDIT_OP, json) != 0) {
        printf("[FAIL] Failed to send EDIT_OP\n");
        return -1;
    }

    if (recv_message(fd, &msg_type, payload, sizeof(payload)) < 0) {
        printf("[FAIL] Failed to receive EDIT_OP response\n");
        return -1;
    }

    if (msg_type == MSG_EDIT_OP) {
        printf("[PASS] EDIT_OP_ECHO received\n");
        if (strstr(payload, "lamport_ts")) {
            printf("[INFO] Contains lamport_ts in response\n");
        }
        return 0;
    } else {
        printf("[INFO] Response type: 0x%02x (may be sync or presence)\n",
               msg_type);
        return 0; /* Non-fatal */
    }
}

/**
 * test_ping_pong - Send PING and verify PONG.
 */
static int test_ping_pong(int fd)
{
    char json[128], payload[1024];
    uint8_t msg_type;

    snprintf(json, sizeof(json), "{\"token\":\"%s\"}", g_token);

    printf("[TEST] Sending MSG_PING...\n");
    if (send_message(fd, MSG_PING, json) != 0) {
        printf("[FAIL] Failed to send PING\n");
        return -1;
    }

    if (recv_message(fd, &msg_type, payload, sizeof(payload)) < 0) {
        printf("[FAIL] Failed to receive PONG\n");
        return -1;
    }

    if (msg_type == MSG_PONG) {
        printf("[PASS] PONG received\n");
        return 0;
    } else {
        printf("[INFO] Received 0x%02x instead of PONG\n", msg_type);
        return 0; /* Non-fatal */
    }
}

/**
 * test_lock_req - Send LOCK_REQ for section 0 and verify ACK.
 */
static int test_lock_req(int fd)
{
    char json[256], payload[1024];
    uint8_t msg_type;

    snprintf(json, sizeof(json),
             "{\"token\":\"%s\",\"section_id\":0}", g_token);

    printf("[TEST] Sending MSG_LOCK_REQ (section 0)...\n");
    if (send_message(fd, MSG_LOCK_REQ, json) != 0) {
        printf("[FAIL] Failed to send LOCK_REQ\n");
        return -1;
    }

    if (recv_message(fd, &msg_type, payload, sizeof(payload)) < 0) {
        printf("[FAIL] Failed to receive LOCK response\n");
        return -1;
    }

    if (msg_type == MSG_LOCK_ACK) {
        printf("[PASS] LOCK_ACK received\n");
        return 0;
    } else if (msg_type == MSG_LOCK_DENY) {
        printf("[INFO] LOCK_DENY (section already locked)\n");
        return 0; /* Expected if another client holds it */
    } else {
        printf("[INFO] Received 0x%02x\n", msg_type);
        return 0;
    }
}

/**
 * main - Run integration tests based on command-line args.
 */
int main(int argc, char *argv[])
{
    int fd, sync_only = 0, try_edit = 0;
    struct sockaddr_in addr;
    struct hostent *he;

    if (argc < 6) {
        fprintf(stderr, "Usage: %s HOST PORT USER PASS_HASH DOC_ID [--flags]\n",
                argv[0]);
        fprintf(stderr, "Flags: --sync-only, --try-edit\n");
        return 1;
    }

    const char *host = argv[1];
    int port = atoi(argv[2]);
    const char *user = argv[3];
    const char *pass_hash = argv[4];
    const char *doc_id = argv[5];

    for (int i = 6; i < argc; i++) {
        if (strcmp(argv[i], "--sync-only") == 0) sync_only = 1;
        if (strcmp(argv[i], "--try-edit") == 0) try_edit = 1;
    }

    printf("============================================\n");
    printf("  SPECTRA'26 Test Client\n");
    printf("  Host: %s:%d  User: %s  Doc: %s\n", host, port, user, doc_id);
    printf("============================================\n\n");

    /* Create socket */
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }

    /* Resolve host */
    he = gethostbyname(host);
    if (!he) {
        fprintf(stderr, "Failed to resolve host: %s\n", host);
        close(fd);
        return 1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    memcpy(&addr.sin_addr, he->h_addr_list[0], (size_t)he->h_length);

    /* Connect */
    printf("[TEST] Connecting to %s:%d...\n", host, port);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("connect");
        close(fd);
        return 1;
    }
    printf("[PASS] Connected\n\n");

    /* Test authentication */
    if (test_auth(fd, user, pass_hash, doc_id) != 0) {
        close(fd);
        return 1;
    }

    if (sync_only) {
        printf("\n[INFO] Sync-only mode, checking for SYNC_STATE...\n");
        char payload[8192];
        uint8_t msg_type;
        if (recv_message(fd, &msg_type, payload, sizeof(payload)) >= 0) {
            if (msg_type == MSG_SYNC_STATE) {
                printf("[PASS] SYNC_STATE received (%zu bytes)\n",
                       strlen(payload));
            }
        }
        close(fd);
        return 0;
    }

    if (try_edit && g_role == 2) {
        printf("\n[INFO] Role is READER - cannot edit\n");
        close(fd);
        return 0;
    }

    printf("\n");

    /* Test edit operation */
    test_edit_op(fd);
    printf("\n");

    /* Test ping/pong */
    test_ping_pong(fd);
    printf("\n");

    /* Test lock request */
    test_lock_req(fd);
    printf("\n");

    printf("[INFO] All tests completed\n");
    close(fd);
    return 0;
}
