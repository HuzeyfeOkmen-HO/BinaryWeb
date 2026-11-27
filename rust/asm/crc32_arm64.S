/* BWA CRC32 (ARM64) — hardware CRC32 instructions.
 * uint32_t bwa_crc32_arm64(const uint8_t *data, size_t len);
 */
.text
.globl bwa_crc32_arm64
.type bwa_crc32_arm64, @function
bwa_crc32_arm64:
    mov     w0, #0xffffffff
    cbz     x1, .Ldone
.Lloop:
    ldrb    w2, [x0], #1
    crc32b  w0, w0, w2
    subs    x1, x1, #1
    bne     .Lloop
.Ldone:
    eor     w0, w0, #0xffffffff
    ret
.size bwa_crc32_arm64, .-bwa_crc32_arm64
.section .note.GNU-stack,"",@progbits