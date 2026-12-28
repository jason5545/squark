/* Execute the small kernels' compiler IR as native ARM64 code. No Metal runtime.
 * The allocation beyond the logical root is test-owned, initialized to a marker.
 * It makes the old byte-vs-element offset bug deterministic without a bad access. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef uint32_t uint3 __attribute__((ext_vector_type(3)));
typedef void kernel(uint3, void *, void *);
extern kernel off, on;
struct address { uint64_t base; uint32_t bytes, zero; };
static _Alignas(64) uint8_t root[16384], samplers[32768];
static _Alignas(64) uint32_t words[64][4], output[64];
static _Alignas(64) struct address bindings[2];

static uint32_t bits(uint32_t x) {
    if (!IS_FLOAT) return x;
    float f = x;
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}
static uint32_t ref(unsigned x, unsigned rows) {
    static const unsigned offsets[] = {0, 3, 7, 9, 17, 19, 37, 41};
    uint32_t sum = 0;
    for (unsigned k = 0; k < 8; ++k) {
        unsigned row = (x + offsets[k]) & 63u;
        if (row >= rows) continue;
        for (unsigned j = 0; j < CHANNELS; ++j)
            sum += (1 + 2*j) * (row * 4 + j + 1);
    }
    return bits(sum);
}
int main(void) {
    kernel *programs[] = {off, on};
    uintptr_t ptr = (uintptr_t)bindings;
    unsigned tests = 0;
    for (unsigned row = 0; row < 64; ++row)
        for (unsigned j = 0; j < 4; ++j)
            words[row][j] = bits(row * 4 + j + 1);
    for (unsigned short_root = 0; short_root <= 1; ++short_root) {
        memset(root, 0, sizeof(root));
        unsigned size = short_root ? SHORT_SIZE : FULL_SIZE;
        if (ZERO_OFFSET + 32 > size || ZERO_OFFSET * 8 + 16 > sizeof(root)) return 2;
        memcpy(root + SET_OFFSET, &ptr, sizeof(ptr));
        /* Eight out-of-bounds rows return 8 * 50 with the old emitter. */
        memcpy(root + ZERO_OFFSET * 8, words, 16);
        bindings[1] = (struct address){(uintptr_t)output, sizeof(output), 0};
        for (unsigned rows = 0; rows <= 64; ++rows) {
            bindings[0] = (struct address){rows ? (uintptr_t)words : 0, rows * 16, 0};
            for (unsigned mode = 0; mode <= 1; ++mode) {
                memset(output, 0xad, sizeof(output));
                for (unsigned x = 0; x < 64; ++x)
                    programs[mode]((uint3){x,0,0},root,samplers);
                for (unsigned x = 0; x < 64; ++x) {
                    uint32_t expected = ref(x, rows);
                    if (output[x] != expected) {
                        fprintf(stderr, "mode=%u size=%u rows=%u index=%u got=%u expected=%u\n",
                                mode,size,rows,x,output[x],expected);
                        return 1;
                    }
                    ++tests;
                }
            }
        }
    }
    printf("PASS %u outputs\n",tests);
}
