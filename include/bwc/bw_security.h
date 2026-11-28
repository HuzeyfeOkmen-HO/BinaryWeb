/* bw_security.h — declarations only. Implementation is in Rust (bwsc.rs / libbwsc).
 * Memory-critical crypto is Rust with optimization disabled for safety.
 */
#ifndef BWC_BW_SECURITY_H
#define BWC_BW_SECURITY_H

#include "bwc/common.h"
#include <stddef.h>
#include <stdint.h>

#define BW_SECURITY_KEY_SIZE 32U
#define BW_SECURITY_NONCE_SIZE 24U
#define BW_SECURITY_TAG_SIZE 16U
#define BW_SECURITY_PUBLIC_KEY_SIZE 1568U
#define BW_SECURITY_SECRET_KEY_SIZE 3168U
#define BW_SECURITY_SHARED_SECRET_SIZE 32U
#define BW_SECURITY_SIGNATURE_SIZE 2592U
#define BW_SECURITY_NODE_ID_SIZE 32U

typedef struct {
    uint8_t public_key[BW_SECURITY_PUBLIC_KEY_SIZE];
    uint8_t secret_key[BW_SECURITY_SECRET_KEY_SIZE];
    uint8_t node_id[BW_SECURITY_NODE_ID_SIZE];
} BwSecurityKeyPair;

typedef struct {
    uint8_t key[BW_SECURITY_KEY_SIZE];
    uint64_t creation_time;
    uint64_t bytes_encrypted;
} BwSecuritySessionKey;

typedef struct {
    uint8_t ciphertext[BW_SECURITY_PUBLIC_KEY_SIZE + BW_SECURITY_SHARED_SECRET_SIZE];
    size_t ciphertext_length;
} BwSecurityEncapsulatedSecret;

typedef struct {
    uint8_t signature[BW_SECURITY_SIGNATURE_SIZE];
    size_t signature_length;
} BwSecuritySignature;

typedef struct {
    uint8_t nonce[BW_SECURITY_NONCE_SIZE];
    uint64_t counter;
} BwSecurityNonce;

/* Implemented in Rust (libbwsc). */
bool bw_security_generate_keypair(BwSecurityKeyPair *keypair);
bool bw_security_derive_node_id(const uint8_t *public_key, size_t public_key_length, uint8_t *node_id);
bool bw_security_encapsulate(const uint8_t *public_key, BwSecurityEncapsulatedSecret *encapsulated, uint8_t *shared_secret);
bool bw_security_decapsulate(const uint8_t *secret_key, const BwSecurityEncapsulatedSecret *encapsulated, uint8_t *shared_secret);
bool bw_security_sign(const BwSecurityKeyPair *keypair, const uint8_t *message, size_t message_length, BwSecuritySignature *signature);
bool bw_security_verify(const uint8_t *public_key, const uint8_t *message, size_t message_length, const BwSecuritySignature *signature);
bool bw_security_encrypt(const uint8_t *key, const BwSecurityNonce *nonce, const uint8_t *associated_data, size_t ad_length, const uint8_t *plaintext, size_t plaintext_length, uint8_t *ciphertext, uint8_t *tag);
bool bw_security_decrypt(const uint8_t *key, const BwSecurityNonce *nonce, const uint8_t *associated_data, size_t ad_length, const uint8_t *ciphertext, size_t ciphertext_length, const uint8_t *tag, uint8_t *plaintext);
bool bw_security_derive_session_key(const uint8_t *shared_secret, BwSecuritySessionKey *session_key);
bool bw_security_rotate_session_key(BwSecuritySessionKey *session_key);
bool bw_security_generate_nonce(BwSecurityNonce *nonce);
bool bw_security_constant_time_compare(const uint8_t *a, const uint8_t *b, size_t length);
void bw_security_secure_zero(void *ptr, size_t length);
uint8_t *bw_security_secure_alloc(size_t size);
void bw_security_secure_free(void *ptr);

#endif