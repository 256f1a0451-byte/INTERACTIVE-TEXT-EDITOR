CC       = gcc
CFLAGS   = -std=c99 -Wall -Wextra -Wpedantic -g \
           -D_POSIX_C_SOURCE=200809L \
           -D_XOPEN_SOURCE=700

LDFLAGS_SERVER = -lpthread -lssl -lcrypto -lcurl -lncurses
LDFLAGS_CLIENT = -lpthread -lncurses -lsixel -lssl -lcrypto

COMMON_SRC = common/piece_table_core.c common/piece_table_io.c \
             common/lamport.c \
             common/json.c common/json_raw.c common/utils.c

SERVER_SRC = server/main.c server/auth.c server/document.c \
             server/network_core.c server/network_handlers.c \
             server/locks.c server/version.c \
             server/ai.c server/exec.c server/media.c \
             $(COMMON_SRC)

CLIENT_SRC = client/main.c \
             client/editor_input.c client/editor_render.c \
             client/render.c client/net_client.c client/net_client_send.c \
             client/presence.c client/chat.c client/chat_input.c \
             client/offline.c client/offline_ui.c \
             client/version_ui.c \
             $(COMMON_SRC)

all: server client

server: $(SERVER_SRC)
	$(CC) $(CFLAGS) -o server/spectra_server $(SERVER_SRC) $(LDFLAGS_SERVER)

client: $(CLIENT_SRC)
	$(CC) $(CFLAGS) -o client/spectra_client $(CLIENT_SRC) $(LDFLAGS_CLIENT)

test_client: test/test_client.c
	$(CC) -std=c99 -Wall -o test/test_client test/test_client.c

clean:
	rm -f server/spectra_server client/spectra_client test/test_client

test: server test_client
	chmod +x test/integration_test.sh && ./test/integration_test.sh

valgrind-server:
	valgrind --leak-check=full --track-origins=yes \
	  ./server/spectra_server --port 8080 --doc demo

valgrind-test: server test_client
	chmod +x test/valgrind_test.sh && ./test/valgrind_test.sh

.PHONY: all server client test_client clean test valgrind-server valgrind-test
