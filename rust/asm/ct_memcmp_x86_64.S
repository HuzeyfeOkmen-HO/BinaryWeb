/* Constant-time memory compare (x86_64).
 * int bw_ct_memcmp_x86_64(const uint8_t *a, const uint8_t *b, size_t n);
 * Returns 0 if equal, non-zero otherwise. No early exit (constant-time).
 */
.text
.globl bw_ct_memcmp_x86_64
.type bw_ct_memcmp_x86_64, @function
bw_ct_memcmp_x86_64:
    xorl    %eax, %eax          /* result = 0 */
    testq   %rdx, %rdx
    je      .Lret
.Lloop:
    movzbl  (%rdi), %ecx
    movzbl  (%rsi), %r8d
    xorl    %ecx, %r8d
    orl     %r8d, %eax          /* accumulate diff */
    incq    %rdi
    incq    %rsi
    decq    %rdx
    jne     .Lloop
.Lret:
    ret
.size bw_ct_memcmp_x86_64, .-bw_ct_memcmp_x86_64
.section .note.GNU-stack,"",@progbits