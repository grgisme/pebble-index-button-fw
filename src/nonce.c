#include "nonce.h"

static uint32_t rotl32(uint32_t x, int b) { return (x << b) | (x >> (32 - b)); }

static uint32_t fmix32(uint32_t h)
{
    h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return h;
}

uint8_t nonce_next(nonce_state_t *st, uint32_t e0, uint32_t e1, uint32_t e2)
{
    int valid = (st->magic == NONCE_MAGIC);
    if (!valid) { st->magic = NONCE_MAGIC; st->count = 0; }
    uint32_t h = fmix32(e0 ^ rotl32(e1, 11) ^ rotl32(e2, 21) ^ (st->count * 0x9E3779B9u));
    uint8_t r = (uint8_t)(h >> 8);
    uint8_t n = valid ? (uint8_t)(st->prev + 1u + (uint8_t)(r % 255u)) : r;
    st->prev = n;
    st->count++;
    return n;
}
