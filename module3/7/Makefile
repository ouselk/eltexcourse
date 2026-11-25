all: server client

server:
	gcc -Wall -Wextra  net.c proto.c server.c -o server

client:
	gcc -Wall -Wextra  net.c proto.c client.c -o client

clean:
	rm -f client server
