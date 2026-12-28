/* Compile our own test kernels with the real KK lowering and MSL writer.
 * Use CPU-only stand-ins for the device and its descriptor layout. */
#include "kk_shader.c"
#include "spirv/nir_spirv.h"
#include <stdio.h>

int main(int argc, char **argv)
{
    if (argc == 1) {
        printf("%zu %zu %zu %zu\n", offsetof(struct kk_root_descriptor_table, sets),
               offsetof(struct kk_root_descriptor_table, zero), (size_t)KK_STATIC_ROOT_SIZE,
               sizeof(struct kk_root_descriptor_table));
        return 0;
    }
    if (argc != 2) return 1;
    FILE *f=fopen(argv[1],"rb");
    if (!f) return 1;
    fseek(f,0,SEEK_END);
    long len=ftell(f);
    if (len < 20 || len % 4) return 1;
    rewind(f);
    uint32_t *words=malloc(len);
    if (!words || fread(words,1,len,f)!=(size_t)len) return 1;
    fclose(f);
    glsl_type_singleton_init_or_ref();
    struct kk_device dev={0};
    struct kk_physical_device pdev={0};
    dev.vk.physical=&pdev.vk;
    pdev.info.gpu_apple_family=10;
    pdev.settings.disabled_workarounds=(BITFIELD64_MASK(7) | BITFIELD64_BIT(8) |
        BITFIELD64_BIT(12) | BITFIELD64_BIT(17) | BITFIELD64_BIT(18)) & ~BITFIELD64_BIT(2);
    struct kk_descriptor_set_layout *layout=calloc(1,sizeof(*layout)+2*sizeof(layout->binding[0]));
    if (!layout) return 1;
    layout->binding_count=2;
    for (unsigned i=0;i<2;i++) {
        layout->binding[i].type=i ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        layout->binding[i].offset=i*16;
        layout->binding[i].stride=16;
        layout->binding[i].array_size=1;
    }
    struct vk_descriptor_set_layout *sets[]={&layout->vk};
    struct spirv_to_nir_options opts=kk_get_spirv_options(&pdev.vk,MESA_SHADER_COMPUTE,&rs_all_supported);
    nir_shader *nir=spirv_to_nir(words,len/4,NULL,MESA_SHADER_COMPUTE,"main",&opts,&kk_nir_options);
    if (!nir) return 2;
    kk_preprocess_nir(&pdev.vk,nir,&rs_all_supported);
    msl_preprocess_nir_workarounds(nir,pdev.settings.disabled_workarounds);
    uint32_t minmax=0;
    kk_lower_nir(&dev,nir,false,&rs_all_supported,1,sets,NULL,0,&minmax);
    /* The two linker passes and final MSL lowering used by compute. */
    for (unsigned i=0; i<2; ++i)
        nir_opt_varyings_bulk(&nir,1,true,UINT32_MAX,UINT32_MAX,nir_opts,NULL);
    msl_nir_lower_clip_cull_distance(nir,0);
    /* Deliberately weaken the proof without changing the shader's values. */
    if (getenv("TEST_WEAK_ALIGN")) {
        nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
            nir_foreach_instr(ins, block) {
                if (ins->type != nir_instr_type_intrinsic) continue;
                nir_intrinsic_instr *load=nir_instr_as_intrinsic(ins);
                if (load->intrinsic == nir_intrinsic_load_global_constant_bounded) {
                    nir_intrinsic_set_align_mul(load,4);
                    nir_intrinsic_set_align_offset(load,0);
                }
            }
        }
    }
    struct msl_compile_data data = {0};
#ifdef VECTOR_PROBE
    pdev.settings.vector_ubo = debug_get_bool_option("SQUARK_KK_VECTOR_UBO",false);
#endif
    kk_compile_msl(&pdev,nir,NULL,&data);
    if (!data.code) return 3;
    puts(data.code);
    kk_msl_source_finish(&data);
    ralloc_free(data.entrypoint_name);
    free(layout);
    free(words);
    glsl_type_singleton_decref();
    return 0;
}
