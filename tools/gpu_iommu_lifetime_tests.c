#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "gpu/gpu_render.h"
#include "mesart/mesart_renderer.h"
#include "../kernel/gpu/gpu_core_surface_aperture.h"
#include "../kernel/gpu/gpu_iommu.c"
static uint64_t next_physical=0x100000u;
int gpu_buffer_alloc(gpu_buffer *out,uint64_t bytes,uint32_t flags)
{
    *out=(gpu_buffer){.cpu=calloc(1,(size_t)bytes),.phys=next_physical,.size_bytes=bytes,.flags=flags};
    next_physical+=(bytes+4095u)&~4095ull;return out->cpu?0:-1;
}
void gpu_buffer_release(gpu_buffer *b){free(b->cpu);*b=(gpu_buffer){0};}
void gpu_buffer_prepare_for_device(const gpu_buffer *b){assert(b&&b->cpu);}
int main(void)
{
    gpu_iommu_domain domain;assert(!gpu_iommu_domain_init(&domain,40u));
    gpu_buffer a,b;assert(!gpu_buffer_alloc(&a,8192u,0u));assert(!gpu_buffer_alloc(&b,8192u,0u));
    const uint64_t address=0x70000000u;
    assert(!gpu_iommu_map_buffer_with_attributes(&domain,&a,address,0u));
    uint64_t first,second;assert(!gpu_iommu_query_page(&domain,address,&first));
    assert(!gpu_iommu_query_page(&domain,address+4096u,&second));
    gpu_buffer foreign=b;foreign.iova=address;
    assert(gpu_iommu_unmap_buffer(&domain,&foreign)==-2);
    uint64_t leaf;assert(!gpu_iommu_query_page(&domain,address,&leaf)&&leaf==first);
    /* A missing later page cannot partially remove the first page. */
    gpu_buffer too_large=a;too_large.size_bytes=12288u;
    assert(gpu_iommu_unmap_buffer(&domain,&too_large)==-2);
    assert(!gpu_iommu_query_page(&domain,address+4096u,&leaf)&&leaf==second);
    assert(!gpu_iommu_unmap_buffer(&domain,&a)&&domain.mapping_count==0u);
    assert(!gpu_iommu_query_page(&domain,address,&leaf)&&!leaf);
    assert(!gpu_iommu_query_page(&domain,address+4096u,&leaf)&&!leaf);
    gpu_iommu_domain_prepare_for_device(&domain);a.iova=0u;
    assert(!gpu_iommu_map_buffer_with_attributes(&domain,&b,address,0u));
    assert(!gpu_iommu_query_page(&domain,address,&leaf)&&(leaf&GPU_IOMMU_ADDR_MASK)==b.phys);
    assert(!gpu_iommu_unmap_buffer(&domain,&b));b.iova=0u;
    gpu_buffer_release(&a);gpu_buffer_release(&b);gpu_iommu_domain_release(&domain);
    /* Every slot in the native lower aperture, plus other boot resources.
     * Backing pixels are not touched by the page-table model. */
    assert(!gpu_iommu_domain_init(&domain,48u));
    uint8_t dummy=0;
    for(unsigned i=0;i<GPU_CORE_SURFACE_MAPPED_SLOTS;++i) {
        gpu_buffer view={.cpu=&dummy,.phys=0x100000000ull+(uint64_t)i*0x2000000u,.size_bytes=0x2000000u};
        uint64_t va=0;assert(!gpu_core_surface_iova(i,&va));
        assert(va>=0x46000000ull && va+view.size_bytes<=0x80000000ull);
        assert(va+view.size_bytes<=0x60000000ull || va>=0x62000000ull);
        for(unsigned j=0;j<i;++j) {
            uint64_t previous;assert(!gpu_core_surface_iova(j,&previous));
            assert(previous+view.size_bytes<=va);
        }
        assert(!gpu_iommu_map_buffer_with_attributes(&domain,&view,va,0));
        assert(!gpu_iommu_query_page(&domain,va+view.size_bytes-1,&leaf));
        assert((leaf&GPU_IOMMU_ADDR_MASK)==view.phys+view.size_bytes-4096);
    }
    uint64_t rejected=123;
    assert(gpu_core_surface_iova(GPU_CORE_SURFACE_MAPPED_SLOTS,&rejected)<0 && rejected==123);
    assert(gpu_core_surface_iova(0,0)<0);
    gpu_buffer resources={.cpu=&dummy,.phys=0x200000000ull,.size_bytes=64u*1024u*1024u};
    assert(!gpu_iommu_map_buffer_with_attributes(&domain,&resources,0x40000000,0));
    gpu_buffer command={.cpu=&dummy,.phys=0x210000000ull,.size_bytes=MESART_RENDERER_COMMAND_BUFFER_BYTES};
    assert(MESART_RENDERER_COMMAND_BUFFER_GPU_VA>=0x44000000ull);
    assert(MESART_RENDERER_COMMAND_BUFFER_GPU_VA+command.size_bytes<=GPU_CORE_SURFACE_LOW_BASE);
    assert(!gpu_iommu_map_buffer_with_attributes(&domain,&command,MESART_RENDERER_COMMAND_BUFFER_GPU_VA,0));
    assert(domain.table_count<GPU_IOMMU_MAX_TABLES);
    gpu_iommu_domain_release(&domain);
    puts("PASS: exact-owner unmap, atomic rejection and all 28 lower-aperture slots: alignment, non-overlap, reserved holes, boundary rejection and page-table translation (CPU model)");
    return 0;
}
