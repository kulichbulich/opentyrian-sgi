/*
 * The part of SDL_net 2's interface that network.c uses, on top of SDL3_net.
 *
 * SDL_net 3 has a new interface, and network.c, mainint.c, game_menu.c and
 * tyrian2.c work with UDPpacket all over. This keeps them as they are, and what
 * goes over the wire too: a game built with SDL 2 can play against this one.
 * Implemented in compat/sgi_net.c.
 */
#ifndef SGI_SDL_NET_H
#define SGI_SDL_NET_H

#include <SDL3/SDL.h>
#include <SDL3_net/SDL_net.h>

typedef struct
{
	NET_Address *address;
	Uint16 port;
} IPaddress;

typedef struct sgi_udp_socket *UDPsocket;

typedef struct
{
	int channel;        /* 0 from the bound address, -1 from any other */
	Uint8 *data;
	int len;
	int maxlen;
	int status;
} UDPpacket;

int SDLNet_Init(void);
void SDLNet_Quit(void);
int SDLNet_ResolveHost(IPaddress *address, const char *host, Uint16 port);
UDPsocket SDLNet_UDP_Open(Uint16 port);
int SDLNet_UDP_Bind(UDPsocket socket, int channel, const IPaddress *address);
int SDLNet_UDP_Send(UDPsocket socket, int channel, UDPpacket *packet);
int SDLNet_UDP_Recv(UDPsocket socket, UDPpacket *packet);
UDPpacket *SDLNet_AllocPacket(int size);
void SDLNet_FreePacket(UDPpacket *packet);

#define SDLNet_GetError SDL_GetError

/* Network byte order. */
static inline void SDLNet_Write16(Uint16 value, void *area)
{
	Uint8 *const p = (Uint8 *)area;

	p[0] = (Uint8)(value >> 8);
	p[1] = (Uint8)value;
}

static inline Uint16 SDLNet_Read16(const void *area)
{
	const Uint8 *const p = (const Uint8 *)area;

	return (Uint16)((p[0] << 8) | p[1]);
}

#endif /* SGI_SDL_NET_H */
