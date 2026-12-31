#pragma once

/* Native X1E profile: observed shader texture faults start at 0x80000000.
 * Keep surfaces in the already working lower aperture while investigating
 * that hardware/firmware boundary. This is not a general Adreno VA limit.
 * Shader/uniform storage ends before 0x46000000; GMU owns 0x60000000 onward. */
#define GPU_CORE_RENDER_SURFACE_SLOT_BYTES GPU_RENDER_MAX_SURFACE_BYTES
#define GPU_CORE_SURFACE_LOW_BASE 0x46000000ull
#define GPU_CORE_SURFACE_LOW_END  0x60000000ull
#define GPU_CORE_SURFACE_HIGH_BASE 0x62000000ull
#define GPU_CORE_SURFACE_HIGH_END  0x80000000ull
#define GPU_CORE_SURFACE_LOW_SLOTS ((GPU_CORE_SURFACE_LOW_END-GPU_CORE_SURFACE_LOW_BASE)/GPU_CORE_RENDER_SURFACE_SLOT_BYTES)
#define GPU_CORE_SURFACE_HIGH_SLOTS ((GPU_CORE_SURFACE_HIGH_END-GPU_CORE_SURFACE_HIGH_BASE)/GPU_CORE_RENDER_SURFACE_SLOT_BYTES)
#define GPU_CORE_SURFACE_MAPPED_SLOTS (GPU_CORE_SURFACE_LOW_SLOTS+GPU_CORE_SURFACE_HIGH_SLOTS)

static int gpu_core_surface_iova(uint32_t slot,uint64_t *out)
{
    if(!out || slot>=GPU_RENDER_MAX_SURFACES || slot>=GPU_CORE_SURFACE_MAPPED_SLOTS)return -1;
    *out=slot<GPU_CORE_SURFACE_LOW_SLOTS
        ? GPU_CORE_SURFACE_LOW_BASE+(uint64_t)slot*GPU_CORE_RENDER_SURFACE_SLOT_BYTES
        : GPU_CORE_SURFACE_HIGH_BASE+(uint64_t)(slot-GPU_CORE_SURFACE_LOW_SLOTS)*GPU_CORE_RENDER_SURFACE_SLOT_BYTES;
    return 0;
}
