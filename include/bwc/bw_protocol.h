/* BW Protocol — custom L4 protocol (not TCP, not UDP).
 * Uses a dedicated IP protocol number with raw sockets.
 */
#ifndef BWC_BW_PROTOCOL_H
#define BWC_BW_PROTOCOL_H

/* Experimental IP protocol number 253 (RFC 3692 / TEST-NET range).
 * BW frames are carried directly over IP, no TCP/UDP header. */
#define IPPROTO_BW 253

/* Custom port space (multiplexed inside BW frames, not OS ports).
 * Default lives in bw_netaddr.h (single source of truth). */
#include "bwc/bw_netaddr.h"
#define BW_PORT_MAX 65535

#endif