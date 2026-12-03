CFLAGS = -Wall -Wextra -pthread

pub:
	mkdir -p logs
	gcc $(CFLAGS) -Icommon -Iserver server/main_pub.c server/client_handler.c server/tables.c server/waiter.c server/barman.c common/logger.c -o pub

client_app:
	mkdir -p logs
	gcc $(CFLAGS) -Icommon client/main_client.c common/logger.c -o client_app

clean:
	rm -f pub pub.exe client_app client_app.exe logs/*.log
