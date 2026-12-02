#include "sha256.h"

#define BLOCK_SIZE 64
#define LENGTH_SIZE 8
#define STATE_WORDS 8
#define SCHEDULE_WORDS 64
#define BLOCK_WORDS 16
#define WORD_SIZE 4
#define BITS_PER_BYTE 8
#define PADDING_START 0x80

/* The first 32 bits of the fractional parts of the cube roots of the first 64 primes. */
static const uint32_t K[SCHEDULE_WORDS] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

/* The first 32 bits of the fractional parts of the square roots of the first 8 primes. */
static const uint32_t INITIAL_STATE[STATE_WORDS] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
};

static uint32_t rotr(uint32_t value, unsigned bits) {
  return (value >> bits) | (value << (32 - bits));
}

/* Mix one 64-byte block into the state. */
static void compress(uint32_t state[STATE_WORDS], const uint8_t block[BLOCK_SIZE]) {
  uint32_t w[SCHEDULE_WORDS];

  /* The first 16 words of the schedule are the block, big-endian. */
  for (int i = 0; i < BLOCK_WORDS; i++) {
    const uint8_t *p = block + i * WORD_SIZE;
    w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
  }

  /* The rest are derived from the words before them. */
  for (int i = BLOCK_WORDS; i < SCHEDULE_WORDS; i++) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }

  uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
  uint32_t e = state[4], f = state[5], g = state[6], h = state[7];

  for (int i = 0; i < SCHEDULE_WORDS; i++) {
    uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    uint32_t choose = (e & f) ^ (~e & g);
    uint32_t t1 = h + s1 + choose + K[i] + w[i];
    uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = s0 + majority;

    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }

  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
  state[5] += f;
  state[6] += g;
  state[7] += h;
}

void sha256(const uint8_t *data, unsigned long len, uint8_t digest[SHA256_SIZE]) {
  uint32_t state[STATE_WORDS];
  for (int i = 0; i < STATE_WORDS; i++) {
    state[i] = INITIAL_STATE[i];
  }

  /* Whole blocks straight from the input. */
  unsigned long offset = 0;
  for (; offset + BLOCK_SIZE <= len; offset += BLOCK_SIZE) {
    compress(state, data + offset);
  }

  /* The tail, a 1 bit, zeros, and the length in bits as 8 big-endian bytes. */
  uint8_t tail[2 * BLOCK_SIZE] = {0};
  unsigned long remaining = len - offset;
  for (unsigned long i = 0; i < remaining; i++) {
    tail[i] = data[offset + i];
  }
  tail[remaining] = PADDING_START;

  unsigned long tail_size = BLOCK_SIZE;
  if (remaining + 1 + LENGTH_SIZE > BLOCK_SIZE) {
    tail_size = 2 * BLOCK_SIZE;
  }

  uint64_t bit_length = (uint64_t)len * BITS_PER_BYTE;
  for (int i = 0; i < LENGTH_SIZE; i++) {
    tail[tail_size - 1 - i] = (uint8_t)(bit_length >> (i * BITS_PER_BYTE));
  }

  for (unsigned long i = 0; i < tail_size; i += BLOCK_SIZE) {
    compress(state, tail + i);
  }

  /* The digest is the state, big-endian. */
  for (int i = 0; i < STATE_WORDS; i++) {
    digest[i * WORD_SIZE + 0] = (uint8_t)(state[i] >> 24);
    digest[i * WORD_SIZE + 1] = (uint8_t)(state[i] >> 16);
    digest[i * WORD_SIZE + 2] = (uint8_t)(state[i] >> 8);
    digest[i * WORD_SIZE + 3] = (uint8_t)state[i];
  }
}
