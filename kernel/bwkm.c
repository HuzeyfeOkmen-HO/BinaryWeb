// bwkm — BinaryWeb same-host transport: directional ring (write→other endpoint).
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/wait.h>

#define BWKM_VERSION "0.4.0"
#define RING_SIZE 64
#define BWKM_SET_SLOT _IOW('B', 1, int)

struct bw_ring {
    uint8_t buf[RING_SIZE][2048];
    int len[RING_SIZE];
    int head, tail, count;
    wait_queue_head_t wq;
};
static struct bw_ring *rings[2]; /* 0: server->client, 1: client->server */
static int open_count;

static int bw_open(struct inode *i, struct file *f) {
    f->private_data = (void *)(long)0;
    return 0;
}
static int bw_release(struct inode *i, struct file *f) { return 0; }

static long bw_ioctl(struct file *f, unsigned int cmd, unsigned long arg) {
    if (cmd == BWKM_SET_SLOT) { f->private_data = (void *)(long)(int)arg; return 0; }
    return -EINVAL;
}

static ssize_t bw_write(struct file *f, const char __user *ub, size_t n, loff_t *off) {
    if (n > 2048) return -EINVAL;
    int slot = (int)(long)f->private_data;
    struct bw_ring *r = rings[slot ^ 1]; /* deliver to other endpoint */
    if (r->count >= RING_SIZE) return -EAGAIN;
    int t = r->tail;
    if (copy_from_user(r->buf[t], ub, n)) return -EFAULT;
    r->len[t] = n; r->tail = (t+1)%RING_SIZE; r->count++;
    wake_up(&r->wq);
    return n;
}

static ssize_t bw_read(struct file *f, char __user *ub, size_t n, loff_t *off) {
    int slot = (int)(long)f->private_data;
    struct bw_ring *r = rings[slot];
    if (r->count == 0) return -EAGAIN; /* non-blocking */
    int h = r->head; int l = r->len[h]; if (l > (int)n) l = n;
    if (copy_to_user(ub, r->buf[h], l)) return -EFAULT;
    r->head = (h+1)%RING_SIZE; r->count--;
    wake_up(&r->wq);
    return l;
}

static const struct file_operations bw_fops = {
    .owner=THIS_MODULE,.open=bw_open,.release=bw_release,.read=bw_read,.write=bw_write,.unlocked_ioctl=bw_ioctl,
};
static struct miscdevice bw_misc = { .minor=MISC_DYNAMIC_MINOR,.name="bwkm",.fops=&bw_fops };

static int __init bwkm_init(void) {
    for (int i=0;i<2;i++){ rings[i]=kzalloc(sizeof(struct bw_ring),GFP_KERNEL); if(!rings[i])return -ENOMEM; init_waitqueue_head(&rings[i]->wq); }
    open_count = 0;
    if (misc_register(&bw_misc)) return -EIO;
    pr_info("bwkm: /dev/bwkm ready (v%s, directional)\n", BWKM_VERSION);
    return 0;
}
static void __exit bwkm_exit(void){ misc_deregister(&bw_misc); for(int i=0;i<2;i++)kfree(rings[i]); pr_info("bwkm: unloaded\n"); }

module_init(bwkm_init); module_exit(bwkm_exit);
MODULE_LICENSE("GPL"); MODULE_AUTHOR("BinaryWeb");
MODULE_DESCRIPTION("BinaryWeb same-host directional BW transport (loadable)");
MODULE_VERSION(BWKM_VERSION);