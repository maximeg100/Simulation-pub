CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -pthread -Icommon

CLIENT = client_app
CLIENT_SOURCE = client/main_client.c

# Le serveur reste un module a completer par les autres membres.
# Par defaut, on compile le client qui est le perimetre de cette branche.
all: $(CLIENT)

$(CLIENT): $(CLIENT_SOURCE) common/protocol.h
	$(CC) $(CFLAGS) $(CLIENT_SOURCE) -o $(CLIENT)

client: $(CLIENT)

# Cette cible sera utilisable lorsque les fichiers serveur seront implementes.
pub: server/main_pub.c server/client_handler.c server/tables.c server/waiter.c server/barman.c common/logger.c
	mkdir -p logs
	$(CC) $(CFLAGS) -Iserver server/main_pub.c server/client_handler.c server/tables.c server/waiter.c server/barman.c common/logger.c -o pub

clean:
	rm -f $(CLIENT) $(CLIENT).exe pub pub.exe logs/*.log

.PHONY: all client clean
