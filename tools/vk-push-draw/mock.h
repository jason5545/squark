/* Embedded only in the disposable Unix test library, before init_vulkan.
 * Use real Wine handle translation, dispatch tables and 64-bit thunks.
 * The only driver operations are checks and writes to host memory. */
#include "probe.h"
static struct probe *test;
static struct vulkan_device fake_device;
static struct VkDevice_T client_device;
static struct vulkan_command_buffer fake_cmd[2];
static struct VkCommandBuffer_T client_cmd[2];

static void push(VkCommandBuffer cmd, VkPipelineLayout layout, VkShaderStageFlags stages,
                 uint32_t offset, uint32_t size, const void *data)
{
    struct result *r = &test->result;
    r->pushes++;
    if (!test->verify) return;
    if (r->pending || !size || size > 256 || size % 4) { r->errors++; return; }
    r->pending = (uint32_t)(uintptr_t)cmd;
    r->hash = r->hash * 37 + (uintptr_t)layout;
    r->hash = r->hash * 37 + stages;
    r->hash = r->hash * 37 + offset;
    r->hash = r->hash * 37 + size;
    for (unsigned i = 0; i < size / 4; ++i)
        r->hash = r->hash * 37 + ((const uint32_t *)data)[i];
}

static void draw(VkCommandBuffer cmd, uint32_t count, uint32_t instances,
                 uint32_t first, int32_t vertex, uint32_t base)
{
    struct result *r = &test->result;
    r->draws++;
    if (!test->verify) return;
    if (!r->pending || r->pending != (uintptr_t)cmd) r->errors++;
    r->pending = 0;
    r->hash = r->hash * 37 + (uintptr_t)cmd;
    r->hash = r->hash * 37 + count;
    r->hash = r->hash * 37 + instances;
    r->hash = r->hash * 37 + first;
    r->hash = r->hash * 37 + (uint32_t)vertex;
    r->hash = r->hash * 37 + base;
}

static VkResult setup_probe(uint32_t *version)
{
    test = (struct probe *)version;
    test->version = VK_API_VERSION_1_3;
    test->magic = PROBE_MAGIC;
    test->device = &client_device;
    client_device.obj.unix_handle = (uintptr_t)&fake_device;
    fake_device.p_vkCmdPushConstants = push;
    fake_device.p_vkCmdDrawIndexed = draw;
    for (unsigned i = 0; i < 2; ++i) {
        client_cmd[i].obj.unix_handle = (uintptr_t)&fake_cmd[i];
        fake_cmd[i].device = &fake_device;
        fake_cmd[i].host.command_buffer = (VkCommandBuffer)(uintptr_t)(i + 1);
        test->cmd[i] = &client_cmd[i];
    }
    return VK_SUCCESS;
}

static PFN_vkVoidFunction instance_proc(VkInstance instance, const char *name)
{
    return !strcmp(name, "vkEnumerateInstanceVersion") ? (PFN_vkVoidFunction)setup_probe : NULL;
}
static PFN_vkVoidFunction device_proc(VkDevice device, const char *name)
{
    if (!strcmp(name, "vkCmdPushConstants")) return (PFN_vkVoidFunction)push;
    if (!strcmp(name, "vkCmdDrawIndexed")) return (PFN_vkVoidFunction)draw;
    return NULL;
}
static const struct vulkan_funcs fake_funcs = {
    .p_vkGetInstanceProcAddr = instance_proc,
    .p_vkGetDeviceProcAddr = device_proc,
};
