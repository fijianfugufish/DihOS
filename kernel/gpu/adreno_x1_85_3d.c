#include "gpu/adreno_x1_85_3d.h"

#include "gpu/adreno_x1_85.h"
#include "mesart/mesart_shader.h"

/*
 * Small, source-attributed subset of Mesa's generated a6xx.xml definitions.
 * These are dword register offsets, not MMIO byte offsets.  Keeping this
 * subset here makes the privileged state the reviewable kernel source instead
 * of copying a generated header into an EL0 bundle.
 */
#define A7XX_GRAS_CL_CNTL             0x8000u
#define A7XX_GRAS_SC_SCREEN_SCISSOR   0x80b0u
#define A7XX_GRAS_SC_VIEWPORT_SCISSOR 0x80d0u
#define A7XX_GRAS_SC_WINDOW_SCISSOR   0x80f0u
#define A7XX_GRAS_A2D_SCISSOR         0x840au
#define A7XX_GRAS_SC_BIN_CNTL          0x80a1u
#define A7XX_GRAS_MODE_CNTL           0x8110u
#define A7XX_GRAS_SU_CNTL              0x8090u
#define A7XX_GRAS_SU_RENDER_CNTL       0x8116u
#define A7XX_RB_CNTL                   0x8800u
#define A7XX_RB_RENDER_CNTL           0x8801u
#define A7XX_RB_PS_OUTPUT_CNTL         0x880bu
#define A7XX_RB_PS_MRT_CNTL            0x880cu
#define A7XX_RB_PS_OUTPUT_MASK         0x880du
#define A7XX_RB_SRGB_CNTL              0x880fu
#define A7XX_RB_BUFFER_CNTL           0x8812u
#define A7XX_RB_BLEND_CNTL             0x8865u
#define A7XX_RB_WINDOW_OFFSET          0x8890u
#define A7XX_RB_RESOLVE_WINDOW_OFFSET  0x88d4u
#define A7XX_RB_CLEAR_TARGET          0x88e4u
#define A7XX_RB_CCU_CACHE_CNTL        0x88e5u
#define A7XX_RB_CCU_CNTL              0x8e07u
#define A7XX_RB_MRT_CONTROL           0x8820u
#define A7XX_RB_MRT_BLEND_CONTROL     0x8821u
#define A7XX_RB_MRT_BUF_INFO           0x8822u
#define A7XX_RB_MRT_PITCH              0x8823u
#define A7XX_RB_MRT_ARRAY_PITCH        0x8824u
#define A7XX_RB_MRT_BASE               0x8825u
#define A7XX_RB_MRT_BASE_GMEM          0x8827u
#define A7XX_VPC_VS_CLIP_CULL_CNTL     0x9101u
#define A7XX_VPC_VS_CLIP_CULL_CNTL_V2  0x9311u
#define A7XX_VPC_VS_SIV_CNTL           0x9104u
#define A7XX_VPC_VS_SIV_CNTL_V2        0x9314u
#define A7XX_VPC_VARYING_LM_TRANSFER   0x9212u
#define A7XX_VPC_RAST_CNTL              0x9108u
#define A7XX_VPC_PC_CNTL                0x9109u
#define A7XX_VPC_VS_CNTL               0x9301u
#define A7XX_VPC_PS_CNTL               0x9304u
#define A7XX_VPC_SO_OVERRIDE           0x9306u
#define A7XX_VPC_PS_RAST_CNTL           0x9307u
#define A7XX_PC_RESTART_INDEX           0x9803u
#define A7XX_PC_DGEN_RAST_CNTL          0x9809u
#define A7XX_PC_DGEN_SU_CONSERVATIVE_RAS_CNTL 0x980au
#define A7XX_PC_CNTL                    0x9b00u
#define A7XX_PC_VS_CNTL                0x9b01u
#define A7XX_PC_PS_CNTL                0x9806u
#define A7XX_GRAS_SU_VS_SIV_CNTL       0x809bu
#define A7XX_VFD_CNTL_0                0xa000u
#define A7XX_VFD_CNTL_1                0xa001u
#define A7XX_VFD_CNTL_2                0xa002u
#define A7XX_VFD_CNTL_3                0xa003u
#define A7XX_VFD_CNTL_4                0xa004u
#define A7XX_VFD_CNTL_5                0xa005u
#define A7XX_VFD_CNTL_6                0xa006u
#define A7XX_VFD_RENDER_MODE           0xa007u
#define A7XX_VFD_MODE_CNTL             0xa009u
#define A7XX_VFD_VERTEX_BUFFER_BASE     0xa010u
#define A7XX_VFD_VERTEX_BUFFER_SIZE     0xa012u
#define A7XX_VFD_VERTEX_BUFFER_STRIDE   0xa013u
#define A7XX_VFD_FETCH_INSTR            0xa090u
#define A7XX_VFD_DEST_CNTL              0xa0d0u
#define A7XX_SP_VS_CNTL_0              0xa800u
#define A7XX_SP_VS_OUTPUT_CNTL         0xa802u
#define A7XX_SP_VS_OUTPUT_REG          0xa803u
#define A7XX_SP_VS_VPC_DEST_REG        0xa813u
#define A7XX_SP_VS_BOOLEAN_CF_MASK      0xa801u
#define A7XX_SP_VS_PROGRAM_COUNTER      0xa81bu
#define A7XX_SP_VS_BASE                0xa81cu
#define A7XX_SP_VS_PVT_MEM_PARAM        0xa81eu
#define A7XX_SP_VS_PVT_MEM_BASE         0xa81fu
#define A7XX_SP_VS_PVT_MEM_SIZE         0xa821u
#define A7XX_SP_VS_TSIZE                0xa822u
#define A7XX_SP_VS_CONST_CONFIG        0xa827u
#define A7XX_SP_VS_PVT_MEM_STACK_OFFSET 0xa825u
#define A7XX_SP_VS_VGS_CNTL             0xa82du
#define A7XX_SP_HS_CONFIG               0xa83bu
#define A7XX_SP_HS_CONST_CONFIG         0xa83fu
#define A7XX_SP_DS_CONFIG               0xa863u
#define A7XX_SP_DS_CONST_CONFIG         0xa867u
#define A7XX_SP_GS_CONFIG               0xa894u
#define A7XX_SP_GS_CONST_CONFIG         0xa898u
#define A7XX_SP_PS_CNTL_0              0xa980u
#define A7XX_SP_PS_BOOLEAN_CF_MASK      0xa981u
#define A7XX_SP_PS_PROGRAM_COUNTER      0xa982u
#define A7XX_SP_PS_OUTPUT_MASK         0xa98bu
#define A7XX_SP_PS_OUTPUT_CNTL          0xa98cu
#define A7XX_SP_SRGB_CNTL              0xa98au
#define A7XX_SP_PS_MRT_CNTL            0xa98du
#define A7XX_SP_PS_OUTPUT_REG          0xa98eu
#define A7XX_SP_PS_MRT_REG             0xa996u
#define A7XX_SP_PS_BASE                0xa983u
#define A7XX_SP_PS_PVT_MEM_PARAM        0xa985u
#define A7XX_SP_PS_PVT_MEM_BASE         0xa986u
#define A7XX_SP_PS_PVT_MEM_SIZE         0xa988u
#define A7XX_SP_BLEND_CNTL              0xa989u
#define A7XX_SP_PS_TSIZE                0xa9a7u
#define A7XX_SP_PS_SAMPLER_BASE         0xa9e0u
#define A7XX_SP_PS_TEXMEMOBJ_BASE       0xa9e4u
#define A7XX_SP_PS_PVT_MEM_STACK_OFFSET 0xa9a9u
#define A7XX_SP_PS_VGS_CNTL             0xaa01u
#define A7XX_SP_PS_OUTPUT_CONST_CNTL     0xaa02u
#define A7XX_SP_PS_OUTPUT_CONST_MASK     0xaa03u
#define A7XX_SP_PS_INITIAL_TEX_LOAD_CNTL 0xa99eu
#define A7XX_SP_PS_CNTL_1                0xa9aeu
#define A7XX_SP_PS_WAVE_CNTL             0xa9c6u
#define A7XX_SP_PS_CNTL_0_THREAD128       (1u << 20)
#define A7XX_SP_PS_CNTL_0_VARYING         (1u << 22)
#define A7XX_SP_PS_WAVE_CNTL_THREAD128    (1u << 0)
#define A7XX_SP_PS_WAVE_CNTL_VARYINGS     (1u << 1)
#define A7XX_SP_LB_PARAM_LIMIT           0xa9c7u
#define A7XX_SP_REG_PROG_ID_0            0xa9c8u
#define A7XX_SP_REG_PROG_ID_1            0xa9c9u
#define A7XX_SP_REG_PROG_ID_2            0xa9cau
#define A7XX_SP_REG_PROG_ID_3            0xa9cbu
#define A7XX_SP_PS_CONST_CONFIG        0xab03u
#define A7XX_SP_PS_CONFIG              0xab04u
#define A7XX_SP_PS_INSTR_SIZE          0xab05u
#define A7XX_SP_MODE_CNTL              0xab00u
#define A7XX_SP_RENDER_CNTL            0xa9aau
#define A7XX_SP_UPDATE_CNTL             0xab1fu
#define A7XX_SP_GFX_UAV_BASE             0xab1au
#define A7XX_SP_GFX_USIZE                0xab20u
#define A7XX_SP_VS_CONFIG               0xa823u
#define A7XX_SP_VS_INSTR_SIZE           0xa824u
#define A7XX_TPL1_MODE_CNTL             0xb309u
#define A7XX_TPL1_WINDOW_OFFSET         0xb307u
#define A7XX_SP_WINDOW_OFFSET           0xab21u

/* A7xx performance-counter register dword offsets from Mesa's a6xx.xml.
 * Selector event IDs below are from a7xx_perfcntrs.xml.  RBBM_PERFCTR_CNTL
 * is enabled by the captured X1E baseline; this routine changes only the
 * per-counter selectors, as Mesa's query path does. */
#define A7XX_VPC_PERFCTR_VPC_SEL         0x960bu
#define A7XX_GRAS_PERFCTR_TSE_SEL        0x8610u
#define A7XX_RB_PERFCTR_RB_SEL           0x8e10u

#define A7XX_FMT_8_8_8_8_UNORM         0x30u
#define A7XX_SWAP_WXYZ                  0x1u
#define A7XX_TILE_LINEAR                0u
#define A7XX_RENDERING_PASS             0u

/* fd6_program.cc programs the active graphics stages with Mesa's bindless
 * texture/sampler capability bits as well as ENABLED.  The X1-85 trace
 * retains 0x103 for both VS and PS even in the no-texture triangle, so this
 * is stage configuration rather than a descriptor binding. */
#define A7XX_SP_XS_ENABLED              0x00000100u
#define A7XX_SP_XS_BINDLESS_TEX         0x00000001u
#define A7XX_SP_XS_BINDLESS_SAMP        0x00000002u
#define A7XX_SP_XS_MESA_GRAPHICS        \
    (A7XX_SP_XS_ENABLED | A7XX_SP_XS_BINDLESS_TEX | A7XX_SP_XS_BINDLESS_SAMP)
#define A7XX_SP_PS_INOUT_REG_OVERLAP    0x01000000u
/* Mesa's graphics-program update: VS/HS/DS/GS/FS state plus GFX UAV.
 * SP_UPDATE_CNTL is a command register with a queue-clearing side effect;
 * it must be emitted through a direct type-4 write, never a context bunch. */
#define A7XX_SP_UPDATE_GRAPHICS_STATE    0x0000009fu
#define A7XX_TPL1_MODE_GL                0x000000a2u
#define A7XX_CONST_ENABLED               0x00000100u
#define A7XX_RB_ALL_BUFFERS_SYSMEM      0x000003ffu
/* X1-85 inherits a7xx_base's 256 KiB sysmem depth cache per CCU and has six
 * CCUs. fd6_calc_gmem_cache_offsets() places the sysmem colour cache after
 * those 1536 KiB. COLOR_OFFSET is bits 23:31 in 4 KiB units. */
#define X1_85_CCU_COUNT                       6u
#define X1_85_CCU_SYSMEM_DEPTH_BYTES_PER_CCU (256u * 1024u)
#define X1_85_CCU_SYSMEM_COLOR_OFFSET         \
    (X1_85_CCU_COUNT * X1_85_CCU_SYSMEM_DEPTH_BYTES_PER_CCU)
#define X1_85_CCU_SYSMEM_CACHE_CNTL           \
    ((X1_85_CCU_SYSMEM_COLOR_OFFSET >> 12) << 23)
_Static_assert(X1_85_CCU_SYSMEM_CACHE_CNTL == 0xc0000000u,
               "X1-85 colour CCU must begin at sysmem offset 0x180000");
/* On A7xx direct sysmem routing is selected per attachment by RB_BUFFER_CNTL.
 * The older RB_CNTL.BUFFERS_LOCATION field is A6xx-only and must remain zero
 * here; writing its old bit position is ignored by A7xx hardware. */
#define A7XX_DIRECT_SYSMEM_BIN_CNTL     0x00000000u
#define A7XX_RB_MRT_COMPONENT_RGBA      (0xfu << 7)
/* Ordinary shader colour writes use the blend factors below, not a logic
 * operation.  ROP_CODE is ignored unless ROP_ENABLE is set, so leave the
 * whole ROP field clear exactly as Mesa's normal graphics pipeline does. */
#define A7XX_RB_MRT_CONTROL_REPLACE      A7XX_RB_MRT_COMPONENT_RGBA
/* Mesa fd6_blend.cc leaves both independent-blend fields clear for the
 * ordinary single-RT, blending-disabled pipeline.  SAMPLE_MASK remains full
 * coverage; only blend routing itself is disabled. */
#define A7XX_RB_BLEND_CNTL_NO_BLEND      0xffff0000u
#define A7XX_VPC_SO_DISABLE              0x00000001u
#define A7XX_POLYMODE6_TRIANGLES          0x00000003u
#define A7XX_GRAS_CL_Z_CLAMP             0x00000020u
#define A7XX_GRAS_CL_VP_CLIP_IGNORE      0x00000080u
#define A7XX_VPC_INVALID_LOCATION         0x0000ffffu
#define A7XX_VPC_INVALID_SIV_LOCATION     0x00ffffffu
#define A7XX_INVALID_REGID                 0xfcu

static uint32_t a7xx_odd_parity(uint32_t value)
{
    value ^= value >> 4;
    value ^= value >> 8;
    value ^= value >> 16;
    return (0x9669u >> (value & 0x0fu)) & 1u;
}

static uint32_t a7xx_pkt7(uint32_t opcode, uint32_t count)
{
    return 0x70000000u | count |
           (a7xx_odd_parity(count) << 15) |
           ((opcode & 0x7fu) << 16) |
           (a7xx_odd_parity(opcode) << 23);
}

static uint32_t a7xx_pkt4(uint32_t register_dword, uint32_t count)
{
    return 0x40000000u | count |
           (a7xx_odd_parity(count) << 7) |
           ((register_dword & 0x3ffffu) << 8) |
           (a7xx_odd_parity(register_dword) << 27);
}

/* Mesa's tu_cs_emit_regs() uses a type-4 register packet for render-pass
 * steering state.  Unlike ordinary draw context state, A7xx RB routing bits
 * are masked when they arrive through CP_CONTEXT_REG_BUNCH. */
static int a7xx_emit_reg32(gpu_command_ring *ring, uint32_t register_dword,
                           uint32_t value)
{
    if (!ring || register_dword > 0x3ffffu)
        return -1;
    if (gpu_ring_emit(ring, a7xx_pkt4(register_dword, 1u)) != 0 ||
        gpu_ring_emit(ring, value) != 0)
        return -2;
    return 0;
}

static int a7xx_emit_fragment_texture_state(gpu_command_ring *ring,
                                             uint64_t sampler_gpu_va,
                                             uint64_t texture_gpu_va)
{
    const uint32_t state_block_fs_tex = 4u;
    const uint32_t state_src_indirect = 2u;
    const uint32_t sampler_header =
        (state_src_indirect << 16) | (state_block_fs_tex << 18) | (1u << 22);
    const uint32_t texture_header = sampler_header | (1u << 14);

    if (!ring || !sampler_gpu_va || (sampler_gpu_va & 15u) ||
        !texture_gpu_va || (texture_gpu_va & 63u))
        return -1;
    /* fd6_texture.cc uses one indirect ST6_SHADER load for A6XX_TEX_SAMP
     * and one indirect ST6_CONSTANTS load for A6XX_TEX_MEMOBJ. */
    if (gpu_ring_emit(ring, a7xx_pkt7(0x34u, 3u)) != 0 ||
        gpu_ring_emit(ring, sampler_header) != 0 ||
        gpu_ring_emit(ring, (uint32_t)sampler_gpu_va) != 0 ||
        gpu_ring_emit(ring, (uint32_t)(sampler_gpu_va >> 32)) != 0 ||
        gpu_ring_emit(ring, a7xx_pkt7(0x34u, 3u)) != 0 ||
        gpu_ring_emit(ring, texture_header) != 0 ||
        gpu_ring_emit(ring, (uint32_t)texture_gpu_va) != 0 ||
        gpu_ring_emit(ring, (uint32_t)(texture_gpu_va >> 32)) != 0)
        return -2;
    return 0;
}

static int a7xx_emit_wait_for_idle(gpu_command_ring *ring);

static int a7xx_emit_event(gpu_command_ring *ring, uint32_t event)
{
    /* Gen7 CP_EVENT_WRITE7 events without timestamps have a one-dword
     * payload. The event values are from Mesa's adreno_pm4.xml: CCU
     * invalidate depth/color (24/25), LRZ invalidate (40), cache invalidate
     * (51), CCU colour clean (33), and cache clean (49). */
    if (!ring || event > 0xffu)
        return -1;
    if (gpu_ring_emit(ring, a7xx_pkt7(0x46u, 1u)) != 0 ||
        gpu_ring_emit(ring, event) != 0)
        return -2;
    return 0;
}

static int a7xx_emit_sysmem_fini(gpu_command_ring *ring,
                                 uint32_t wait_for_me)
{
    /* This is fd6_emit_sysmem_fini()'s A7xx barrier sequence for a graphics
     * direct-sysmem pass:
     *
     *   CCU_CLEAN_COLOR, CCU_CLEAN_DEPTH,
     *   CCU_INVALIDATE_COLOR, CCU_INVALIDATE_DEPTH, CACHE_CLEAN,
     *   CP_WAIT_MEM_WRITES, WFI, CP_CCHE_INVALIDATE, WFI, WFM.
     *
     * Mesa deliberately includes the depth pair for every draw batch even
     * without a depth attachment. LRZ is still part of the graphics pipe;
     * omitting the pair can leave LRZ/CCU/RB busy forever at the WFI. */
    if (!ring)
        return -1;
    if (a7xx_emit_event(ring, 0x21u) != 0 || /* CCU_CLEAN_COLOR */
        a7xx_emit_event(ring, 0x20u) != 0 || /* CCU_CLEAN_DEPTH */
        a7xx_emit_event(ring, 0x19u) != 0 || /* CCU_INVALIDATE_COLOR */
        a7xx_emit_event(ring, 0x18u) != 0 || /* CCU_INVALIDATE_DEPTH */
        a7xx_emit_event(ring, 0x31u) != 0 || /* CACHE_CLEAN */
        /* CACHE_CLEAN starts an asynchronous writeback.  WFI only drains
         * the graphics pipes; the CP-specific wait is what guarantees the
         * cleaned sysmem writes are observable before our CP readback. */
        gpu_ring_emit(ring, a7xx_pkt7(0x12u, 0u)) != 0 ||
        a7xx_emit_wait_for_idle(ring) != 0 ||
        gpu_ring_emit(ring, a7xx_pkt7(0x3au, 0u)) != 0 ||
        a7xx_emit_wait_for_idle(ring) != 0)
        return -2;
    if (wait_for_me && gpu_ring_emit(ring, a7xx_pkt7(0x13u, 0u)) != 0)
        return -2;
    return 0;
}

int adreno_x1_85_3d_emit_sysmem_fini(gpu_command_ring *ring)
{
    /* Diagnostic/readback callers retain Mesa's WFI + WAIT_FOR_ME ordering
     * before CP register and memory reads. */
    return a7xx_emit_sysmem_fini(ring, 1u);
}

int adreno_x1_85_3d_emit_sysmem_fini_async(gpu_command_ring *ring,
                                            uint64_t fence_gpu_va,
                                            uint32_t fence_value)
{
    /* Match fd6_emit_sysmem_fini()/fd6_emit_flushes() for an A7xx graphics
     * direct-sysmem pass. These A7xx cache events explicitly do
     * not carry a seqno payload; attaching USER_32B words to CACHE_CLEAN
     * changes the packet shape and is not Mesa's A7xx fence protocol.
     *
     * The waits are GPU-side packets, so submission remains asynchronous to
     * the kernel.  Once they retire, a normal CP_MEM_WRITE publishes our
     * private completion marker in strict ring order. */
    if (!ring || !fence_gpu_va || (fence_gpu_va & 3u))
        return -1;
    if (a7xx_emit_event(ring, 0x21u) != 0 || /* CCU_CLEAN_COLOR */
        a7xx_emit_event(ring, 0x20u) != 0 || /* CCU_CLEAN_DEPTH */
        a7xx_emit_event(ring, 0x19u) != 0 || /* CCU_INVALIDATE_COLOR */
        a7xx_emit_event(ring, 0x18u) != 0 || /* CCU_INVALIDATE_DEPTH */
        a7xx_emit_event(ring, 0x31u) != 0 || /* CACHE_CLEAN */
        /* This wait is asynchronous with respect to the CPU and drains the
         * cache-event writes. */
        gpu_ring_emit(ring, a7xx_pkt7(0x12u, 0u)) != 0 ||
        a7xx_emit_wait_for_idle(ring) != 0 ||
        gpu_ring_emit(ring, a7xx_pkt7(0x3au, 0u)) != 0 ||
        a7xx_emit_wait_for_idle(ring) != 0 ||
        /* Do not insert CP_WAIT_FOR_ME here. X1-85 keeps sticky VPC state
         * after a direct render and the packet then blocks permanently even
         * though the ordered cache/idle sequence has retired. */
        /* fd6_emit_sysmem_fini() restores global IB2 execution and flushes
         * LRZ after the common barrier for every draw batch. */
        gpu_ring_emit(ring, a7xx_pkt7(0x1du, 1u)) != 0 ||
        gpu_ring_emit(ring, 0u) != 0 ||
        a7xx_emit_event(ring, 0x26u) != 0 || /* LRZ_CACHE_FLUSH */
        a7xx_emit_wait_for_idle(ring) != 0 ||
        adreno_x1_85_emit_cp_memory_probe(ring, fence_gpu_va,
                                           fence_value) != 0)
        return -2;
    return 0;
}

int adreno_x1_85_emit_solid_fill_probe(gpu_command_ring *ring, uint64_t iova)
{
    /* Mesa tu_clear_blit.cc: r2d_setup_common, r2d_dst_buffer,
     * r2d_clear_value, r2d_coords and r2d_run, specialized to a bounded
     * 16x16 linear RGBA8 diagnostic allocation. No shader is executed. */
    const uint32_t control = (1u << 7) | (0x30u << 8) | (0xfu << 20);
    const adreno_x1_85_context_reg regs[] = {
        {0x8c01u, 0u},                         /* pixel op disabled */
        {0x8c00u, control}, {0x8400u, control}, /* solid UNORM8 RGBA */
        {0xb2d2u, 1u << 29},                  /* TPL1: TEX_2D */
        {0xa9bfu, (0x30u << 3) | (0xfu << 12)},
        {0x8c17u, 0x30u},                     /* linear RGBA8, no UBWC */
        {0x8c18u, (uint32_t)iova}, {0x8c19u, (uint32_t)(iova >> 32)},
        {0x8c1au, 1u},                        /* 64-byte pitch, shr=6 */
        {0x8c20u, 0u}, {0x8c21u, 0u}, {0x8c22u, 0u},
        {0x8c2cu, 0u}, {0x8c2du, 255u}, {0x8c2eu, 0u}, {0x8c2fu, 255u},
        {0x8405u, 0u}, {0x8406u, 15u | (15u << 16)},
        {0xb2d1u, 0u},                        /* A2D window offset */
    };
    if (!ring || !iova || (iova & 63u))
        return -1;
    if (a7xx_emit_wait_for_idle(ring) != 0)
        return -2;
    for (uint32_t i = 0u; i < sizeof(regs) / sizeof(regs[0]); ++i)
        if (a7xx_emit_reg32(ring, regs[i].dword_offset, regs[i].value) != 0)
            return -2;
    if (gpu_ring_emit(ring, a7xx_pkt7(0x2cu, 1u)) != 0 ||
        gpu_ring_emit(ring, 3u) != 0 ||      /* CP_BLIT: BLIT_OP_SCALE */
        a7xx_emit_wait_for_idle(ring) != 0 ||
        a7xx_emit_event(ring, 0x1au) != 0)  /* A7xx blit-cache clean */
        return -2;
    return adreno_x1_85_3d_emit_sysmem_fini(ring);
}

int adreno_x1_85_3d_emit_stage_counter_select(gpu_command_ring *ring)
{
    /* Counter groups are deliberately chosen to locate the first silent
     * stage of a draw without modifying any rendering state:
     *
     * VPC 0: PC_PRIMITIVES (9), VPC 1: RB_VISIBLE_PRIMITIVES (13)
     * TSE 0: INPUT_PRIM (6),    TSE 1: OUTPUT_VISIBLE_PRIM (14)
     * RB  0: PS_INVOCATIONS (22), RB 1: C_WRITE (15)
     *
     * Each selector is a raw type-4 write, matching Mesa Turnip's
     * `counter->select_reg` path rather than passing non-context state
     * through CP_CONTEXT_REG_BUNCH. */
    if (!ring)
        return -1;
    if (a7xx_emit_reg32(ring, A7XX_VPC_PERFCTR_VPC_SEL, 9u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_VPC_PERFCTR_VPC_SEL + 1u, 13u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_GRAS_PERFCTR_TSE_SEL, 6u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_GRAS_PERFCTR_TSE_SEL + 1u, 14u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_PERFCTR_RB_SEL, 22u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_PERFCTR_RB_SEL + 1u, 15u) != 0 ||
        /* a7xx_perfcntrs.xml (not the differing A6xx selector numbers):
         * busy cycles, colour blocks, colour hits, GMEM writes, drops. */
        a7xx_emit_reg32(ring, 0x8e18u, 0u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e19u, 4u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e1au, 6u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e1bu, 9u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e1cu, 14u) != 0 ||
        /* Trace the downstream fabric, not just writes into GMEM/CCU.
         * a7xx_perfcntrs.xml UFC: output data, output requests, incoming
         * UBWC writes, stalls waiting for GBIF write data. */
        a7xx_emit_reg32(ring, 0x8e30u, 2u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e31u, 4u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e32u, 28u) != 0 ||
        a7xx_emit_reg32(ring, 0x8e33u, 31u) != 0)
        return -2;
    return 0;
}

static int a7xx_emit_wait_for_idle(gpu_command_ring *ring)
{
    return ring ? gpu_ring_emit(ring, a7xx_pkt7(0x26u, 0u)) : -1;
}

int adreno_x1_85_3d_emit_x1e_baseline(gpu_command_ring *ring)
{
    /* Exact `a740_raw_magic_regs` values from Mesa's
     * freedreno_devices.py X1-85 entry (chip 0xffff43050c01).  They are a
     * driver-owned hardware profile, never a Mesa renderer input. */
    static const adreno_x1_85_context_reg baseline[] = {
        /* Sysmem uses 256 KiB depth and 64 KiB colour cache per CCU. The
         * dynamic colour offset is encoded separately below. */
        {A7XX_RB_CCU_CNTL, 0x00000001u},
        {0x0e17u, 0x00040004u}, {0xb600u, 0x11100000u},
        {0xb602u, 0x00040724u}, {0xae03u, 0x10001400u},
        {0xae08u, 0x00400400u}, {0xae09u, 0x00430800u},
        {0xae0au, 0x00000000u}, {0x0e10u, 0x00000000u},
        {0x0e11u, 0x00000000u}, {0xae6cu, 0x00000000u},
        {0xae00u, 0x10000000u}, {0x9804u, 0x00001f1fu},
        {0x9e00u, 0x00100000u}, {0x9e24u, 0x21585600u},
        {0xa600u, 0x00008000u}, {0xae06u, 0x00000000u},
        {0xae6au, 0x00000000u}, {0xae6bu, 0x00000080u},
        {0xae73u, 0x00000000u}, {0xab02u, 0x00000000u},
        {0xab01u, 0x00000000u}, {0xab22u, 0x00000000u},
        {0xb310u, 0x00000000u}, {0x0ce2u, 0x00000000u},
        {0x0ce3u, 0x00000000u}, {0x0ce4u, 0x00000000u},
        {0x0ce5u, 0x00000000u}, {0x0ce6u, 0x00000000u},
        {0x0ce7u, 0x00000000u}, {0x80a7u, 0x00000000u},
        {0x8600u, 0x00004800u}, {0x8e79u, 0x00000000u},
        {0x8899u, 0x00000000u}, {0x8e06u, 0x02080000u},
        {0x9600u, 0x02000000u}, {0x0e12u, 0x00000000u},
    };

    if (adreno_x1_85_emit_non_context_regs(
            ring, baseline, sizeof(baseline) / sizeof(baseline[0])) != 0)
        return -1;

    /* Mesa documents RB_CCU_CNTL as static A7xx state which only takes
     * effect after CP_WAIT_FOR_IDLE.  RB_CCU_CACHE_CNTL is dynamic command
     * state, so send it through a direct type-4 packet afterwards, exactly
     * as fd6_emit_gmem_cache_cntl(A7XX, sysmem) does. */
    if (a7xx_emit_wait_for_idle(ring) != 0)
        return -2;
    return a7xx_emit_reg32(ring, A7XX_RB_CCU_CACHE_CNTL,
                           X1_85_CCU_SYSMEM_CACHE_CNTL) == 0 ? 0 : -3;
}

int adreno_x1_85_3d_emit_sysmem_prologue(gpu_command_ring *ring)
{
    /* Clearing all four words of every VFD vertex-buffer descriptor takes
     * 128 writes.  The previous one-word loop cleared only SIZE, leaving a
     * firmware-owned BASE/STRIDE live below a zero fetch count.  An
     * input-free draw must not inherit any vertex-DMA address state. */
    /* 29 static controls + four zeroed window offsets + all 32 complete
     * VFD descriptors require 161 entries.  Leave explicit headroom so a
     * later direct-sysmem reset cannot silently overwrite the kernel stack. */
    adreno_x1_85_context_reg regs[192];
    uint32_t count = 0u;

    if (!ring)
        return -1;
    /* Matches the Gen7 direct-render restore ordering in fd6_emit_restore
     * and fd6_emit_sysmem_prep, without a generic draw-state or descriptor
     * interface. */
    /* fd6_emit_restore / tu_disable_draw_states discard all persistent
     * draw-state groups. Direct register writes do not disable them: a
     * surviving group can replay at DRAW and replace the state just written.
     * DihOS installs its entire state directly, so owns no such groups. */
    if (gpu_ring_emit(ring, a7xx_pkt7(0x43u, 3u)) != 0 ||
        gpu_ring_emit(ring, 1u << 18) != 0 || /* DISABLE_ALL_GROUPS */
        gpu_ring_emit(ring, 0u) != 0 ||      /* null address lo */
        gpu_ring_emit(ring, 0u) != 0 ||      /* null address hi */
        gpu_ring_emit(ring, a7xx_pkt7(0x17u, 1u)) != 0 ||
        gpu_ring_emit(ring, 0x08000001u) != 0 ||
        /* fd6_emit_flushes requires clean before invalidate, including
         * inherited dirty data. Invalidation alone cannot reset a dirty CCU. */
        a7xx_emit_event(ring, 33u) != 0 ||
        a7xx_emit_event(ring, 32u) != 0 ||
        a7xx_emit_event(ring, 25u) != 0 ||
        a7xx_emit_event(ring, 24u) != 0 ||
        a7xx_emit_event(ring, 40u) != 0 ||
        a7xx_emit_event(ring, 51u) != 0 ||
        a7xx_emit_wait_for_idle(ring) != 0 ||
        /* Mesa marks the stream as direct sysmem rendering before a draw.
         * CP_SET_MARKER (0x65) is the Gen7 render-mode packet. */
        gpu_ring_emit(ring, a7xx_pkt7(0x65u, 1u)) != 0 ||
        gpu_ring_emit(ring, 1u) != 0 || /* RM6_DIRECT_RENDER */
        /* Match fd6_emit_sysmem_prep exactly: global skipping is off, local
         * skipping is on, and visibility is overridden for direct sysmem.
         * These are CP controls, not draw-state packets. */
        gpu_ring_emit(ring, a7xx_pkt7(0x1du, 1u)) != 0 ||
        gpu_ring_emit(ring, 0u) != 0 ||
        gpu_ring_emit(ring, a7xx_pkt7(0x23u, 1u)) != 0 ||
        gpu_ring_emit(ring, 1u) != 0 ||
        gpu_ring_emit(ring, a7xx_pkt7(0x64u, 1u)) != 0 ||
        gpu_ring_emit(ring, 1u) != 0 ||
        /* Visibility override does not reset a firmware-inherited binning
         * mode.  Turnip explicitly selects mode zero for direct sysmem. */
        gpu_ring_emit(ring, a7xx_pkt7(0x63u, 1u)) != 0 ||
        gpu_ring_emit(ring, 0u) != 0)
        return -2;

#define STATIC_REG(offset, value) do { regs[count++] = (adreno_x1_85_context_reg){ (offset), (value) }; } while (0)
    /* Mesa fd6_emit_static_context_regs, pruned only for functionality the
     * signed first profile cannot use (tessellation, streamout, descriptors,
     * depth/stencil). Explicitly clearing VFD buffers matters: it prevents a
     * stale prior context from fetching an inherited GPU address. */
    STATIC_REG(0xa009u, 0x3u);       /* VFD_MODE_CNTL: vertex + instance */
    STATIC_REG(0x8811u, 0x10u);      /* RB_MODE_CNTL */
    STATIC_REG(0x8101u, 0u);         /* GRAS_LRZ_PS_INPUT_CNTL */
    STATIC_REG(0x8109u, 0u);         /* GRAS_LRZ_PS_SAMPLEFREQ_CNTL */
    STATIC_REG(A7XX_GRAS_MODE_CNTL, 0x2u);
    STATIC_REG(0x8818u, 0u);         /* RB_UNKNOWN_8818 */
    STATIC_REG(0x9236u, 0u);         /* VPC_REPLACE_MODE_CNTL */
    STATIC_REG(0x9300u, 0u);         /* VPC_ROTATION_CNTL */
    /* Ordinary direct rendering must disable stream-out when no SO buffers
     * are bound.  Bit zero is explicitly VPC_SO_OVERRIDE.DISABLE. */
    STATIC_REG(A7XX_VPC_SO_OVERRIDE, A7XX_VPC_SO_DISABLE);
    STATIC_REG(0x9107u, 0u);         /* VPC_RAST_STREAM_CNTL */
    STATIC_REG(0x9317u, 0u);         /* VPC_RAST_STREAM_CNTL_V2 */
    STATIC_REG(0x9b07u, 0u);         /* PC_STEREO_RENDERING_CNTL */
    STATIC_REG(0xb183u, 0u);         /* TPL1_PS_SWIZZLE_CNTL */
    STATIC_REG(0x8099u, 0u);         /* GRAS_SU_CONSERVATIVE_RAS_CNTL */
    STATIC_REG(0x809bu, 0u);         /* GRAS_SU_VS_SIV_CNTL */
    STATIC_REG(0x80a0u, 0x2u);       /* GRAS_SC_CNTL, CCU cache line 2 */
    /* A7xx direct sysmem uses the per-target RB_BUFFER_CNTL later in the
     * draw state.  There is no global sysmem-domain bit to set here. */
    STATIC_REG(A7XX_GRAS_SC_BIN_CNTL, A7XX_DIRECT_SYSMEM_BIN_CNTL);
    STATIC_REG(A7XX_RB_CNTL, 0u);
    STATIC_REG(0x8007u, 0u);         /* GRAS_LRZ_CB_CNTL (no CB) */
    /* Mesa's set_window_offset(0, 0), required for direct sysmem rendering.
     * These are command-state registers, not framebuffer metadata: inherited
     * display firmware offsets can move all raster writes off the target. */
    STATIC_REG(A7XX_RB_WINDOW_OFFSET, 0u);
    STATIC_REG(A7XX_RB_RESOLVE_WINDOW_OFFSET, 0u);
    STATIC_REG(A7XX_SP_WINDOW_OFFSET, 0u);
    STATIC_REG(A7XX_TPL1_WINDOW_OFFSET, 0u);
    STATIC_REG(0xb986u, 0xfcfcu);    /* SP_REG_PROG_ID_3 invalid regids */
    STATIC_REG(A7XX_VFD_RENDER_MODE, A7XX_RENDERING_PASS);
    STATIC_REG(0xa008u, 0u);         /* VFD_STEREO_RENDERING_CNTL */
    STATIC_REG(0x9305u, 0u);         /* VPC_SO_CNTL */
    STATIC_REG(0x8100u, 0u);         /* GRAS_LRZ_CNTL */
    STATIC_REG(0x810bu, 0u);         /* GRAS_LRZ_CNTL2 */
    STATIC_REG(0x8898u, 0u);         /* RB_LRZ_CNTL */
    STATIC_REG(0x8870u, 0u);         /* RB_DEPTH_PLANE_CNTL */
    STATIC_REG(0x8094u, 0u);         /* GRAS_SU_DEPTH_PLANE_CNTL */
    STATIC_REG(0x930au, 0u);         /* VPC_UNKNOWN_CNTL */
    for (uint32_t i = 0u; i < 32u; ++i)
    {
        const uint32_t base = 0xa010u + i * 4u;

        STATIC_REG(base, 0u);        /* VFD_VERTEX_BUFFER[i].BASE lo */
        STATIC_REG(base + 1u, 0u);   /* VFD_VERTEX_BUFFER[i].BASE hi */
        STATIC_REG(base + 2u, 0u);   /* VFD_VERTEX_BUFFER[i].SIZE */
        STATIC_REG(base + 3u, 0u);   /* VFD_VERTEX_BUFFER[i].STRIDE */
    }
#undef STATIC_REG
    if (adreno_x1_85_emit_context_regs(ring, regs, count) != 0)
        return -3;
    /* Reassert the A7xx bin setup with command packets so inherited display
     * firmware state cannot affect this direct-sysmem draw. */
    if (a7xx_emit_reg32(ring, A7XX_GRAS_SC_BIN_CNTL,
                         A7XX_DIRECT_SYSMEM_BIN_CNTL) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_CNTL, 0u) != 0)
        return -4;
    return 0;
}

static uint32_t a7xx_pack_footprint(const mesart_pipeline_stage_state *stage,
                                    uint8_t fragment)
{
    uint32_t value;

    value = ((uint32_t)stage->half_reg_footprint << 1) |
            ((uint32_t)stage->full_reg_footprint << 7) |
            ((uint32_t)stage->branchstack << 13);
    if (stage->flags & MESART_PIPELINE_STAGE_FLAG_MERGED_REGS)
        value |= fragment ? 0x80000000u : 0x00100000u;
    if (stage->flags & MESART_PIPELINE_STAGE_FLAG_EARLY_PREAMBLE)
        value |= fragment ? 0x10000000u : 0x00200000u;
    if (fragment)
    {
        /* The first profile has no derivatives yet, but overlap is part of
         * Mesa's normal fragment-program state and is safe for this fixed
         * no-kill profile. */
        value |= A7XX_SP_PS_INOUT_REG_OVERLAP;
        if (stage->flags & MESART_PIPELINE_STAGE_FLAG_DOUBLE_THREAD)
            value |= A7XX_SP_PS_CNTL_0_THREAD128;
        if (stage->flags & MESART_PIPELINE_STAGE_FLAG_NEEDS_FULL_QUAD)
            value |= 0x00800000u;
        if (stage->flags & MESART_PIPELINE_STAGE_FLAG_NEEDS_PIXLOD)
            value |= 0x04000000u;
    }
    return value;
}

static uint32_t a7xx_pack_output(const mesart_pipeline_varying *varyings,
                                 uint32_t first, uint32_t count)
{
    uint32_t value = 0u;

    for (uint32_t i = 0u; i < count; ++i)
    {
        const mesart_pipeline_varying *varying = &varyings[first + i];
        value |= (uint32_t)varying->regid << (i * 16u);
        value |= (uint32_t)varying->compmask << (i * 16u + 8u);
    }
    return value;
}

static uint32_t a7xx_pack_vpc_dest(const mesart_pipeline_varying *varyings,
                                   uint32_t first, uint32_t count)
{
    uint32_t value = 0u;

    for (uint32_t i = 0u; i < count; ++i)
        value |= (uint32_t)varyings[first + i].location << (i * 8u);
    return value;
}

static uint32_t a7xx_pack_scissor(uint32_t x, uint32_t y)
{
    return (x & 0xffffu) | ((y & 0xffffu) << 16);
}

static uint32_t a7xx_float_bits(float value)
{
    union { float value; uint32_t bits; } convert = {value};
    return convert.bits;
}

static uint32_t a7xx_pack_const_config(uint32_t const_vec4s)
{
    /* a6xx.xml: CONSTLEN occupies bits 0..7 with a two-bit hardware
     * granularity (shr=2); ENABLED is bit 8.  The compiler reports vec4s,
     * so preserve the hardware's shifted representation. */
    return (const_vec4s << 2) | A7XX_CONST_ENABLED;
}

static int a7xx_validate_static_constant_data(uint64_t gpu_va,
                                              uint32_t bytes,
                                              uint32_t ubo_index)
{
    if (bytes == 0u)
        return (gpu_va == 0u && ubo_index == MESART_IR3_BLOB_NO_UBO) ? 0 : -1;
    /* The authenticated MIR3 parser already establishes range and alignment
     * inside its immutable kernel allocation.  These checks bind that record
     * to the tighter A7xx direct-UBO packet fields. */
    if (!gpu_va || (gpu_va & 15u) || (gpu_va >> 32) != 0u ||
        (bytes & 15u) || ubo_index >= MESART_IR3_BLOB_MAX_UBOS ||
        bytes / 16u > 0xffffu)
        return -1;
    return 0;
}

int adreno_x1_85_3d_validate_draw(const adreno_x1_85_3d_draw *draw)
{
    const mesart_renderer_graphics_pipeline *pipeline;
    const mesart_pipeline_header *reflection;
    uint64_t minimum_bytes;

    if (!draw || !draw->pipeline || !draw->target || !draw->target_gpu_va)
        return -1;
    pipeline = draw->pipeline;
    reflection = &pipeline->reflection;
    if (!pipeline->ready || !pipeline->pipeline_reflection_ready ||
        !pipeline->vertex_code_gpu_va || !pipeline->fragment_code_gpu_va ||
        reflection->magic != MESART_PIPELINE_MAGIC ||
        reflection->version != MESART_PIPELINE_VERSION ||
        !reflection->vertex_code_dwords || !reflection->fragment_code_dwords ||
        reflection->vertex_code_dwords > 0x3fffu ||
        reflection->fragment_code_dwords > 0x3fffu ||
        !reflection->vertex_instruction_groups ||
        !reflection->fragment_instruction_groups ||
        reflection->vertex_instruction_groups >
            reflection->vertex_code_dwords / 2u ||
        reflection->fragment_instruction_groups >
            reflection->fragment_code_dwords / 2u ||
        reflection->vertex_const_vec4s > 63u ||
        reflection->fragment_const_vec4s > 63u ||
        reflection->vertex_sampler_count || reflection->fragment_sampler_count > 1u ||
        reflection->vertex_app_ubo_count > 1u ||
        reflection->fragment_app_ubo_count > 1u ||
        pipeline->vertex_texture_count || pipeline->fragment_texture_count > 1u ||
        pipeline->vertex_uniform_vec4s > 4u ||
        pipeline->fragment_uniform_vec4s > 4u)
        return -2;
    if ((reflection->vertex_app_ubo_count == 0u) !=
            (draw->vertex_default_ubo_gpu_va == 0u) ||
        (reflection->fragment_app_ubo_count == 0u) !=
            (draw->fragment_default_ubo_gpu_va == 0u) ||
        (draw->vertex_default_ubo_gpu_va &&
         ((draw->vertex_default_ubo_gpu_va & 15u) ||
          draw->vertex_default_ubo_bytes != 64u ||
          !draw->vertex_default_ubo_values)) ||
        (draw->fragment_default_ubo_gpu_va &&
         ((draw->fragment_default_ubo_gpu_va & 15u) ||
          draw->fragment_default_ubo_bytes != 64u ||
          !draw->fragment_default_ubo_values)))
        return -2;
    /* VFD consumes literal eight-bit IR3 register encodings.  The pipeline
     * validator has already checked the required vertex-id sentinel case;
     * keep the privileged packet construction explicit about the hardware
     * field width as well. */
    if (reflection->vertex.vertex_id_regid > 0xffu ||
        reflection->vertex.instance_id_regid > 0xffu ||
        reflection->fragment.vertex_id_regid > 0xffu ||
        reflection->fragment.instance_id_regid > 0xffu)
        return -2;
    /* This first VBO profile admits one, and only one, position attribute.
     * MPIP's reflection identifies the compiler-assigned destination
     * register; the address, size, stride, format and contents are owned by
     * the kernel draw descriptor. */
    if (reflection->vertex_attribute_count != 1u ||
        /* IR3 encodes GLSL location zero as VERT_ATTRIB_GENERIC0 (slot 15). */
        reflection->vertex_attribute0_slot != 15u ||
        (reflection->vertex_attribute0_compmask != 0x3u &&
         reflection->vertex_attribute0_compmask != 0xfu) ||
        reflection->vertex_attribute0_regid >= MESART_PIPELINE_INVALID_REGID ||
        !draw->vertex_buffer_gpu_va ||
        (draw->vertex_buffer_gpu_va & 7u) ||
        (draw->rectangle_list > 1u) ||
        draw->ui_geometry > 1u || draw->alpha_blend > 2u ||
        (draw->rectangle_list ? draw->vertex_count != 2u :
         (draw->ui_geometry ? (!draw->vertex_count || draw->vertex_count % 3u ||
             draw->vertex_count > GPU_RENDER_MAX_UI_VERTICES) :
          (draw->vertex_count != 3u && draw->vertex_count != 6u))) ||
        (reflection->vertex_attribute0_compmask == 0x3u &&
         (draw->vertex_buffer_bytes != draw->vertex_count * 8u ||
          draw->vertex_buffer_stride != 8u)) ||
        (reflection->vertex_attribute0_compmask == 0xfu &&
         (draw->vertex_buffer_bytes != draw->vertex_count * 16u ||
          draw->vertex_buffer_stride != 16u)))
        return -2;
    if ((reflection->fragment_sampler_count !=
            pipeline->fragment_texture_count) ||
        (pipeline->fragment_texture_count == 0u &&
         (draw->fragment_sampler_descriptor_gpu_va ||
          draw->fragment_texture_descriptor_gpu_va ||
          draw->fragment_texture_pixels_gpu_va)) ||
        (pipeline->fragment_texture_count == 1u &&
         (!draw->fragment_sampler_descriptor_gpu_va ||
          (draw->fragment_sampler_descriptor_gpu_va & 15u) ||
          !draw->fragment_texture_descriptor_gpu_va ||
          (draw->fragment_texture_descriptor_gpu_va & 63u) ||
          !draw->fragment_texture_pixels_gpu_va ||
          (draw->fragment_texture_pixels_gpu_va & 63u))))
        return -2;
    if (a7xx_validate_static_constant_data(
            pipeline->vertex_constant_data_gpu_va,
            pipeline->vertex_constant_data_bytes,
            pipeline->vertex_constant_data_ubo_index) != 0 ||
        a7xx_validate_static_constant_data(
            pipeline->fragment_constant_data_gpu_va,
            pipeline->fragment_constant_data_bytes,
            pipeline->fragment_constant_data_ubo_index) != 0)
        return -2;
    if (draw->target->format != GPU_RENDER_FORMAT_BGRX8888 ||
        !draw->target->width || !draw->target->height ||
        draw->target->width > 0xffffu || draw->target->height > 0xffffu ||
        draw->target->stride_bytes < draw->target->width * 4u ||
        (draw->target->stride_bytes & 63u) ||
        draw->expand_safe_viewport > 1u ||
        ((draw->clip_width == 0u) != (draw->clip_height == 0u)) ||
        draw->clip_width > draw->target->width ||
        draw->clip_height > draw->target->height ||
        ((draw->viewport_width == 0u) != (draw->viewport_height == 0u)) ||
        draw->viewport_x + draw->viewport_width > draw->target->width ||
        draw->viewport_y + draw->viewport_height > draw->target->height)
        return -3;
    if (draw->ui_geometry && (!draw->scissor.width || !draw->scissor.height ||
        draw->scissor.x >= draw->target->width || draw->scissor.y >= draw->target->height ||
        draw->scissor.width > draw->target->width - draw->scissor.x ||
        draw->scissor.height > draw->target->height - draw->scissor.y)) return -3;
    minimum_bytes = (uint64_t)draw->target->stride_bytes * draw->target->height;
    if (minimum_bytes < draw->target->stride_bytes ||
        draw->target->cpu_bytes < minimum_bytes ||
        reflection->varying_count < 2u || reflection->varying_count > 32u ||
        reflection->varying_stride_dwords > 127u ||
        reflection->position_location >= reflection->varying_stride_dwords ||
        reflection->point_size_location >= reflection->varying_stride_dwords)
        return -4;
    return 0;
}

int adreno_x1_85_3d_emit_draw_state(gpu_command_ring *ring,
                                    const adreno_x1_85_3d_draw *draw)
{
    const mesart_renderer_graphics_pipeline *pipeline;
    const mesart_pipeline_header *reflection;
    /* Texture bases plus interpolation state bring the current profile to
     * 163 writes. Leave bounded growth room, and guard every append: the old
     * 160-entry array overwrote this function's stack during preflight. */
    adreno_x1_85_context_reg regs[192];
    uint32_t reg_count = 0u;
    uint32_t output_registers;
    uint32_t destination_registers;
    int validation_rc;

    if (!ring)
        return -1;
    validation_rc = adreno_x1_85_3d_validate_draw(draw);
    if (validation_rc != 0)
        /* Preserve the validator category for the admission preflight:
         * -11 = malformed pipeline, -12 = unsupported first-profile
         * resource, -13 = render-target contract, -14 = stage reflection.
         * This remains distinct from packet-emission failures below. */
        return -10 + validation_rc;
    pipeline = draw->pipeline;
    reflection = &pipeline->reflection;
    output_registers = (reflection->varying_count + 1u) / 2u;
    destination_registers = (reflection->varying_count + 3u) / 4u;
    if (output_registers > 16u || destination_registers > 8u)
        return -2;

#define REG(offset, value) do { \
    if (reg_count >= sizeof(regs) / sizeof(regs[0])) return -2; \
    regs[reg_count++] = (adreno_x1_85_context_reg){ (offset), (value) }; \
} while (0)
    /* Source: Mesa fd6_program.cc and a6xx.xml.  The first profile admits no
     * private/shared memory, attributes, application UBOs or kill; Mesa's
     * immutable embedded $consts UBO is bound separately below. */
    /* Mesa's GLSL path selects ISAMMODE_GL (2 << 1) as well as constant
     * demotion.  Leaving ISAMMODE at zero means an undefined instruction
     * fetch mode, which can consume a draw without ever retiring RB_DONE. */
    REG(A7XX_SP_MODE_CNTL, 0x5u);
    /* TPL1 has its own instruction-fetch mode register.  Mesa programs this
     * alongside SP_MODE_CNTL; it is not inherited from SP.  A zero TPL1
     * mode selects neither GL ISAM behavior nor the required data-type
     * override, which is enough for a shader draw to wedge after CP accepts
     * it.  0xa2 is ISAMMODE_GL + Mesa's nearest-mip round mode + destination
     * data-type override.
     */
    REG(A7XX_TPL1_MODE_CNTL, A7XX_TPL1_MODE_GL);
    REG(A7XX_SP_VS_CONST_CONFIG,
        a7xx_pack_const_config(reflection->vertex_const_vec4s));
    REG(A7XX_SP_HS_CONST_CONFIG, 0u);
    REG(A7XX_SP_DS_CONST_CONFIG, 0u);
    REG(A7XX_SP_GS_CONST_CONFIG, 0u);
    REG(A7XX_SP_PS_CONST_CONFIG,
        a7xx_pack_const_config(reflection->fragment_const_vec4s));
    REG(A7XX_SP_VS_CONFIG, A7XX_SP_XS_MESA_GRAPHICS);
    REG(A7XX_SP_HS_CONFIG, 0u);
    REG(A7XX_SP_DS_CONFIG, 0u);
    REG(A7XX_SP_GS_CONFIG, 0u);
    REG(A7XX_SP_PS_CONFIG, A7XX_SP_XS_MESA_GRAPHICS);
    REG(A7XX_SP_GFX_UAV_BASE, 0u);
    REG(A7XX_SP_GFX_UAV_BASE + 1u, 0u);
    REG(A7XX_SP_GFX_USIZE, 0u);
    REG(A7XX_SP_VS_CNTL_0, a7xx_pack_footprint(&reflection->vertex, 0u));
    REG(A7XX_SP_VS_INSTR_SIZE, reflection->vertex_instruction_groups);
    REG(A7XX_SP_VS_BOOLEAN_CF_MASK, 0u);
    REG(A7XX_SP_VS_PROGRAM_COUNTER, 0u);
    REG(A7XX_SP_VS_BASE, (uint32_t)pipeline->vertex_code_gpu_va);
    REG(A7XX_SP_VS_BASE + 1u, (uint32_t)(pipeline->vertex_code_gpu_va >> 32));
    REG(A7XX_SP_VS_PVT_MEM_PARAM, 0u);
    REG(A7XX_SP_VS_PVT_MEM_BASE, 0u);
    REG(A7XX_SP_VS_PVT_MEM_BASE + 1u, 0u);
    REG(A7XX_SP_VS_PVT_MEM_SIZE, 0u);
    REG(A7XX_SP_VS_TSIZE, 0u);
    REG(A7XX_SP_VS_PVT_MEM_STACK_OFFSET, 0u);
    REG(A7XX_SP_VS_VGS_CNTL, 0u);
    REG(A7XX_SP_PS_CNTL_0,
        a7xx_pack_footprint(&reflection->fragment, 1u) |
        (reflection->fragment.total_varying_components ?
             A7XX_SP_PS_CNTL_0_VARYING : 0u));
    REG(A7XX_SP_PS_INSTR_SIZE, reflection->fragment_instruction_groups);
    REG(A7XX_SP_PS_BOOLEAN_CF_MASK, 0u);
    REG(A7XX_SP_PS_PROGRAM_COUNTER, 0u);
    REG(A7XX_SP_PS_BASE, (uint32_t)pipeline->fragment_code_gpu_va);
    REG(A7XX_SP_PS_BASE + 1u, (uint32_t)(pipeline->fragment_code_gpu_va >> 32));
    REG(A7XX_SP_PS_PVT_MEM_PARAM, 0u);
    REG(A7XX_SP_PS_PVT_MEM_BASE, 0u);
    REG(A7XX_SP_PS_PVT_MEM_BASE + 1u, 0u);
    REG(A7XX_SP_PS_PVT_MEM_SIZE, 0u);
    REG(A7XX_SP_PS_TSIZE, pipeline->fragment_texture_count);
    REG(A7XX_SP_PS_SAMPLER_BASE,
        (uint32_t)draw->fragment_sampler_descriptor_gpu_va);
    REG(A7XX_SP_PS_SAMPLER_BASE + 1u,
        (uint32_t)(draw->fragment_sampler_descriptor_gpu_va >> 32));
    REG(A7XX_SP_PS_TEXMEMOBJ_BASE,
        (uint32_t)draw->fragment_texture_descriptor_gpu_va);
    REG(A7XX_SP_PS_TEXMEMOBJ_BASE + 1u,
        (uint32_t)(draw->fragment_texture_descriptor_gpu_va >> 32));
    REG(A7XX_SP_PS_PVT_MEM_STACK_OFFSET, 0u);
    REG(A7XX_SP_PS_VGS_CNTL, 0u);
    /* Texture prefetch is disabled in the host compiler for this first
     * profile. Reflect the one optional smooth UV barycentric register while
     * explicitly invalidating every unused fragment system-value slot. */
    REG(A7XX_SP_PS_INITIAL_TEX_LOAD_CNTL,
        0x01ff7fc0u |
        (reflection->fragment.vertex_id_regid ==
             MESART_PIPELINE_INVALID_REGID ? 0x8u : 0u));
    REG(A7XX_SP_PS_CNTL_1,
        0x00000300u +
        (reflection->fragment.vertex_id_regid !=
             MESART_PIPELINE_INVALID_REGID ? 2u : 0u) +
        (reflection->fragment.instance_id_regid !=
             MESART_PIPELINE_INVALID_REGID ? 2u : 0u));
    REG(A7XX_SP_PS_WAVE_CNTL,
        ((reflection->fragment.flags & MESART_PIPELINE_STAGE_FLAG_DOUBLE_THREAD) ?
             A7XX_SP_PS_WAVE_CNTL_THREAD128 : 0u) |
        (reflection->fragment.total_varying_components ?
             A7XX_SP_PS_WAVE_CNTL_VARYINGS : 0u));
    REG(A7XX_SP_LB_PARAM_LIMIT, 0x7u);
    REG(A7XX_SP_REG_PROG_ID_0, 0xfcfcfcfcu);
    REG(A7XX_SP_REG_PROG_ID_1,
        (uint32_t)reflection->fragment.vertex_id_regid |
        ((uint32_t)reflection->fragment.instance_id_regid << 8) |
        0xfcfc0000u);
    REG(A7XX_SP_REG_PROG_ID_2, 0xfcfcfcfcu);
    REG(A7XX_SP_REG_PROG_ID_3, 0x0000fcfcu);
    REG(A7XX_SP_VS_OUTPUT_CNTL, reflection->varying_count);
    for (uint32_t i = 0u; i < output_registers; ++i)
    {
        uint32_t remaining = reflection->varying_count - i * 2u;
        REG(A7XX_SP_VS_OUTPUT_REG + i,
            a7xx_pack_output(reflection->varyings, i * 2u,
                             remaining > 2u ? 2u : remaining));
    }
    for (uint32_t i = 0u; i < destination_registers; ++i)
    {
        uint32_t remaining = reflection->varying_count - i * 4u;
        REG(A7XX_SP_VS_VPC_DEST_REG + i,
            a7xx_pack_vpc_dest(reflection->varyings, i * 4u,
                               remaining > 4u ? 4u : remaining));
    }
    /* The linker locations are fields where zero is a valid location, so
     * absent values must be written as A7xx's explicit 0xff sentinel rather
     * than left at zero.  This matches fd6_program's no-layer/no-view path. */
    REG(A7XX_VPC_VS_CNTL, reflection->varying_stride_dwords |
        ((uint32_t)reflection->position_location << 8) |
        ((uint32_t)reflection->point_size_location << 16));
    /* These are Mesa's ordinary triangle-raster defaults.  They must be
     * written rather than inherited: the system firmware legitimately uses
     * the same state for non-triangle paths before the kernel takes over. */
    REG(A7XX_PC_CNTL, 0u);             /* no restart, GL vertex ordering */
    REG(A7XX_VPC_PC_CNTL, 0u);
    REG(A7XX_PC_RESTART_INDEX, 0u);
    REG(A7XX_GRAS_SU_CNTL, 0u);
    /* Mesa's A7xx trace programs POLYMODE6_TRIANGLES as 3 in all three
     * raster-stage registers. Zero is not triangle mode. */
    REG(A7XX_VPC_RAST_CNTL, A7XX_POLYMODE6_TRIANGLES);
    REG(A7XX_VPC_PS_RAST_CNTL, A7XX_POLYMODE6_TRIANGLES);
    REG(A7XX_PC_DGEN_RAST_CNTL, A7XX_POLYMODE6_TRIANGLES);
    REG(A7XX_PC_DGEN_SU_CONSERVATIVE_RAS_CNTL, 0u);
    REG(A7XX_PC_VS_CNTL, reflection->varying_stride_dwords | 0x100u);
    REG(A7XX_PC_PS_CNTL, 0u);
    /* VPC_PS_CNTL's low byte is NUMNONPOSVAR, not an invalid-location
     * field. PRIMIDLOC and VIEWIDLOC are VPC locations and therefore use
     * Mesa's 0xff location sentinel, not IR3's r63.x (0xfc) sentinel. */
    REG(A7XX_VPC_PS_CNTL,
        (uint32_t)reflection->fragment.total_varying_components |
        ((uint32_t)0xffu << 8) |
        (reflection->fragment.total_varying_components ? 0x00010000u : 0u) |
        ((uint32_t)0xffu << 24));
    /* RECTLIST has only two real vertices. Mesa programs replacement mode
     * 0x9 so VPC supplies the missing corner's interpolants. Keep ordinary
     * triangle interpolation untouched for every other draw profile. */
    REG(0x9200u, 0u); /* VPC_VARYING_INTERP_MODE[0] */
    REG(0x9208u, draw->rectangle_list ? 0x9u : 0u);
    REG(A7XX_VPC_VS_CLIP_CULL_CNTL, 0x00ffff00u);
    REG(A7XX_VPC_VS_CLIP_CULL_CNTL_V2, 0x00ffff00u);
    REG(A7XX_VPC_VS_SIV_CNTL, A7XX_VPC_INVALID_SIV_LOCATION);
    REG(A7XX_VPC_VS_SIV_CNTL_V2, A7XX_VPC_INVALID_SIV_LOCATION);
    REG(A7XX_GRAS_SU_VS_SIV_CNTL, 0u);
    for (uint32_t word = 0u; word < 4u; ++word)
        REG(A7XX_VPC_VARYING_LM_TRANSFER + word,
            ~reflection->varying_mask[word]);
    /* a6xx.xml names bit zero DISABLE. Mesa's direct-sysmem draw path
     * explicitly clears it immediately before CP_DRAW: VPC's primitive path
     * is still needed even without transform-feedback buffers. Keeping it
     * set consumes vertices but produces no raster primitives or RB stores. */
    REG(A7XX_VPC_SO_OVERRIDE, 0u);
    REG(A7XX_GRAS_CL_CNTL, A7XX_GRAS_CL_Z_CLAMP |
        A7XX_GRAS_CL_VP_CLIP_IGNORE);
    REG(A7XX_GRAS_MODE_CNTL, 0x2u);
    /* First profile: one GL-style full-target viewport, no depth buffer. */
    /* The compositor uses proven safely in-clip +/-0.65 geometry and expands
     * it in viewport space.  Put its edges at 0 and extent so top-left fill
     * rules cover every outer pixel; mapping to the outer pixel centres left
     * a visible one-pixel frame. a6xx.xml order is XOFFSET, XSCALE, YOFFSET,
     * YSCALE. */
    const uint32_t viewport_x = draw->viewport_width ? draw->viewport_x : 0u;
    const uint32_t viewport_y = draw->viewport_height ? draw->viewport_y : 0u;
    const uint32_t viewport_width = draw->viewport_width ?
        draw->viewport_width : draw->target->width;
    const uint32_t viewport_height = draw->viewport_height ?
        draw->viewport_height : draw->target->height;
    const float viewport_xscale = draw->expand_safe_viewport ?
        (float)viewport_width * 0.76923076923f :
        (float)viewport_width * 0.5f;
    const float viewport_yscale = draw->expand_safe_viewport ?
        (float)viewport_height * 0.76923076923f :
        (float)viewport_height * 0.5f;
    REG(0x8010u, a7xx_float_bits((float)viewport_x + (float)viewport_width * 0.5f));
    REG(0x8011u, a7xx_float_bits(viewport_xscale));
    REG(0x8012u, a7xx_float_bits((float)viewport_y + (float)viewport_height * 0.5f));
    REG(0x8013u, a7xx_float_bits(viewport_yscale));
    REG(0x8014u, a7xx_float_bits(0.5f));
    REG(0x8015u, a7xx_float_bits(0.5f));
    REG(A7XX_GRAS_SC_SCREEN_SCISSOR, a7xx_pack_scissor(0u, 0u));
    REG(A7XX_GRAS_SC_SCREEN_SCISSOR + 1u,
        a7xx_pack_scissor(draw->target->width - 1u, draw->target->height - 1u));
    REG(A7XX_GRAS_SC_VIEWPORT_SCISSOR, a7xx_pack_scissor(viewport_x, viewport_y));
    REG(A7XX_GRAS_SC_VIEWPORT_SCISSOR + 1u,
        a7xx_pack_scissor(viewport_x + viewport_width - 1u,
                          viewport_y + viewport_height - 1u));
    /* fd6_emit_sysmem_prep() calls set_scissor() for every direct-sysmem
     * pass.  Screen and viewport scissors do not replace this window clip:
     * leaving it inherited can retain a zero-area firmware scissor, which
     * lets CP/RB finish a draw while rasterizing zero fragments. */
    const uint32_t scissor_x=draw->ui_geometry?draw->scissor.x:viewport_x;
    const uint32_t scissor_y=draw->ui_geometry?draw->scissor.y:viewport_y;
    const uint32_t scissor_w=draw->ui_geometry?draw->scissor.width:viewport_width;
    const uint32_t scissor_h=draw->ui_geometry?draw->scissor.height:viewport_height;
    REG(A7XX_GRAS_SC_WINDOW_SCISSOR, a7xx_pack_scissor(scissor_x, scissor_y));
    REG(A7XX_GRAS_SC_WINDOW_SCISSOR + 1u,
        a7xx_pack_scissor(scissor_x + scissor_w - 1u, scissor_y + scissor_h - 1u));
    /* Mesa's paired A7xx set_scissor() write.  It is inert for this 3D draw
     * but prevents inherited 2D/scissor state from disagreeing with GRAS. */
    REG(A7XX_GRAS_A2D_SCISSOR, a7xx_pack_scissor(scissor_x, scissor_y));
    REG(A7XX_GRAS_A2D_SCISSOR + 1u,
        a7xx_pack_scissor(scissor_x + scissor_w - 1u, scissor_y + scissor_h - 1u));
    /* Keep the first visible proof independent from the gl_VertexID
     * sideband path: Mesa reflects one vec2 position attribute and the
     * kernel supplies its fixed three-vertex buffer.  0xc6700000 is Mesa's
     * A7xx VFD_FETCH encoding for R32G32_FLOAT (format 0x67, UNK30, FLOAT).
     */
    REG(A7XX_VFD_CNTL_0, 0x00000101u); /* one fetch and one decode */
    REG(A7XX_VFD_CNTL_1,
        (uint32_t)reflection->vertex.vertex_id_regid |
        ((uint32_t)reflection->vertex.instance_id_regid << 8) |
        ((uint32_t)MESART_PIPELINE_INVALID_REGID << 16) |
        ((uint32_t)MESART_PIPELINE_INVALID_REGID << 24));
    REG(A7XX_VFD_CNTL_2, 0x0000fcfcu);
    REG(A7XX_VFD_CNTL_3, 0xfcfcfcfcu);
    REG(A7XX_VFD_CNTL_4, 0x000000fcu);
    REG(A7XX_VFD_CNTL_5, 0x0000fcfcu);
    REG(A7XX_VFD_CNTL_6, 0u);
    REG(A7XX_VFD_MODE_CNTL, 0x3u);
    REG(A7XX_VFD_RENDER_MODE, A7XX_RENDERING_PASS);
    REG(0xa00eu, 0u);                /* VFD_INDEX_OFFSET */
    REG(0xa00fu, 0u);                /* VFD_INSTANCE_START_OFFSET */
    REG(A7XX_VFD_VERTEX_BUFFER_BASE, (uint32_t)draw->vertex_buffer_gpu_va);
    REG(A7XX_VFD_VERTEX_BUFFER_BASE + 1u,
        (uint32_t)(draw->vertex_buffer_gpu_va >> 32));
    REG(A7XX_VFD_VERTEX_BUFFER_SIZE, draw->vertex_buffer_bytes);
    REG(A7XX_VFD_VERTEX_BUFFER_STRIDE, draw->vertex_buffer_stride);
    REG(A7XX_VFD_FETCH_INSTR,
        reflection->vertex_attribute0_compmask == 0xfu ?
            0xc8200000u : 0xc6700000u);
    REG(A7XX_VFD_FETCH_INSTR + 1u, 1u);
    REG(A7XX_VFD_DEST_CNTL,
        (uint32_t)reflection->vertex_attribute0_compmask |
        ((uint32_t)reflection->vertex_attribute0_regid << 4));
    /* Establish the exact optional smooth-UV interpolation path, and do not
     * inherit alpha-test, depth, or stencil enables from display firmware. */
    REG(0x8005u, reflection->fragment.total_varying_components ?
                      0x1u : 0u);    /* GRAS_CL_INTERP_CNTL */
    REG(0x8809u, reflection->fragment.total_varying_components ?
                      0x401u : 0u);  /* RB_INTERP_CNTL + INTERP_EN */
    REG(0x880au, 0u);                /* RB_PS_INPUT_CNTL */
    REG(0x8810u, 0u);                /* RB_PS_SAMPLEFREQ_CNTL */
    REG(0x880eu, 0u);                /* RB_DITHER_CNTL */
    REG(0x8864u, 0u);                /* RB_ALPHA_TEST_CNTL */
    REG(0x8871u, 0u);                /* RB_DEPTH_CNTL */
    REG(0x8880u, 0u);                /* RB_STENCIL_CNTL */
    REG(0x8114u, 0u);                /* GRAS_SU_DEPTH_CNTL */
    REG(0x8115u, 0u);                /* GRAS_SU_STENCIL_CNTL */
    /* Mesa has no A7xx RB_RENDER_CNTL write in its direct-sysmem path; the
     * hardware's reset value zero is the correct Gen7 default. */
    REG(A7XX_RB_RENDER_CNTL, 0u);
    REG(A7XX_GRAS_SU_RENDER_CNTL, 0u);
    REG(A7XX_SP_RENDER_CNTL, 0u);
    /* The target is one-sample. Mesa programs all seven MSAA controls even
     * for that case, rather than trusting a previous GPU context. */
    REG(0xb300u, 0u);
    REG(0xb301u, 0x4u);
    REG(0x80a2u, 0u);
    REG(0x80a3u, 0x4u);
    REG(0x8802u, 0u);
    REG(0x8803u, 0x4u);
    REG(0x88d5u, 0u);
    /* The Mesa direct-sysmem begin sequence deliberately marks every
     * attachment class as sysmem, even when this profile binds only RT0.
     * That prevents stale GMEM/depth routing from a previous context. */
    REG(A7XX_RB_BUFFER_CNTL, A7XX_RB_ALL_BUFFERS_SYSMEM);
    /* A7xx's sysmem render-begin sequence explicitly selects the sysmem
     * clear-target mode, even though this first pipeline issues no clear. */
    REG(A7XX_RB_CLEAR_TARGET, 0u);
    const uint32_t mrt_control = A7XX_RB_MRT_CONTROL_REPLACE | (draw->alpha_blend ? 3u : 0u);
    /* Retained windows already accumulated coverage during rasterization.
     * Sample their RGB with ONE, not SRC_ALPHA, to avoid double attenuation. */
    const uint32_t mrt_blend_control = draw->alpha_blend == 2u ? 0x07010701u :
        draw->alpha_blend ? 0x07010706u : 0x00010001u;
    REG(A7XX_RB_MRT_CONTROL, mrt_control);
    /* fd6_emit_blend programs every attachment's factors even when blending
     * is disabled.  Explicit source-one/destination-zero ADD is the normal
     * replace path and prevents an inherited blend descriptor from discarding
     * RT0's fragment colour. */
    /* Mesa a6xx.xml: SRC_ALPHA=6, INV_SRC_ALPHA=7; straight RGB,
     * source-one alpha. Keep this kernel-only and independent of artifacts. */
    REG(A7XX_RB_MRT_BLEND_CONTROL, mrt_blend_control);
    REG(A7XX_RB_MRT_BUF_INFO, A7XX_FMT_8_8_8_8_UNORM |
        (A7XX_TILE_LINEAR << 8) | (A7XX_SWAP_WXYZ << 13));
    /* A7xx encodes both linear-MRT pitch fields in 64-byte units (the
     * generated a6xx.xml declares `shr=6`).  Feeding raw byte counts makes
     * the RB walk each row 64x too far, so a draw can retire without ever
     * reaching the imported scanout surface.  Validation above requires a
     * 64-byte stride, making this conversion exact and lossless. */
    REG(A7XX_RB_MRT_PITCH, draw->target->stride_bytes >> 6);
    REG(A7XX_RB_MRT_ARRAY_PITCH,
        (uint32_t)(((uint64_t)draw->target->stride_bytes *
                    draw->target->height) >> 6));
    REG(A7XX_RB_MRT_BASE, (uint32_t)draw->target_gpu_va);
    REG(A7XX_RB_MRT_BASE + 1u, (uint32_t)(draw->target_gpu_va >> 32));
    REG(A7XX_RB_MRT_BASE_GMEM, 0u);
    /* Disable stale UBWC flag-buffer state and state the one linear MRT's
     * exact output contract, as fd6_emit_mrt/build_prog_fb_rast do. */
    REG(0x8903u, 0u);                /* RB_COLOR_FLAG_BUFFER_ADDR(0) lo */
    REG(0x8904u, 0u);                /* RB_COLOR_FLAG_BUFFER_ADDR(0) hi */
    REG(0x8905u, 0u);                /* RB_COLOR_FLAG_BUFFER_PITCH(0) */
    REG(0x8102u, A7XX_FMT_8_8_8_8_UNORM); /* GRAS_LRZ_MRT_BUFFER_INFO_0 */
    REG(0x8004u, 0u);                /* GRAS_CL_ARRAY_SIZE */
    REG(A7XX_RB_SRGB_CNTL, 0u);
    REG(A7XX_SP_SRGB_CNTL, 0u);
    REG(A7XX_RB_PS_OUTPUT_CNTL, 0u);
    REG(A7XX_RB_PS_MRT_CNTL, 1u);
    REG(A7XX_RB_PS_OUTPUT_MASK, 0xfu);
    /* fd6_blend.cc leaves both blend-enable and independent-blend clear for
     * a single replacement MRT.  Keep the full RB sample mask, but do not
     * route the shader through an unbound independent-blend descriptor. */
    REG(A7XX_SP_BLEND_CNTL, draw->alpha_blend ? 1u : 0u);
    REG(A7XX_RB_BLEND_CNTL, A7XX_RB_BLEND_CNTL_NO_BLEND | (draw->alpha_blend ? 1u : 0u));
    REG(A7XX_SP_PS_OUTPUT_MASK, 0xfu);
    /* Depth/sample-mask/stencil outputs are absent.  A7xx uses r63.x
     * (0xfc), not zero, as the disabled register sentinel. */
    REG(A7XX_SP_PS_OUTPUT_CNTL, 0xfcfcfc00u);
    REG(A7XX_SP_PS_MRT_CNTL, 1u);
    REG(A7XX_SP_PS_OUTPUT_REG, reflection->fragment.primary_output_regid);
    REG(A7XX_SP_PS_MRT_REG, A7XX_FMT_8_8_8_8_UNORM);
    /* IR3 aliases constant-folded fragment-colour components to the
     * authenticated static constant pool.  Mesa's fd6_program emits these
     * two fields from aliased_components; leaving them zero can execute the
     * whole FS yet give RB no colour source. */
    REG(A7XX_SP_PS_OUTPUT_CONST_CNTL,
        reflection->fragment.output_const_mask ? 1u : 0u);
    REG(A7XX_SP_PS_OUTPUT_CONST_MASK,
        reflection->fragment.output_const_mask);
#undef REG
    if (adreno_x1_85_emit_context_regs(ring, regs, reg_count) != 0)
        return -3;
    /* CP_LOAD_STATE6_FRAG records descriptor loads in an eight-entry SP
     * pending-load queue.  Context-reg bunches do not execute the special
     * clear semantics of this command-only register; doing that leaked two
     * entries per compositor draw and wedged HLSQ/SP on draw nine. */
    if (a7xx_emit_reg32(ring, A7XX_SP_UPDATE_CNTL,
                        A7XX_SP_UPDATE_GRAPHICS_STATE) != 0)
        return -3;
    if (pipeline->fragment_texture_count &&
        a7xx_emit_fragment_texture_state(
            ring, draw->fragment_sampler_descriptor_gpu_va,
            draw->fragment_texture_descriptor_gpu_va) != 0)
        return -3;
    /* Mesa emits the complete render-target attachment block through its
     * command-register builder, rather than relying on context restore.
     * Keeping only RB_BUFFER_CNTL outside the bunch lets an inherited
     * firmware attachment shadow a valid shader draw: RB can execute every
     * fragment yet route no colour store to RT0.  Reassert the whole one-MRT
     * direct-sysmem contract immediately before the draw. Preserve the
     * requested blend mode: forcing replace here makes transparent glyph
     * texels overwrite the retained background with black. */
    if (a7xx_emit_reg32(ring, A7XX_RB_CNTL, 0u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_BUFFER_CNTL,
                         A7XX_RB_ALL_BUFFERS_SYSMEM) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_CLEAR_TARGET, 0u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_CONTROL,
                         mrt_control) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_BLEND_CONTROL,
                         mrt_blend_control) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_BUF_INFO,
                         A7XX_FMT_8_8_8_8_UNORM |
                         (A7XX_TILE_LINEAR << 8) |
                         (A7XX_SWAP_WXYZ << 13)) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_PITCH,
                         draw->target->stride_bytes >> 6) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_ARRAY_PITCH,
                         (uint32_t)(((uint64_t)draw->target->stride_bytes *
                                     draw->target->height) >> 6)) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_BASE,
                         (uint32_t)draw->target_gpu_va) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_BASE + 1u,
                         (uint32_t)(draw->target_gpu_va >> 32)) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_MRT_BASE_GMEM, 0u) != 0 ||
        a7xx_emit_reg32(ring, 0x8903u, 0u) != 0 ||
        a7xx_emit_reg32(ring, 0x8904u, 0u) != 0 ||
        a7xx_emit_reg32(ring, 0x8905u, 0u) != 0 ||
        a7xx_emit_reg32(ring, 0x8102u,
                         A7XX_FMT_8_8_8_8_UNORM) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_SRGB_CNTL, 0u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_SRGB_CNTL, 0u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_PS_OUTPUT_CNTL, 0u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_PS_MRT_CNTL, 1u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_RB_PS_OUTPUT_MASK, 0xfu) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_OUTPUT_MASK, 0xfu) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_OUTPUT_CNTL, 0xfcfcfc00u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_MRT_CNTL, 1u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_OUTPUT_REG,
                         reflection->fragment.primary_output_regid) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_MRT_REG,
                         A7XX_FMT_8_8_8_8_UNORM) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_OUTPUT_CONST_CNTL,
                         reflection->fragment.output_const_mask ? 1u : 0u) != 0 ||
        a7xx_emit_reg32(ring, A7XX_SP_PS_OUTPUT_CONST_MASK,
                         reflection->fragment.output_const_mask) != 0)
        return -4;
    /* Mesa's NIR constant pool is appended to each MIR3 binary.  Match
     * Turnip's tu6_emit_xs path: bind it by compiler-selected UBO index
     * before the draw, while addresses and packet contents remain wholly
     * kernel-generated. */
    /* The admitted first uniform profile has exactly one default GLSL UBO per
     * stage.  `nir_lower_uniforms_to_ubo` assigns that default block index
     * zero; Mesa's appended $consts data (when present) follows at index one.
     * All descriptors are made here from kernel pool addresses. */
    if (reflection->vertex_app_ubo_count &&
        adreno_x1_85_emit_cp_constant_ubo(
            ring, ADRENO_X1_85_CONSTANT_VERTEX, 0u,
            draw->vertex_default_ubo_gpu_va,
            draw->vertex_default_ubo_bytes / 16u) != 0)
        return -5;
    if (reflection->fragment_app_ubo_count &&
        adreno_x1_85_emit_cp_constant_ubo(
            ring, ADRENO_X1_85_CONSTANT_FRAGMENT, 0u,
            draw->fragment_default_ubo_gpu_va,
            draw->fragment_default_ubo_bytes / 16u) != 0)
        return -6;
    /* IR3's UBO-range analysis promoted these tiny default-block reads into
     * the hardware constant file.  Mesa emits both the descriptor above and
     * this bounded constant upload; omitting the latter makes valid shaders
     * deterministically read zero without raising a GPU fault. */
    if (reflection->vertex_ubo_push_vec4_count &&
        adreno_x1_85_emit_cp_constants(
            ring, ADRENO_X1_85_CONSTANT_VERTEX,
            reflection->vertex_ubo_push_dst_vec4,
            draw->vertex_default_ubo_values +
                4u * reflection->vertex_ubo_push_src_vec4,
            reflection->vertex_ubo_push_vec4_count) != 0)
        return -7;
    if (reflection->fragment_ubo_push_vec4_count &&
        adreno_x1_85_emit_cp_constants(
            ring, ADRENO_X1_85_CONSTANT_FRAGMENT,
            reflection->fragment_ubo_push_dst_vec4,
            draw->fragment_default_ubo_values +
                4u * reflection->fragment_ubo_push_src_vec4,
            reflection->fragment_ubo_push_vec4_count) != 0)
        return -8;
    if (pipeline->vertex_constant_data_bytes &&
        adreno_x1_85_emit_cp_constant_ubo(
            ring, ADRENO_X1_85_CONSTANT_VERTEX,
            pipeline->vertex_constant_data_ubo_index,
            pipeline->vertex_constant_data_gpu_va,
            pipeline->vertex_constant_data_bytes / 16u) != 0)
        return -9;
    if (pipeline->fragment_constant_data_bytes &&
        adreno_x1_85_emit_cp_constant_ubo(
            ring, ADRENO_X1_85_CONSTANT_FRAGMENT,
            pipeline->fragment_constant_data_ubo_index,
            pipeline->fragment_constant_data_gpu_va,
            pipeline->fragment_constant_data_bytes / 16u) != 0)
        return -10;
    return 0;
}
