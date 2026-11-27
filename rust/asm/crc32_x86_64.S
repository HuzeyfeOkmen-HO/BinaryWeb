/* BWA CRC32 (x86_64) — hardware-accelerated via SSE4.2 CRC32 instruction.
 * uint32_t bwa_crc32_x86_64(const uint8_t *data, size_t len);
 * Uses the CRC32C (Castagnoli) polynomial, matching the site package checksum.
 */
.text
.globl bwa_crc32_x86_64
.type bwa_crc32_x86_64, @function
bwa_crc32_x86_64:
    movl    $0xffffffff, %eax      /* crc = ~0 */
    testq   %rsi, %rsi
    je      .Ldone
.Lloop:
    crc32b  (%rdi), %eax
    incq    %rdi
    decq    %rsi
    jne     .Lloop
.Ldone:
    notl    %eax
    ret
.size bwa_crc32_x86_64, .-bwa_crc32_x86_64
.section .note.GNU-stack,"",@progbits