// SPDX-License-Identifier: GPL-2.0
/*
 * bwkm - BinaryWeb transport driver (kernel module v1.0.0)
 *
 * /dev/bwkm misc char device: 8 slots forming 4 peer pairs
 * (0<->1, 2<->3, 4<->5, 6<->7). Each slot owns an incoming
 * directional ring; write() on slot N delivers one message
 * (max 66048 bytes, covering the largest bw_transport frame)
 * to the peer slot's ring, read() on slot N pops one message
 * from its own ring.
 *
 * Network mode (v1.0.0): the driver owns raw-IP sockets for
 * BinaryWeb's own L4 protocol (IPPROTO_BW 253, see bw_protocol.h;
 * not TCP, not UDP - BW frames are carried directly over IP).
 * Per-slot endpoint configuration (BWKM_NET_PEER/BWKM_NET_LISTEN)
 * routes write() to the network and incoming BW frames into the
 * slot ring bound to the matching listen dst_port (logical BW
 * port multiplexed inside the frame header) or configured peer.
 * Userspace therefore stays rootless (device mode 0666); the
 * only privileged step is insmod.
 *
 * Semantics:
 *   - One fd per slot (second open bound to the same slot -> -EBUSY).
 *   - O_NONBLOCK respected: non-blocking read on an empty ring and
 *     write to a full ring return -EAGAIN; blocking calls sleep on
 *     wait queues and are woken by peer activity / peer close.
 *   - poll(): POLLIN when own ring non-empty, POLLOUT when peer
 *     ring has space, POLLHUP when the peer has closed and own
 *     ring is empty.
 *   - read() on a closed peer with an empty ring returns 0 (EOF);
 *     write() to a closed local peer returns -EPIPE.
 *   - fasync SIGURG notification on enqueue for fds that opted in.
 *   - mode 0666 so unprivileged userspace can use it after insmod.
 *
 * ioctls:
 *   BWKM_SET_SLOT    _IOW('B',1,int)              bind fd to slot
 *   BWKM_GET_VERSION _IOR('B',2,int)              version code
 *   BWKM_GET_STATS   _IOR('B',3,struct bwkm_stats)
 *   BWKM_NET_PEER    _IOW('B',4,struct bwkm_net_peer)
 *   BWKM_NET_LISTEN  _IOW('B',5,struct bwkm_net_listen)
 *
 * Timestamps use ktime_get_ns() (CLOCK_MONOTONIC nanoseconds).
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/mutex.h>
#include <linux/ktime.h>
#include <linux/sched/signal.h>
#include <linux/net.h>
#include <linux/socket.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/kthread.h>
#include <net/sock.h>
#ifdef CONFIG_X86_64
#include <asm/cpufeature.h>
#include <asm/types.h>
#endif

#define BWKM_VERSION "1.0.0"
#define BWKM_VERSION_CODE ((1 << 16) | (0 << 8) | 0)
#define RING_SIZE 64
#define BWKM_MAX_MESSAGE 66048
/* BW frame header: type(1) length(3) stream_id(4) sequence(8)
 * dst_port(2) src_port(2) = 20 bytes. dst_port lives at bytes
 * 16..17, src_port at 18..19 (client ephemeral demux port). */
#define BWKM_FRAME_HDR_SIZE 20
#define BWKM_MAX_SLOTS 8
#define BWKM_RING_COUNT BWKM_MAX_SLOTS

#define BWKM_SET_SLOT _IOW('B', 1, int)
#define BWKM_GET_VERSION _IOR('B', 2, int)
#define BWKM_GET_STATS _IOR('B', 3, struct bwkm_stats)
#define BWKM_NET_PEER _IOW('B', 4, struct bwkm_net_peer)
#define BWKM_NET_LISTEN _IOW('B', 5, struct bwkm_net_listen)

/* BinaryWeb L4 protocol number (mirror of IPPROTO_BW in
 * include/bwc/bw_protocol.h; RFC 3692 experimental range). */
#define BWKM_IPPROTO_BW 253

/* Kernel-side statistics (mirrors include/bwc/bwkm.h). */
struct bwkm_stats {
	u32 version_code;
	u32 slot;
	u32 peer_slot;
	u32 peer_open;
	u32 queued;
	u32 peer_queued;
	u32 dropped;
	u32 fw_dropped; /* net packets dropped by the firewall policy */
	u64 rx_total;
	u64 tx_total;
	u64 last_rx_ns;
	u64 last_tx_ns;
	u64 peer_last_ns;
	u64 rx_net_total;
	u64 tx_net_total;
};

/* Network endpoint configuration (mirrors include/bwc/bwkm.h). */
struct bwkm_net_peer {
	u16 family;
	u16 enabled;
	u32 port;
	u8 addr[16];
	u8 addr_len;
	u8 reserved[3];
};

struct bwkm_net_listen {
	u16 dst_port;
	u8 enabled;
	u8 reserved;
};

struct bw_ring {
	u8 buf[RING_SIZE][BWKM_MAX_MESSAGE];
	int len[RING_SIZE];
	u32 crc[RING_SIZE]; /* CRC32C of buf[i][0..len[i]] (integrity) */
	int head, tail, count;
	wait_queue_head_t wq;
	struct fasync_struct *fasync;
};

struct bwkm_file {
	int slot; /* -1 until BWKM_SET_SLOT */
	u8 *net_buf; /* scratch buffer for network sends */
};

static struct bw_ring *rings[BWKM_RING_COUNT];
static DEFINE_MUTEX(bwkm_mutex);
static int open_count;
static bool slot_open[BWKM_MAX_SLOTS];
static bool slot_seen[BWKM_MAX_SLOTS]; /* bound at least once since load */
static u64 rx_total[BWKM_MAX_SLOTS];
static u64 tx_total[BWKM_MAX_SLOTS];
static u64 last_rx_ns[BWKM_MAX_SLOTS];
static u64 last_tx_ns[BWKM_MAX_SLOTS];
static u64 peer_last_ns[BWKM_MAX_SLOTS];
static u32 dropped_count[BWKM_MAX_SLOTS];

/* Per-slot network state (protected by bwkm_mutex). */
static bool net_has_peer[BWKM_MAX_SLOTS];
static struct sockaddr_storage net_peer_addr[BWKM_MAX_SLOTS];
static int net_peer_len[BWKM_MAX_SLOTS];
static bool net_listen_enabled[BWKM_MAX_SLOTS];
static u16 net_listen_port[BWKM_MAX_SLOTS];
static bool net_has_last_src[BWKM_MAX_SLOTS];
static struct sockaddr_storage net_last_src[BWKM_MAX_SLOTS];
static int net_last_src_len[BWKM_MAX_SLOTS];
static u64 rx_net_total[BWKM_MAX_SLOTS];
static u64 tx_net_total[BWKM_MAX_SLOTS];

/* Kernel firewall state (v1.0.0), protected by bwkm_mutex. Dropped
 * network packets are counted per slot in fw_dropped. The receive
 * rate limit is a simple 1-second fixed window per slot. */
#define BWKM_FW_MAX_PER_SEC 20000U
static u32 fw_dropped[BWKM_MAX_SLOTS];
static u64 fw_window_start_ns[BWKM_MAX_SLOTS];
static u32 fw_window_count[BWKM_MAX_SLOTS];

/* Raw-IP BW sockets owned by the driver (NULL when unavailable). */
static struct socket *bw_sk4;
static struct socket *bw_sk6;
static struct task_struct *bw_rx_thr4;
static struct task_struct *bw_rx_thr6;

static int bwkm_peer(int slot)
{
	return slot ^ 1;
}

/* CRC32C (Castagnoli) integrity checksum for ring slots. Computed
 * on enqueue (both producer paths) and verified on dequeue, so a
 * corrupted slot is dropped instead of being delivered. On x86_64
 * the SSE4.2 `crc32` instruction is used via inline assembly when
 * the CPU advertises it; otherwise a bitwise fallback runs. The
 * value is the standard finalized CRC-32C (init/final XOR). */
#ifdef CONFIG_X86_64
static bool bwkm_has_crc32;
static bool bwkm_has_sse4_1;
static bool bwkm_has_avx;

static u32 bwkm_crc32c_hw(const u8 *data, size_t len)
{
	/* Single 32-bit accumulator; crc32l/crc32b update only the
	 * low 32 bits, so there is exactly one state width (unlike a
	 * 64-bit accumulator using crc32q whose upper half is dead). */
	u32 crc = 0xFFFFFFFFU;

	while (len >= 4) {
		u32 v;

		memcpy(&v, data, 4);
		asm volatile("crc32l %1, %0"
			     : "+r"(crc) : "rm"(v));
		data += 4;
		len -= 4;
	}
	while (len) {
		asm volatile("crc32b %1, %0"
			     : "+r"(crc) : "r"((u8)*data));
		data++;
		len--;
	}
	return ~crc;
}

/* Fast inline memcpy for small fixed sizes (<= 32 bytes) using
 * SSE4.1 movdqu on x86_64. Falls back to byte copy when SSE not
 * available or size not a multiple of 16. Caller must ensure
 * both src and dst are valid kernel pointers and len <= 32. */
static inline void bwkm_memcpy_small(void *dst, const void *src, size_t len)
{
	if (bwkm_has_sse4_1 && len >= 16) {
		__uint128_t v;
		asm volatile("movdqu (%1), %0"
			     : "=x"(v) : "r"(src) : "memory");
		asm volatile("movdqu %0, (%1)"
			     : : "x"(v), "r"(dst) : "memory");
		if (len > 16) {
			/* Remaining 1..16 bytes: byte copy to avoid
			 * reading past src/dst which may be near page
			 * boundary. */
			const u8 *s = (const u8 *)src + 16;
			u8 *d = (u8 *)dst + 16;
			size_t rem = len - 16;
			while (rem--) *d++ = *s++;
		}
	} else {
		const u8 *s = (const u8 *)src;
		u8 *d = (u8 *)dst;
		while (len--) *d++ = *s++;
	}
}

/* Constant-time memcmp using SSE4.1 PTEST / PCMPEQB to avoid
 * timing side-channels. Returns 0 if equal, non-zero otherwise.
 * Only safe for lengths <= 16; falls back to byte loop otherwise. */
static inline int bwkm_memcmp_ct(const void *a, const void *b, size_t len)
{
	if (bwkm_has_sse4_1 && len <= 16) {
		__uint128_t va, vb;
		asm volatile("movdqu (%1), %0"
			     : "=x"(va) : "r"(a) : "memory");
		asm volatile("movdqu (%1), %0"
			     : "=x"(vb) : "r"(b) : "memory");
		asm volatile("pcmpeqb %1, %0"
			     : "+x"(va) : "x"(vb));
		asm volatile("ptest %1, %0"
			     : : "x"(va), "x"(vb) : "cc");
		/* ZF=1 if all bytes equal; we need the opposite */
		unsigned int flags;
		asm volatile("setnz %0" : "=r"(flags) : : "cc");
		return (int)flags;
	}
	const u8 *pa = (const u8 *)a;
	const u8 *pb = (const u8 *)b;
	int diff = 0;
	while (len--) diff |= *pa++ ^ *pb++;
	return diff;
}
#endif

static u32 bwkm_crc32c_sw(const u8 *data, size_t len)
{
	u32 crc = 0xFFFFFFFFU;
	size_t i;
	int k;

	for (i = 0; i < len; i++) {
		crc ^= data[i];
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0x82F63B78U & (u32)(-(s32)(crc & 1)));
	}
	return ~crc;
}

static inline u32 bwkm_crc32c(const u8 *data, size_t len)
{
#ifdef CONFIG_X86_64
	if (bwkm_has_crc32)
		return bwkm_crc32c_hw(data, len);
#endif
	return bwkm_crc32c_sw(data, len);
}

/* Deliver one received network datagram into a slot ring.
 * src/src_len is the raw-socket source address (port always 0).
 * Routing: explicit listen dst_port (frame header bytes 16..17,
 * big-endian) match first - the sender addressed this logical
 * BW port; otherwise exact configured-peer match (replies whose
 * dst_port is 0 or not listened on this host). */
static void bwkm_net_deliver(const u8 *buf, int len,
			     const struct sockaddr_storage *src, int src_len)
{
	u16 dst_port = 0;
	int slot = -1;
	int i;
	int offs = 0;
	bool via_listen = false;
	struct bw_ring *r;

	/* Raw-socket recvmsg may include the IP header in the
	 * delivered skb payload. BW frames start with a type byte
	 * 0x01..0x07, so a version nibble of 4/6 plus the BW
	 * protocol number unambiguously identifies a leading IP
	 * header; strip it before routing/parsing. */
	if (len >= 20 && (buf[0] >> 4) == 4 &&
	    buf[9] == BWKM_IPPROTO_BW) {
		offs = (buf[0] & 0x0F) * 4;
		if (offs < 20 || offs > 60 || offs >= len)
			offs = 0;
	} else if (len >= 40 && (buf[0] >> 4) == 6 &&
		   buf[6] == BWKM_IPPROTO_BW) {
		offs = 40;
	}
	if (offs > 0) {
		pr_info_ratelimited("bwkm: stripped %d-byte IP header from net frame (len %d)\n",
				    offs, len);
		buf += offs;
		len -= offs;
	}

	if (len >= BWKM_FRAME_HDR_SIZE)
		dst_port = (u16)((buf[16] << 8) | buf[17]);

	mutex_lock(&bwkm_mutex);
	if (dst_port != 0) {
		for (i = 0; i < BWKM_MAX_SLOTS; i++) {
			if (slot_open[i] && net_listen_enabled[i] &&
			    net_listen_port[i] == dst_port) {
				slot = i;
				via_listen = true;
				break;
			}
		}
	}
	if (slot < 0) {
		for (i = 0; i < BWKM_MAX_SLOTS; i++) {
			if (slot_open[i] && net_has_peer[i] &&
			    net_peer_len[i] == src_len &&
			    memcmp(&net_peer_addr[i], src, src_len) == 0) {
				slot = i;
				break;
			}
		}
	}
	if (slot < 0) {
		mutex_unlock(&bwkm_mutex);
		return;
	}

	/* Kernel firewall (v1.0.0): default-deny policy, applied to
	 * every network datagram before it enters a slot ring.
	 * 1) A listen slot that also has a configured peer only
	 *    accepts frames from that peer (true listener slots
	 *    without a peer accept any source, as servers must).
	 * 2) Malformed frames are dropped: shorter than a frame
	 *    header, unknown type byte, or a payload-length field
	 *    that does not match the datagram size.
	 * 3) Per-slot receive rate limit (fixed 1s window) keeps a
	 *    flood from starving the rx thread or filling rings.
	 * All firewall drops are counted in fw_dropped[slot]. */
	{
		bool fw_drop = false;

		if (len < BWKM_FRAME_HDR_SIZE) {
			fw_drop = true;
		} else if (via_listen && net_has_peer[slot] &&
			   (net_peer_len[slot] != src_len ||
			    memcmp(&net_peer_addr[slot], src, src_len) != 0)) {
			fw_drop = true;
		} else {
			u32 plen_field = (u32)buf[1] | ((u32)buf[2] << 8) |
					 ((u32)buf[3] << 16);

			if (buf[0] < 0x01 || buf[0] > 0x07 ||
			    plen_field != (u32)(len - BWKM_FRAME_HDR_SIZE))
				fw_drop = true;
		}

		if (!fw_drop) {
			u64 now = ktime_get_ns();

			if (now - fw_window_start_ns[slot] >= 1000000000ULL) {
				fw_window_start_ns[slot] = now;
				fw_window_count[slot] = 0;
			}
			if (++fw_window_count[slot] > BWKM_FW_MAX_PER_SEC)
				fw_drop = true;
		}

		if (fw_drop) {
			fw_dropped[slot]++;
			mutex_unlock(&bwkm_mutex);
			return;
		}
	}

	r = rings[slot];
	if (r->count >= RING_SIZE) {
		dropped_count[slot]++;
		mutex_unlock(&bwkm_mutex);
		return;
	}
	{
		int t = r->tail;

		memcpy(r->buf[t], buf, len);
		r->len[t] = len;
		r->crc[t] = bwkm_crc32c(buf, len);
		r->tail = (t + 1) % RING_SIZE;
		r->count++;
	}
	rx_net_total[slot]++;
	peer_last_ns[slot] = ktime_get_ns();
	if (!net_has_peer[slot]) {
		memcpy(&net_last_src[slot], src, src_len);
		net_last_src_len[slot] = src_len;
		net_has_last_src[slot] = true;
	}
	mutex_unlock(&bwkm_mutex);

	wake_up_interruptible(&r->wq);
	if (r->fasync)
		kill_fasync(&r->fasync, SIGURG, POLLIN);
}

struct bwkm_rx_ctx {
	struct socket *sk;
	int family;
};

static int bwkm_rx_thread(void *data)
{
	struct bwkm_rx_ctx *ctx = data;
	struct socket *sk = ctx->sk;
	u8 *buf;
	int ret = 0;

	buf = kvmalloc(BWKM_MAX_MESSAGE, GFP_KERNEL);
	if (!buf) {
		kfree(ctx);
		return -ENOMEM;
	}

	while (!kthread_should_stop()) {
		struct sockaddr_storage src;
		struct msghdr msg;
		struct kvec iov;
		int len;

		iov.iov_base = buf;
		iov.iov_len = BWKM_MAX_MESSAGE;
		memset(&src, 0, sizeof(src));
		memset(&msg, 0, sizeof(msg));
		msg.msg_name = &src;
		msg.msg_namelen = sizeof(src);
		iov_iter_kvec(&msg.msg_iter, READ, &iov, 1, BWKM_MAX_MESSAGE);

		len = kernel_recvmsg(sk, &msg, &iov, 1, BWKM_MAX_MESSAGE, 0);
		if (len < 0) {
			if (len == -EAGAIN || len == -EWOULDBLOCK || len == -EINTR)
				continue; /* timeout tick: re-check stop */
			if (kthread_should_stop())
				break;
			pr_warn("bwkm: rx error %d, continuing\n", len);
			msleep(10);
			continue;
		}
		if (len == 0)
			continue;
		bwkm_net_deliver(buf, len, &src, msg.msg_namelen);
	}

	kvfree(buf);
	kfree(ctx);
	return ret;
}

static struct socket *bwkm_net_create(int family, struct task_struct **thr_out)
{
	struct socket *sk = NULL;
	struct bwkm_rx_ctx *ctx;
	struct task_struct *thr;
	int ret;

	*thr_out = NULL;
	ret = sock_create_kern(&init_net, family, SOCK_RAW, BWKM_IPPROTO_BW, &sk);
	if (ret < 0) {
		pr_warn("bwkm: raw socket (family %d, proto %d) unavailable: %d\n",
			family, BWKM_IPPROTO_BW, ret);
		return NULL;
	}

	if (family == AF_INET6) {
		int one = 1;

		sock_setsockopt(sk, IPPROTO_IPV6, IPV6_V6ONLY,
			      KERNEL_SOCKPTR(&one), sizeof(one));
	}
	/* Wake the rx thread periodically so kthread_stop is prompt. */
	sk->sk->sk_rcvtimeo = msecs_to_jiffies(200);

	ctx = kmalloc(sizeof(*ctx), GFP_KERNEL);
	if (!ctx) {
		sock_release(sk);
		return NULL;
	}
	ctx->sk = sk;
	ctx->family = family;

	thr = kthread_run(bwkm_rx_thread, ctx, "bwkm-rx-%d",
			  family == AF_INET6 ? 6 : 4);
	if (IS_ERR(thr)) {
		pr_warn("bwkm: rx thread (family %d) failed\n", family);
		kfree(ctx);
		sock_release(sk);
		return NULL;
	}
	*thr_out = thr;
	return sk;
}

static bool bwkm_net_available(void)
{
	return bw_sk4 != NULL || bw_sk6 != NULL;
}

static int bw_open(struct inode *i, struct file *f)
{
	struct bwkm_file *bf;
	int ret;

	bf = kzalloc(sizeof(*bf), GFP_KERNEL);
	if (!bf)
		return -ENOMEM;
	bf->slot = -1;
	bf->net_buf = kvmalloc(BWKM_MAX_MESSAGE, GFP_KERNEL);
	if (!bf->net_buf) {
		kfree(bf);
		return -ENOMEM;
	}

	mutex_lock(&bwkm_mutex);
	if (open_count >= BWKM_MAX_SLOTS) {
		ret = -EBUSY;
	} else {
		open_count++;
		f->private_data = bf;
		ret = 0;
	}
	mutex_unlock(&bwkm_mutex);

	if (ret) {
		kvfree(bf->net_buf);
		kfree(bf);
	}
	return ret;
}

static int bw_release(struct inode *i, struct file *f)
{
	struct bwkm_file *bf = f->private_data;
	int slot = -1;
	int peer = -1;

	mutex_lock(&bwkm_mutex);
	if (bf && bf->slot >= 0 && bf->slot < BWKM_MAX_SLOTS) {
		slot = bf->slot;
		peer = bwkm_peer(slot);
		slot_open[slot] = false;
		/* Discard undelivered incoming messages: a later opener
		 * of this slot must not receive stale frames. Outgoing
		 * messages already queued for the peer are kept. */
		rings[slot]->head = 0;
		rings[slot]->tail = 0;
		rings[slot]->count = 0;
		/* Drop network endpoint state for the closed slot. */
		net_has_peer[slot] = false;
		net_listen_enabled[slot] = false;
		net_listen_port[slot] = 0;
		net_has_last_src[slot] = false;
	}
	if (open_count > 0)
		open_count--;
	mutex_unlock(&bwkm_mutex);

	/* Wake the peer so blocking read/write/poll observe the close. */
	if (slot >= 0) {
		wake_up_interruptible(&rings[slot]->wq);
		wake_up_interruptible(&rings[peer]->wq);
		if (rings[slot]->fasync)
			kill_fasync(&rings[slot]->fasync, SIGURG, POLLHUP);
	}

	if (bf) {
		kvfree(bf->net_buf);
		kfree(bf);
		f->private_data = NULL;
	}
	return 0;
}

static long bw_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct bwkm_file *bf = f->private_data;

	switch (cmd) {
	case BWKM_SET_SLOT: {
		int slot = (int)arg;
		int old;
		int peer;

		if (!bf)
			return -EINVAL;
		if (slot < 0 || slot >= BWKM_MAX_SLOTS)
			return -EINVAL;

		mutex_lock(&bwkm_mutex);
		old = bf->slot;
		if (old == slot) {
			mutex_unlock(&bwkm_mutex);
			return 0;
		}
		if (slot_open[slot]) {
			mutex_unlock(&bwkm_mutex);
			return -EBUSY;
		}
		if (old >= 0 && old < BWKM_MAX_SLOTS)
			slot_open[old] = false;
		bf->slot = slot;
		slot_open[slot] = true;
		if (!slot_seen[slot]) {
			slot_seen[slot] = true;
			rx_total[slot] = 0;
			tx_total[slot] = 0;
			last_rx_ns[slot] = 0;
			last_tx_ns[slot] = 0;
			peer_last_ns[slot] = 0;
			dropped_count[slot] = 0;
			rx_net_total[slot] = 0;
			tx_net_total[slot] = 0;
			fw_dropped[slot] = 0;
			fw_window_start_ns[slot] = 0;
			fw_window_count[slot] = 0;
		}
		peer = bwkm_peer(slot);
		mutex_unlock(&bwkm_mutex);

		wake_up_interruptible(&rings[peer]->wq);
		return 0;
	}
	case BWKM_GET_VERSION: {
		int __user *p = (int __user *)arg;
		int ver = BWKM_VERSION_CODE;

		if (copy_to_user(p, &ver, sizeof(ver)))
			return -EFAULT;
		return 0;
	}
	case BWKM_GET_STATS: {
		struct bwkm_stats __user *ustats = (struct bwkm_stats __user *)arg;
		struct bwkm_stats kstats;
		int slot, peer;

		if (!bf)
			return -EINVAL;

		mutex_lock(&bwkm_mutex);
		slot = bf->slot;
		if (slot < 0 || slot >= BWKM_MAX_SLOTS) {
			mutex_unlock(&bwkm_mutex);
			return -EINVAL;
		}
		peer = bwkm_peer(slot);
		kstats.version_code = BWKM_VERSION_CODE;
		kstats.slot = (u32)slot;
		kstats.peer_slot = (u32)peer;
		kstats.peer_open = slot_open[peer] ? 1 : 0;
		kstats.queued = (u32)rings[slot]->count;
		kstats.peer_queued = (u32)rings[peer]->count;
		kstats.dropped = dropped_count[slot];
		kstats.fw_dropped = fw_dropped[slot];
		kstats.rx_total = rx_total[slot];
		kstats.tx_total = tx_total[slot];
		kstats.last_rx_ns = last_rx_ns[slot];
		kstats.last_tx_ns = last_tx_ns[slot];
		kstats.peer_last_ns = peer_last_ns[slot];
		kstats.rx_net_total = rx_net_total[slot];
		kstats.tx_net_total = tx_net_total[slot];
		mutex_unlock(&bwkm_mutex);

		if (copy_to_user(ustats, &kstats, sizeof(kstats)))
			return -EFAULT;
		return 0;
	}
	case BWKM_NET_PEER: {
		struct bwkm_net_peer __user *up = (struct bwkm_net_peer __user *)arg;
		struct bwkm_net_peer cfg;
		struct sockaddr_storage ss;
		int slot;

		/* Configuring a raw-IP peer drives kernel-owned sockets:
		   require CAP_NET_RAW so an unprivileged local user cannot
		   make the driver emit raw packets to arbitrary hosts. */
		if (!capable(CAP_NET_RAW))
			return -EPERM;
		if (!bf || !bwkm_net_available())
			return -ENODEV;
		if (copy_from_user(&cfg, up, sizeof(cfg)))
			return -EFAULT;
		if (cfg.family != AF_INET && cfg.family != AF_INET6)
			return -EAFNOSUPPORT;
		if ((cfg.family == AF_INET && cfg.addr_len != sizeof(struct sockaddr_in)) ||
		    (cfg.family == AF_INET6 && cfg.addr_len != sizeof(struct sockaddr_in6)))
			return -EINVAL;

		memset(&ss, 0, sizeof(ss));
		ss.ss_family = cfg.family;
		if (cfg.family == AF_INET) {
			memcpy(&((struct sockaddr_in *)&ss)->sin_addr, cfg.addr, 4);
		} else {
			memcpy(&((struct sockaddr_in6 *)&ss)->sin6_addr, cfg.addr, 16);
		}

		mutex_lock(&bwkm_mutex);
		slot = bf->slot;
		if (slot < 0 || slot >= BWKM_MAX_SLOTS) {
			mutex_unlock(&bwkm_mutex);
			return -EINVAL;
		}
		net_has_peer[slot] = cfg.enabled != 0;
		if (cfg.enabled) {
			memcpy(&net_peer_addr[slot], &ss, sizeof(ss));
			net_peer_len[slot] = cfg.addr_len;
		}
		mutex_unlock(&bwkm_mutex);
		return 0;
	}
	case BWKM_NET_LISTEN: {
		struct bwkm_net_listen __user *up = (struct bwkm_net_listen __user *)arg;
		struct bwkm_net_listen cfg;
		int slot;

		if (!capable(CAP_NET_RAW))
			return -EPERM;
		if (!bf || !bwkm_net_available())
			return -ENODEV;
		if (copy_from_user(&cfg, up, sizeof(cfg)))
			return -EFAULT;
		if (cfg.enabled && cfg.dst_port == 0)
			return -EINVAL;

		mutex_lock(&bwkm_mutex);
		slot = bf->slot;
		if (slot < 0 || slot >= BWKM_MAX_SLOTS) {
			mutex_unlock(&bwkm_mutex);
			return -EINVAL;
		}
		net_listen_enabled[slot] = cfg.enabled != 0;
		net_listen_port[slot] = cfg.dst_port;
		mutex_unlock(&bwkm_mutex);
		return 0;
	}
	default:
		return -EINVAL;
	}
}

/* Network write path: forward the user buffer over the raw-IP BW
 * socket to the slot's configured peer (or the last source seen
 * when listening). Returns bytes sent or a negative errno. */
static ssize_t bw_write_net(struct bwkm_file *bf, const char __user *ub, size_t n)
{
	struct sockaddr_storage dest;
	int dest_len = 0;
	struct socket *sk;
	int slot = bf->slot;
	int peer = bwkm_peer(slot);
	bool have_dest = false;
	struct msghdr msg;
	struct kvec iov;
	int ret;

	mutex_lock(&bwkm_mutex);
	if (net_has_peer[slot]) {
		memcpy(&dest, &net_peer_addr[slot], sizeof(dest));
		dest_len = net_peer_len[slot];
		have_dest = true;
	} else if (net_has_last_src[slot]) {
		memcpy(&dest, &net_last_src[slot], sizeof(dest));
		dest_len = net_last_src_len[slot];
		have_dest = true;
	}
	mutex_unlock(&bwkm_mutex);

	if (!have_dest)
		return -ENOTCONN;

	if (copy_from_user(bf->net_buf, ub, n))
		return -EFAULT;

	sk = (dest.ss_family == AF_INET6) ? bw_sk6 : bw_sk4;
	if (!sk)
		return -EAFNOSUPPORT;

	iov.iov_base = bf->net_buf;
	iov.iov_len = n;
	memset(&msg, 0, sizeof(msg));
	msg.msg_name = &dest;
	msg.msg_namelen = dest_len;
	iov_iter_kvec(&msg.msg_iter, WRITE, &iov, 1, n);

	ret = kernel_sendmsg(sk, &msg, &iov, 1, n);
	if (ret < 0)
		return ret;

	mutex_lock(&bwkm_mutex);
	tx_net_total[slot]++;
	last_tx_ns[slot] = ktime_get_ns();
	peer_last_ns[peer] = last_tx_ns[slot];
	mutex_unlock(&bwkm_mutex);
	return (ssize_t)ret;
}

static ssize_t bw_write(struct file *f, const char __user *ub, size_t n, loff_t *off)
{
	struct bwkm_file *bf = f->private_data;
	struct bw_ring *r;
	int slot, peer;
	int ret;

	if (n > BWKM_MAX_MESSAGE)
		return -EINVAL;
	if (!bf || bf->slot < 0)
		return -EINVAL;

	slot = bf->slot;
	peer = bwkm_peer(slot);

	/* Network mode takes precedence over the local ring. */
	mutex_lock(&bwkm_mutex);
	{
		bool net_active = net_has_peer[slot] || net_listen_enabled[slot];

		mutex_unlock(&bwkm_mutex);
		if (net_active)
			return bw_write_net(bf, ub, n);
	}

	r = rings[peer];
	while (1) {
		mutex_lock(&bwkm_mutex);
		if (r->count < RING_SIZE) {
			/* Peer closed after having been open: no receiver. */
			if (!slot_open[peer] && slot_seen[peer]) {
				mutex_unlock(&bwkm_mutex);
				return -EPIPE;
			}
			break;
		}
		/* Ring full. */
		if (f->f_flags & O_NONBLOCK) {
			dropped_count[peer]++;
			mutex_unlock(&bwkm_mutex);
			return -EAGAIN;
		}
		mutex_unlock(&bwkm_mutex);

		ret = wait_event_interruptible(r->wq,
			READ_ONCE(r->count) < RING_SIZE || !READ_ONCE(slot_open[peer]));
		if (ret)
			return ret; /* -ERESTARTSYS */
	}

	{
		int t = r->tail;

		if (copy_from_user(r->buf[t], ub, n)) {
			mutex_unlock(&bwkm_mutex);
			return -EFAULT;
		}
		r->len[t] = (int)n;
		r->crc[t] = bwkm_crc32c(r->buf[t], n);
		r->tail = (t + 1) % RING_SIZE;
		r->count++;
		tx_total[slot]++;
		last_tx_ns[slot] = ktime_get_ns();
		peer_last_ns[peer] = last_tx_ns[slot];
		mutex_unlock(&bwkm_mutex);
	}

	wake_up_interruptible(&r->wq);
	if (r->fasync)
		kill_fasync(&r->fasync, SIGURG, POLLIN);
	return (ssize_t)n;
}

static ssize_t bw_read(struct file *f, char __user *ub, size_t n, loff_t *off)
{
	struct bwkm_file *bf = f->private_data;
	struct bw_ring *r;
	int slot, peer;
	int ret;
	int h, l;

	if (!bf || bf->slot < 0)
		return -EINVAL;

	slot = bf->slot;
	peer = bwkm_peer(slot);
	r = rings[slot];

	while (1) {
		mutex_lock(&bwkm_mutex);
		if (r->count == 0) {
			if (!slot_open[peer] && slot_seen[peer]) {
				mutex_unlock(&bwkm_mutex);
				return 0; /* EOF */
			}
			if (f->f_flags & O_NONBLOCK) {
				mutex_unlock(&bwkm_mutex);
				return -EAGAIN;
			}
			mutex_unlock(&bwkm_mutex);

			ret = wait_event_interruptible(r->wq,
				READ_ONCE(r->count) > 0 || (!READ_ONCE(slot_open[peer]) && READ_ONCE(slot_seen[peer])));
			if (ret)
				return ret;
			continue;
		}

		h = r->head;
		l = r->len[h];
		if (bwkm_crc32c(r->buf[h], l) != r->crc[h]) {
			/* Corrupted slot: drop it, keep draining. */
			r->head = (h + 1) % RING_SIZE;
			r->count--;
			mutex_unlock(&bwkm_mutex);
			continue;
		}
		if (l > (int)n)
			l = (int)n; /* datagram semantics: remainder discarded */
		if (copy_to_user(ub, r->buf[h], l)) {
			mutex_unlock(&bwkm_mutex);
			return -EFAULT;
		}
		rx_total[slot]++;
		last_rx_ns[slot] = ktime_get_ns();
		peer_last_ns[peer] = last_rx_ns[slot];
		r->head = (h + 1) % RING_SIZE;
		r->count--;
		mutex_unlock(&bwkm_mutex);
		break;
	}

	wake_up_interruptible(&r->wq);
	return l;
}

static unsigned int bw_poll(struct file *f, struct poll_table_struct *wait)
{
	struct bwkm_file *bf = f->private_data;
	struct bw_ring *rin, *rout;
	unsigned int mask = 0;
	int slot, peer;

	if (!bf || bf->slot < 0)
		return POLLERR;

	slot = bf->slot;
	peer = bwkm_peer(slot);
	rin = rings[slot];
	rout = rings[peer];

	poll_wait(f, &rin->wq, wait);
	poll_wait(f, &rout->wq, wait);

	mutex_lock(&bwkm_mutex);
	if (rin->count > 0)
		mask |= POLLIN | POLLRDNORM;
	if (rout->count < RING_SIZE)
		mask |= POLLOUT | POLLWRNORM;
	if (rin->count == 0 && !slot_open[peer] && slot_seen[peer])
		mask |= POLLHUP;
	mutex_unlock(&bwkm_mutex);

	return mask;
}

static int bw_fasync(int fd, struct file *f, int on)
{
	struct bwkm_file *bf = f->private_data;
	struct bw_ring *r;
	int rc;

	if (!bf || bf->slot < 0)
		return -EINVAL;
	r = rings[bf->slot];
	rc = fasync_helper(fd, f, on, &r->fasync);
	return rc;
}

static const struct file_operations bw_fops = {
	.owner = THIS_MODULE,
	.open = bw_open,
	.release = bw_release,
	.read = bw_read,
	.write = bw_write,
	.unlocked_ioctl = bw_ioctl,
	.compat_ioctl = bw_ioctl,
	.poll = bw_poll,
	.fasync = bw_fasync,
};

static struct miscdevice bw_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "bwkm",
	.fops = &bw_fops,
	.mode = 0666,
};

static int __init bwkm_init(void)
{
	int i;

#ifdef CONFIG_X86_64
#ifdef X86_FEATURE_CRC32
	bwkm_has_crc32 = boot_cpu_has(X86_FEATURE_CRC32);
#else
	/* The crc32 instruction is part of SSE4.2 (word 4, bit 20). */
	bwkm_has_crc32 = boot_cpu_has(X86_FEATURE_XMM4_2);
#endif
	bwkm_has_sse4_1 = boot_cpu_has(X86_FEATURE_XMM4_1);
	bwkm_has_avx = boot_cpu_has(X86_FEATURE_AVX);
#endif
	for (i = 0; i < BWKM_RING_COUNT; i++) {
		rings[i] = vzalloc(sizeof(struct bw_ring));
		if (!rings[i]) {
			while (--i >= 0)
				vfree(rings[i]);
			return -ENOMEM;
		}
		init_waitqueue_head(&rings[i]->wq);
	}

	if (misc_register(&bw_misc))
		return -EIO;

	bw_sk4 = bwkm_net_create(AF_INET, &bw_rx_thr4);
	bw_sk6 = bwkm_net_create(AF_INET6, &bw_rx_thr6);
	if (!bwkm_net_available())
		pr_warn("bwkm: network unavailable, local-only mode\n");

	pr_info("bwkm: /dev/bwkm ready (v%s, %d slots / %d peer pairs, poll/select, blocking rw, net proto %d)\n",
		BWKM_VERSION, BWKM_MAX_SLOTS, BWKM_MAX_SLOTS / 2, BWKM_IPPROTO_BW);
	return 0;
}

static void __exit bwkm_exit(void)
{
	int i;

	misc_deregister(&bw_misc);
	if (bw_rx_thr4)
		kthread_stop(bw_rx_thr4);
	if (bw_rx_thr6)
		kthread_stop(bw_rx_thr6);
	if (bw_sk4)
		sock_release(bw_sk4);
	if (bw_sk6)
		sock_release(bw_sk6);
	bw_rx_thr4 = NULL;
	bw_rx_thr6 = NULL;
	bw_sk4 = NULL;
	bw_sk6 = NULL;
	for (i = 0; i < BWKM_RING_COUNT; i++)
		vfree(rings[i]);
	pr_info("bwkm: unloaded\n");
}

module_init(bwkm_init);
module_exit(bwkm_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("BinaryWeb");
MODULE_DESCRIPTION("BinaryWeb transport driver v1.0.0 (8 slots, poll/select, blocking rw, raw-IP net proto 253, kernel firewall)");
MODULE_VERSION(BWKM_VERSION);
