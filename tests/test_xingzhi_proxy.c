#include "socket.h"
#include <assert.h>
#include <poll.h>
#include <string.h>

static struct sockaddr_in relay;
static int mode;

int live_udp_associate(struct sockaddr_in *out) {
  *out = relay;
  return mode;
}

int main(void) {
  int server = socket(AF_INET, SOCK_DGRAM, 0);
  assert(server >= 0);
  relay.sin_family = AF_INET;
  relay.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert(bind(server, (struct sockaddr *)&relay, sizeof(relay)) == 0);
  socklen_t len = sizeof(relay);
  assert(getsockname(server, (struct sockaddr *)&relay, &len) == 0);
  UdpSocket s = {0};
  mode = -2;
  assert(udp_socket_open(&s, AF_INET, 0) < 0 && s.fd == -1);
  mode = dup(server);
  assert(mode >= 0 && udp_socket_open(&s, AF_INET, 0) == 0);
  Address dest = {.family = AF_INET};
  dest.sin.sin_addr.s_addr = htonl(0xc0000201);
  dest.sin.sin_port = htons(5000);
  uint8_t packet[64], data[3] = {1, 2, 3};
  assert(udp_socket_sendto(&s, &dest, data, 3) == 3);
  struct sockaddr_in src;
  len = sizeof(src);
  assert(recvfrom(server, packet, sizeof(packet), 0, (struct sockaddr *)&src, &len) == 13);
  const uint8_t expected[] = {0,0,0,1,192,0,2,1,19,136,1,2,3};
  assert(!memcmp(packet, expected, sizeof(expected)));
  Address from = {0};
  uint8_t buf[3];
  for (int frag = 1; frag >= 0; --frag) {
    packet[2] = frag;
    assert(sendto(server, packet, 13, 0, (struct sockaddr *)&src, len) == 13);
    struct pollfd ready = {.fd = s.fd, .events = POLLIN};
    assert(poll(&ready, 1, 1000) == 1);
    assert(udp_socket_recvfrom(&s,&from,buf,sizeof(buf)) == (frag ? 0 : 3));
  }
  assert(from.port == 5000 && from.sin.sin_addr.s_addr == dest.sin.sin_addr.s_addr);
  assert(!memcmp(buf,data,3));
  udp_socket_close(&s);
  close(server);
}
