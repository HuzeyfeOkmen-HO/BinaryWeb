#define _POSIX_C_SOURCE 200809L

/*
 * Copyright (C) 2026 Binary Web Compiler contributors
 *
 * This file is part of Binary Web Compiler (BWC).
 *
 * BWC is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * BWC is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with BWC. If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "bwc/bw_security.h"

#include <errno.h>
#include <sodium.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static_assert(crypto_aead_xchacha20poly1305_ietf_KEYBYTES == BW_SECURITY_KEY_SIZE,
              "XChaCha20 key size mismatch");
static_assert(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES == BW_SECURITY_NONCE_SIZE,
              "XChaCha20 nonce size mismatch");
static_assert(crypto_aead_xchacha20poly1305_ietf_ABYTES == BW_SECURITY_TAG_SIZE,
              "XChaCha20 tag size mismatch");
static_assert(crypto_auth_hmacsha256_KEYBYTES == BW_SECURITY_KEY_SIZE,
              "HMAC-SHA256 key size mismatch");
static_assert(crypto_auth_hmacsha256_BYTES == 32U,
              "HMAC-SHA256 output size mismatch");

static bool sodium_initialized = false;

static bool ensure_sodium_initialized(void)
{
    if (sodium_initialized) {
        return true;
    }
    if (sodium_init() < 0) {
        (void)fprintf(stderr, "bwc: libsodium initialization failed\n");
        return false;
    }
    sodium_initialized = true;
    return true;
}

bool bw_security_generate_keypair(BwSecurityKeyPair *const keypair)
{
    if (!ensure_sodium_initialized() || keypair == nullptr) {
        return false;
    }

    /* Generate Ed25519 key pair for signatures */
    if (crypto_sign_keypair(keypair->public_key, keypair->secret_key) != 0) {
        (void)fprintf(stderr, "bwc: failed to generate Ed25519 key pair\n");
        return false;
    }

    /* Derive node ID from public key */
    if (!bw_security_derive_node_id(keypair->public_key,
                                     crypto_sign_PUBLICKEYBYTES,
                                     keypair->node_id)) {
        return false;
    }

    return true;
}

bool bw_security_derive_node_id(const uint8_t *const public_key,
                                const size_t public_key_length,
                                uint8_t *const node_id)
{
    if (!ensure_sodium_initialized() || public_key == nullptr || node_id == nullptr) {
        return false;
    }

    /* Node ID = SHA-256(public_key) */
    crypto_hash_sha256(node_id, public_key, public_key_length);
    return true;
}

bool bw_security_encapsulate(const uint8_t *const public_key,
                             BwSecurityEncapsulatedSecret *const encapsulated,
                             uint8_t *const shared_secret)
{
    if (!ensure_sodium_initialized() || public_key == nullptr ||
        encapsulated == nullptr || shared_secret == nullptr) {
        return false;
    }

    /* For now, use X25519 for key exchange (upgrade to Kyber1024 when OQS is available) */
    uint8_t ephemeral_secret[crypto_scalarmult_SCALARBYTES];
    uint8_t ephemeral_public[crypto_scalarmult_BYTES];

    /* Generate ephemeral key pair */
    crypto_box_keypair(ephemeral_public, ephemeral_secret);

    /* Perform Diffie-Hellman */
    if (crypto_scalarmult(shared_secret, ephemeral_secret, public_key) != 0) {
        (void)fprintf(stderr, "bwc: key exchange failed\n");
        return false;
    }

    /* Encapsulate: ephemeral_public + hash(shared_secret) */
    (void)memcpy(encapsulated->ciphertext, ephemeral_public, crypto_scalarmult_BYTES);
    crypto_hash_sha256(encapsulated->ciphertext + crypto_scalarmult_BYTES,
                       shared_secret, crypto_scalarmult_BYTES);
    encapsulated->ciphertext_length = crypto_scalarmult_BYTES + 32U;

    return true;
}

bool bw_security_decapsulate(const uint8_t *const secret_key,
                             const BwSecurityEncapsulatedSecret *const encapsulated,
                             uint8_t *const shared_secret)
{
    if (!ensure_sodium_initialized() || secret_key == nullptr ||
        encapsulated == nullptr || shared_secret == nullptr) {
        return false;
    }

    if (encapsulated->ciphertext_length < crypto_scalarmult_BYTES) {
        (void)fprintf(stderr, "bwc: invalid encapsulated secret length\n");
        return false;
    }

    /* Extract ephemeral public key */
    const uint8_t *ephemeral_public = encapsulated->ciphertext;

    /* Perform Diffie-Hellman */
    if (crypto_scalarmult(shared_secret, secret_key, ephemeral_public) != 0) {
        (void)fprintf(stderr, "bwc: key exchange failed\n");
        return false;
    }

    /* Verify hash */
    uint8_t expected_hash[32];
    crypto_hash_sha256(expected_hash, shared_secret, crypto_scalarmult_BYTES);
    if (bw_security_constant_time_compare(encapsulated->ciphertext + crypto_scalarmult_BYTES,
                                          expected_hash, 32) == false) {
        (void)fprintf(stderr, "bwc: key exchange verification failed\n");
        return false;
    }

    return true;
}

bool bw_security_sign(const BwSecurityKeyPair *const keypair,
                      const uint8_t *const message, const size_t message_length,
                      BwSecuritySignature *const signature)
{
    if (!ensure_sodium_initialized() || keypair == nullptr ||
        message == nullptr || signature == nullptr) {
        return false;
    }

    if (message_length > SIZE_MAX - crypto_sign_BYTES) {
        (void)fprintf(stderr, "bwc: message too large for signing\n");
        return false;
    }

    /* Sign with Ed25519 */
    unsigned long long signature_length = 0;
    if (crypto_sign(signature->signature, &signature_length,
                    message, message_length, keypair->secret_key) != 0) {
        (void)fprintf(stderr, "bwc: signing failed\n");
        return false;
    }

    signature->signature_length = (size_t)signature_length;
    return true;
}

bool bw_security_verify(const uint8_t *const public_key,
                       const uint8_t *const message, const size_t message_length,
                       const BwSecuritySignature *const signature)
{
    if (!ensure_sodium_initialized() || public_key == nullptr ||
        message == nullptr || signature == nullptr) {
        return false;
    }

    uint8_t *opened_message = nullptr;
    unsigned long long opened_length = 0;

    if (message_length > SIZE_MAX - signature->signature_length) {
        return false;
    }

    /* Allocate buffer for message + signature */
    const size_t signed_length = message_length + signature->signature_length;
    uint8_t *signed_message = malloc(signed_length);
    if (signed_message == nullptr) {
        return false;
    }

    (void)memcpy(signed_message, signature->signature, signature->signature_length);
    (void)memcpy(signed_message + signature->signature_length,
                 message, message_length);

    const int result = crypto_sign_open(opened_message, &opened_length,
                                         signed_message, signed_length, public_key);

    free(signed_message);
    return result == 0;
}

bool bw_security_encrypt(const uint8_t *const key, const BwSecurityNonce *const nonce,
                        const uint8_t *const associated_data, const size_t ad_length,
                        const uint8_t *const plaintext, const size_t plaintext_length,
                        uint8_t *const ciphertext, uint8_t *const tag)
{
    if (!ensure_sodium_initialized() || key == nullptr || nonce == nullptr ||
        plaintext == nullptr || ciphertext == nullptr || tag == nullptr) {
        return false;
    }

    if (plaintext_length > SIZE_MAX - crypto_aead_xchacha20poly1305_ietf_ABYTES) {
        (void)fprintf(stderr, "bwc: plaintext too large for encryption\n");
        return false;
    }

    unsigned long long ciphertext_length = 0;
    const int result = crypto_aead_xchacha20poly1305_ietf_encrypt(
        ciphertext, &ciphertext_length,
        plaintext, plaintext_length,
        associated_data, ad_length,
        nullptr,  /* additional data is the AAD itself */
        nonce->nonce,
        key);

    if (result != 0) {
        (void)fprintf(stderr, "bwc: encryption failed\n");
        return false;
    }

    /* Extract tag (last 16 bytes) */
    const size_t tag_offset = ciphertext_length - crypto_aead_xchacha20poly1305_ietf_ABYTES;
    (void)memcpy(tag, ciphertext + tag_offset, crypto_aead_xchacha20poly1305_ietf_ABYTES);

    return true;
}

bool bw_security_decrypt(const uint8_t *const key, const BwSecurityNonce *const nonce,
                        const uint8_t *const associated_data, const size_t ad_length,
                        const uint8_t *const ciphertext, const size_t ciphertext_length,
                        const uint8_t *const tag, uint8_t *const plaintext)
{
    if (!ensure_sodium_initialized() || key == nullptr || nonce == nullptr ||
        ciphertext == nullptr || plaintext == nullptr || tag == nullptr) {
        return false;
    }

    /* Reconstruct ciphertext with tag */
    const size_t total_length = ciphertext_length + crypto_aead_xchacha20poly1305_ietf_ABYTES;
    uint8_t *full_ciphertext = malloc(total_length);
    if (full_ciphertext == nullptr) {
        return false;
    }

    (void)memcpy(full_ciphertext, ciphertext, ciphertext_length);
    (void)memcpy(full_ciphertext + ciphertext_length, tag,
                 crypto_aead_xchacha20poly1305_ietf_ABYTES);

    unsigned long long plaintext_length = 0;
    const int result = crypto_aead_xchacha20poly1305_ietf_decrypt(
        plaintext, &plaintext_length,
        nullptr,  /* no additional output */
        full_ciphertext, total_length,
        associated_data, ad_length,
        nonce->nonce,
        key);

    free(full_ciphertext);

    if (result != 0) {
        (void)fprintf(stderr, "bwc: decryption failed (authentication error)\n");
        return false;
    }

    return true;
}

bool bw_security_derive_session_key(const uint8_t *const shared_secret,
                                    BwSecuritySessionKey *const session_key)
{
    if (!ensure_sodium_initialized() || shared_secret == nullptr || session_key == nullptr) {
        return false;
    }

    /* HKDF-like derivation using SHA-256 */
    crypto_hash_sha256(session_key->key, shared_secret, BW_SECURITY_SHARED_SECRET_SIZE);

    /* Initialize metadata */
    session_key->creation_time = (uint64_t)time(nullptr);
    session_key->bytes_encrypted = 0U;

    return true;
}

bool bw_security_rotate_session_key(BwSecuritySessionKey *const session_key)
{
    if (!ensure_sodium_initialized() || session_key == nullptr) {
        return false;
    }

    /* Derive new key from old key */
    uint8_t new_key[BW_SECURITY_KEY_SIZE];
    crypto_hash_sha256(new_key, session_key->key, BW_SECURITY_KEY_SIZE);
    (void)memcpy(session_key->key, new_key, BW_SECURITY_KEY_SIZE);

    /* Reset counters */
    session_key->creation_time = (uint64_t)time(nullptr);
    session_key->bytes_encrypted = 0U;

    return true;
}

bool bw_security_generate_nonce(BwSecurityNonce *const nonce)
{
    if (!ensure_sodium_initialized() || nonce == nullptr) {
        return false;
    }

    randombytes_buf(nonce->nonce, BW_SECURITY_NONCE_SIZE);
    nonce->counter = 0U;
    return true;
}

bool bw_security_constant_time_compare(const uint8_t *const a, const uint8_t *const b,
                                       const size_t length)
{
    if (!ensure_sodium_initialized()) {
        return false;
    }
    return sodium_memcmp(a, b, length) == 0;
}

void bw_security_secure_zero(void *const ptr, const size_t length)
{
    if (ptr != nullptr && length > 0U) {
        sodium_memzero(ptr, length);
    }
}

uint8_t *bw_security_secure_alloc(const size_t size)
{
    if (!ensure_sodium_initialized()) {
        return nullptr;
    }
    return sodium_malloc(size);
}

void bw_security_secure_free(void *const ptr)
{
    if (ptr != nullptr) {
        sodium_free(ptr);
    }
}
