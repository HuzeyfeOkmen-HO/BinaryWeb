/* Constant-time memory compare (ARM64).
 * int bw_ct_memcmp_arm64(const uint8_t *a, const uint8_t *b, size_t n);
 */
.text
.globl bw_ct_memcmp_arm64
.type bw_ct_memcmp_arm64, @function
bw_ct_memcmp_arm64:
    mov     w0, #0
    cbz     x2, .Lret
.Lloop:
    ldrb    w3, [x0], #1
    ldrb    w4, [x1], #1
    eor     w3, w3, w4
    orr     w0, w0, w3
    subs    x2, x2, #1
    bne     .Lloop
.Lret:
    ret
.size bw_ct_memcmp_arm64, .-bw_ct_memcmp_arm64
.section .note.GNU-stack,"",@progbits