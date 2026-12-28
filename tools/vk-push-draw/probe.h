/* Test-only handshake. No graphics driver or Metal device. */
struct result {
    uint64_t hash;
    uint32_t pushes, draws, pending, errors;
};
struct probe {
    uint32_t version, magic;
    VkDevice device;
    VkCommandBuffer cmd[2];
    struct result result;
    uint32_t verify;
};
#define PROBE_MAGIC 0x564b4254u
#define PAIR_NAME "vkCmdPushDrawIndexedSQUARK1"
