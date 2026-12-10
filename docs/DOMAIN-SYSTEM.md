# BW Domain System — design proposal v0.1

## Name and URI model

- Canonical site identity: `bw.binaryweb.com`
- User-facing URL requested for the first site: `https://bw.binaryweb.com`
- Native BW URI form: `bw://bw.binaryweb.com/`
- BW browsers should recognize `bw://` as a first-class scheme and resolve the host through the BW Resolver, not conventional DNS.
- For the exact `https://bw.binaryweb.com` string, a BW browser may apply a configured BW-first resolution policy before conventional HTTPS fallback. A standard browser will use normal DNS and TLS for `https://`; it cannot discover a private BW registry by itself.

## Resolver flow

1. Parse and canonicalize the host (lowercase ASCII / IDNA policy to be specified).
2. Check an explicitly trusted local registry/cache.
3. For public names, query the future BW naming service using an authenticated, versioned protocol.
4. Verify the signed record, validity window, publisher key and package digest.
5. Fetch the BW site package over an authenticated transport (E2EE: ML-KEM handshake + AES-256-GCM), verify digest/signature, then pass it to the browser's sandboxed runtime.
6. Never silently fall back from an invalid signed BW record to an unrelated site.

## Security boundaries

`domains.bwreg` is only a development fixture. It is plain text and has no authentication, cryptographic signature, revocation, or global consensus. Do not treat it as a production domain system. The CRC32C in a package is for accidental corruption only; it is not a signature. A global BW Resolver needs a threat model, key rotation, anti-replay rules, privacy analysis, abuse handling, and a secure update process before deployment.

## Domain availability

The project code cannot register `binaryweb.com`, configure public DNS, provision a TLS certificate, or publish a website on the user's behalf. The hostname in this repository is a target identity, not evidence that the domain or HTTPS endpoint is active.

Transport: the BW Resolver will use the BW Protocol (ML-KEM + AES-256-GCM over bwkm raw-IP proto 253) for authenticated record lookups.
