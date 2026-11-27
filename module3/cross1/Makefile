all: server client

server:
	gcc -Wall -Wextra  server.c rawsock.c packet.c -o server

client:
	gcc -Wall -Wextra  client.c rawsock.c packet.c -o client

clean:
	rm -f client server
