/* Secure memory zero (x86_64) — non-elidable, uses volatile memset-like loop.
 * void bw_secure_zero_x86_64(void *ptr, size_t n);
 */
.text
.globl bw_secure_zero_x86_64
.type bw_secure_zero_x86_64, @function
bw_secure_zero_x86_64:
    testq   %rsi, %rsi
    je      .Lret
.Lloop:
    movb    $0, (%rdi)
    incq    %rdi
    decq    %rsi
    jne     .Lloop
.Lret:
    ret
.size bw_secure_zero_x86_64, .-bw_secure_zero_x86_64
.section .note.GNU-stack,"",@progbits