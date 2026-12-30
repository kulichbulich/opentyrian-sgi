/*
 * compat/sgi_net.c -- SDL_net 2's UDP calls on top of SDL3_net.
 *
 * Only what network.c needs: one socket with one address bound to channel 0.
 * See compat/SDL_net.h.
 */
#include "SDL_net.h"

struct sgi_udp_socket
{
	NET_DatagramSocket *socket;
	IPaddress peer;             /* channel 0 */
};

int SDLNet_Init(void)
{
	return NET_Init() ? 0 : -1;
}

void SDLNet_Quit(void)
{
	NET_Quit();
}

int SDLNet_ResolveHost(IPaddress *address, const char *host, Uint16 port)
{
	address->port = port;
	address->address = NET_ResolveHostname(host);

	if (address->address == NULL)
		return -1;

	if (NET_WaitUntilResolved(address->address, -1) != NET_SUCCESS)
	{
		NET_UnrefAddress(address->address);
		address->address = NULL;
		return -1;
	}

	return 0;
}

UDPsocket SDLNet_UDP_Open(Uint16 port)
{
	UDPsocket udp = SDL_calloc(1, sizeof(*udp));

	if (udp == NULL)
		return NULL;

	udp->socket = NET_CreateDatagramSocket(NULL, port);
	if (udp->socket == NULL)
	{
		SDL_free(udp);
		return NULL;
	}

	return udp;
}

int SDLNet_UDP_Bind(UDPsocket socket, int channel, const IPaddress *address)
{
	socket->peer = *address;
	return channel;
}

/* The number of addresses it was sent to. */
int SDLNet_UDP_Send(UDPsocket socket, int channel, UDPpacket *packet)
{
	(void)channel;

	return NET_SendDatagram(socket->socket, socket->peer.address, socket->peer.port,
	                        packet->data, packet->len) ? 1 : 0;
}

/* 1 with a packet, 0 without, -1 for an error. */
int SDLNet_UDP_Recv(UDPsocket socket, UDPpacket *packet)
{
	NET_Datagram *datagram;

	if (!NET_ReceiveDatagram(socket->socket, &datagram))
		return -1;
	if (datagram == NULL)
		return 0;

	packet->channel = (socket->peer.address != NULL &&
	                   datagram->port == socket->peer.port &&
	                   NET_CompareAddresses(datagram->addr, socket->peer.address) == 0) ? 0 : -1;
	packet->len = SDL_min(datagram->buflen, packet->maxlen);
	SDL_memcpy(packet->data, datagram->buf, packet->len);

	NET_DestroyDatagram(datagram);
	return 1;
}

UDPpacket *SDLNet_AllocPacket(int size)
{
	UDPpacket *const packet = SDL_calloc(1, sizeof(*packet));

	if (packet == NULL)
		return NULL;

	packet->maxlen = size;
	packet->data = SDL_malloc(size);
	if (packet->data == NULL)
	{
		SDL_free(packet);
		return NULL;
	}

	return packet;
}

void SDLNet_FreePacket(UDPpacket *packet)
{
	if (packet != NULL)
	{
		SDL_free(packet->data);
		SDL_free(packet);
	}
}
