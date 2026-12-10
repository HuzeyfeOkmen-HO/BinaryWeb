/*
 * libbwsc — BinaryWeb Security C API
 * 
 * Hardware-accelerated cryptographic primitives:
 * - AEAD: AES-256-GCM (AES-NI/NEON) and XChaCha20-Poly1305 (portable+NEON)
 * - KEM: ML-KEM-1024 (OpenSSL)
 * - Signatures: ML-DSA-65 (OpenSSL)
 * - Hash: SHA-256, CRC32C (hardware accelerated)
 * - Secure memory allocation
 */

#ifndef BWC_BW_SECURITY_H
#define BWC_BW_SECURITY_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Constants and Types
 * ============================================================================ */

#define BW_SECURITY_KEY_SIZE        32U
#define BW_SECURITY_NONCE_SIZE      24U   /* Max nonce (XChaCha20) */
#define BW_SECURITY_TAG_SIZE        16U
#define BW_SECURITY_PUBLIC_KEY_SIZE 1568U  /* ML-KEM-1024 public key */
#define BW_SECURITY_SECRET_KEY_SIZE 3168U  /* ML-KEM-1024 secret key */
#define BW_SECURITY_SIGN_PK_SIZE    1952U  /* ML-DSA-65 public key */
#define BW_SECURITY_SIGN_SK_SIZE    4032U  /* ML-DSA-65 secret key */
#define BW_SECURITY_SHARED_SECRET_SIZE 32U
#define BW_SECURITY_SIGNATURE_SIZE  3309U  /* ML-DSA-65 signature */
#define BW_SECURITY_NODE_ID_SIZE    32U

/* AEAD cipher types */
typedef enum {
    BW_CIPHER_AES_256_GCM        = 1,  /* AES-256-GCM (AES-NI/NEON) */
    BW_CIPHER_XCHACHA20_POLY1305 = 2,  /* XChaCha20-Poly1305 (portable+NEON) */
} BwCipherType;

/* Security key pair (ML-KEM-1024 + ML-DSA-65) */
typedef struct {
    uint8_t public_key[1568];      /* ML-KEM-1024 public key */
    uint8_t secret_key[3168];      /* ML-KEM-1024 secret key */
    uint8_t sign_public_key[1952]; /* ML-DSA-65 public key */
    uint8_t sign_secret_key[4032]; /* ML-DSA-65 secret key */
    uint8_t node_id[32];           /* SHA-256(sign_public_key) */
} BwSecurityKeyPair;

typedef struct {
    uint8_t key[32];
    uint64_t creation_time;
    uint64_t bytes_encrypted;
} BwSecuritySessionKey;

typedef struct {
    uint8_t nonce[24];
    uint64_t counter;
} BwSecurityNonce;

typedef struct {
    uint8_t ciphertext[1568];
    size_t ciphertext_length;
} BwSecurityEncapsulatedSecret;

typedef struct {
    uint8_t signature[3309];
    size_t signature_length;
} BwSecuritySignature;

/* ============================================================================
 * AEAD (Authenticated Encryption with Associated Data)
 * ============================================================================ */

/* AES-256-GCM (hardware accelerated: AES-NI / NEON) */
int bw_security_encrypt_aes256gcm(
    const uint8_t *key,           /* 32 bytes */
    const uint8_t *nonce,         /* 12 bytes */
    const uint8_t *ad,            /* optional AAD */
    size_t adlen,                 /* AAD length */
    const uint8_t *pt,            /* plaintext */
    size_t ptlen,                 /* plaintext length */
    uint8_t *ct,                  /* ciphertext output (ptlen + 16) */
    uint8_t *tag                  /* 16-byte tag */
);

int bw_security_decrypt_aes256gcm(
    const uint8_t *key,
    const uint8_t *nonce,
    const uint8_t *ad,
    size_t adlen,
    const uint8_t *ct,
    size_t ctlen,
    const uint8_t *tag,
    uint8_t *pt
);

/* XChaCha20-Poly1305 (portable + NEON optimized) */
int bw_security_encrypt_xchacha20(
    const uint8_t *key,
    const uint8_t *nonce,
    const uint8_t *ad,
    size_t adlen,
    const uint8_t *pt,
    size_t ptlen,
    uint8_t *ct,
    uint8_t *tag
);

int bw_security_decrypt_xchacha20(
    const uint8_t *key,
    const uint8_t *nonce,
    const uint8_t *ad,
    size_t adlen,
    const uint8_t *ct,
    size_t ctlen,
    const uint8_t *tag,
    uint8_t *pt
);

/* Generic AEAD with cipher selection */
int bw_security_encrypt_aead(
    int cipher_type,
    const uint8_t *key,
    const uint8_t *nonce,
    const uint8_t *ad,
    size_t adlen,
    const uint8_t *pt,
    size_t ptlen,
    uint8_t *ct,
    uint8_t *tag
);

int bw_security_decrypt_aead(
    int cipher_type,
    const uint8_t *key,
    const uint8_t *nonce,
    const uint8_t *ad,
    size_t adlen,
    const uint8_t *ct,
    size_t ctlen,
    const uint8_t *tag,
    uint8_t *pt
);

/* ============================================================================
 * Hash and Utility Functions
 * ============================================================================ */

/* SHA-256 */
void bwsc_sha256(uint8_t *out, const uint8_t *data, size_t len);

/* CRC32C (Castagnoli) - hardware accelerated */
uint32_t bwsc_crc32(const uint8_t *data, size_t len);

/* Verify CRC32C (constant-time) */
int bwsc_verify_crc32(const uint8_t *data, size_t len, uint32_t expected);

/* Constant-time memory comparison */
int bwsc_ct_eq(const uint8_t *a, size_t alen, const uint8_t *b, size_t blen);

/* Secure zero (non-elidable) */
void bwsc_secure_zero(void *ptr, size_t len);

/* Secure zero (pointer version) */
void bwsc_secure_zero_ptr(void *ptr, size_t len);

/* ============================================================================
 * Secure Memory Allocation
 * ============================================================================ */

/* Allocate zeroed, 16-byte aligned memory */
void *bw_security_secure_alloc(size_t size);

/* Secure free with zeroization */
void bw_security_secure_free(void *ptr);

/* Secure zero (non-elidable) */
void bw_security_secure_zero(void *ptr, size_t len);

/* Secure zero (pointer version) */
void bw_security_secure_zero_ptr(void *ptr, size_t len);

/* ============================================================================
 * Post-Quantum Key Encapsulation (ML-KEM-1024)
 * ============================================================================
 */

/* (key sizes / BwSecurityKeyPair defined above) */

/* Generate ML-KEM-1024 keypair */
uint8_t bw_security_generate_keypair(void *kp);

/* Derive node ID from public key (SHA-256) */
uint8_t bw_security_derive_node_id(const uint8_t *pk, size_t len, uint8_t *out);

/* Encapsulate to a public key */
uint8_t bw_security_encapsulate(const uint8_t *pk, void *encapsulated, uint8_t *shared_secret);

/* Decapsulate with secret key */
uint8_t bw_security_decapsulate(const uint8_t *sk, const void *encapsulated, uint8_t *shared_secret);

/* Derive session key from shared secret */
uint8_t bw_security_derive_session_key(const uint8_t *ss, void *session_key);

/* Rotate session key */
uint8_t bw_security_rotate_session_key(void *session_key);

/* Generate nonce */
uint8_t bw_security_generate_nonce(void *nonce);

/* ============================================================================
 * Post-Quantum Signatures (ML-DSA-65)
 * ============================================================================
 * (key sizes and BwSecuritySignature defined above)
 */

/* Generate ML-DSA-65 keypair */
uint8_t bw_security_sign_generate_keypair(uint8_t *pk, uint8_t *sk);

/* Sign a message */
uint8_t bw_security_sign(const uint8_t *sk, const uint8_t *msg, size_t ml, uint8_t *sig);

/* Verify a signature */
uint8_t bw_security_verify(const uint8_t *pk, const uint8_t *msg, size_t ml, const uint8_t *sig);

/* ============================================================================
 * (Hash and Utility Functions are declared above)
 * ============================================================================ */

#ifdef __cplusplus
}
#endif

#endif /* BWC_BW_SECURITY_H */
