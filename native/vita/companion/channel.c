// One authenticated local exchange per connection. No device discovery.
// Both endpoints contribute a fresh challenge before any encrypted records.
// Use the library's XChaCha20-Poly1305 with independent random record nonces.
#include "trail.h"
#include <string.h>

static const uint8_t magic[8] = {'D','A','O','-','V','C',1,0};

unsigned receive_frame(Channel *c)
{
    uint8_t length[4], nonce[24], tag[16];
    if (!transfer(c->fd, length, sizeof length, false)) return 0;
    unsigned n = little32(length);
    if (!n || n > CHUNK_BYTES || !transfer(c->fd, nonce, sizeof nonce, false) ||
        !transfer(c->fd, c->data, n, false) || !transfer(c->fd, tag, sizeof tag, false)) return 0;
    c->header[56] = 0;
    put32(c->header+57, c->rx++);
    put32(c->header+61, n);
    if (crypto_aead_unlock(c->data, tag, c->key, nonce, c->header, sizeof c->header, c->data, n))
        return 0;
    return n;
}

bool reply(Channel *c, const void *data, unsigned n)
{
    uint8_t length[4], nonce[24], tag[16];
    if (!n || n > CHUNK_BYTES || !random_data(nonce, sizeof nonce)) return false;
    put32(length, n);
    c->header[56] = 1;
    put32(c->header+57, c->tx++);
    put32(c->header+61, n);
    crypto_aead_lock(c->data, tag, c->key, nonce, c->header, sizeof c->header, data, n);
    return transfer(c->fd, length, sizeof length, true) &&
        transfer(c->fd, nonce, sizeof nonce, true) &&
        transfer(c->fd, c->data, n, true) && transfer(c->fd, tag, sizeof tag, true);
}

static void exchange(Channel *c)
{
    if (!read_exact(pairing, c->key, sizeof c->key) ||
        !crypto_verify32(c->key, (const uint8_t[32]){0})) {
        link_state("PAIR-READ", 0);
        return;
    }
    if (!transfer(c->fd, c->header, 32, false) || memcmp(c->header, magic, 8)) return;
    if (!random_data(c->header+32, 24)) { link_state("RANDOM", 0); return; }
    if (!transfer(c->fd, c->header+32, 24, true)) { link_state("GREETING", 0); return; }
    const unsigned size = receive_frame(c);
    if (size) {
        link_state("VERIFIED", 0);
        process_request(c, size);
    } else {
        link_state("RECORD", 0);
    }
}

void accept_session(Channel *c, int fd)
{
    c->fd = fd;
    c->rx = c->tx = 0;
    exchange(c);
    crypto_wipe(c, sizeof *c);
}
