/* bw_tun.h — BWT (BinaryWeb Transport) over TUN. Independent L4. */
#ifndef BWC_BW_TUN_H
#define BWC_BW_TUN_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Open a TUN interface (creates it). Returns fd or -1. */
int bw_tun_open(const char *name);
/* Send an IPv4-encapsulated BW frame. */
bool bw_tun_send(int fd, const uint8_t *frame, size_t len, uint32_t dst_ip, uint32_t src_ip);
/* Receive a BW frame (decapsulated). Returns length or 0. */
size_t bw_tun_recv(int fd, uint8_t *buf, size_t bufsize);
void bw_tun_close(int fd);
bool bw_tun_ping(int fd);

#endif