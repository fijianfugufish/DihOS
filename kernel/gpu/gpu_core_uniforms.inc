static int gpu_core_mesart_configure_default_uniforms(
    const mesart_renderer_graphics_pipeline *pipeline,
    adreno_x1_85_3d_draw *draw, uint32_t write_values,
    uint32_t identity_transform, uint32_t resource_slot,
    const float *vertex_uniforms, uint32_t vertex_uniform_count,
    const float *fragment_uniforms, uint32_t fragment_uniform_count)
{
    const mesart_pipeline_header *reflection;
    uint32_t *words;
    uint64_t resource_offset = (uint64_t)resource_slot *
                               GPU_CORE_MESART_RESOURCE_STRIDE;

    if (!pipeline || !draw || vertex_uniform_count > 4u ||
        fragment_uniform_count > 4u ||
        vertex_uniform_count > pipeline->vertex_uniform_vec4s ||
        fragment_uniform_count > pipeline->fragment_uniform_vec4s ||
        (vertex_uniform_count && !vertex_uniforms) ||
        (fragment_uniform_count && !fragment_uniforms))
        return -1;
    reflection = &pipeline->reflection;
    if (reflection->vertex_app_ubo_count > 1u ||
        reflection->fragment_app_ubo_count > 1u)
        return -2;
    if (!reflection->vertex_app_ubo_count &&
        !reflection->fragment_app_ubo_count)
        return 0;
    if (!g_mesart_uniform_pool.cpu ||
        g_mesart_uniform_pool.iova != GPU_CORE_MESART_UNIFORM_POOL_IOVA ||
        g_mesart_uniform_pool.size_bytes != GPU_CORE_MESART_UNIFORM_POOL_BYTES ||
        resource_slot >= GPU_CORE_MESART_RESOURCE_SLOTS ||
        resource_offset + GPU_CORE_MESART_FRAGMENT_UBO_OFFSET +
            GPU_CORE_MESART_DEFAULT_UBO_BYTES >
                g_mesart_uniform_pool.size_bytes)
        return -3;
    if (reflection->vertex_app_ubo_count)
    {
        draw->vertex_default_ubo_gpu_va =
            GPU_CORE_MESART_UNIFORM_POOL_IOVA + resource_offset +
            GPU_CORE_MESART_VERTEX_UBO_OFFSET;
        draw->vertex_default_ubo_bytes = GPU_CORE_MESART_DEFAULT_UBO_BYTES;
        draw->vertex_default_ubo_values =
            (const uint32_t *)((const uint8_t *)g_mesart_uniform_pool.cpu + resource_offset +
                               GPU_CORE_MESART_VERTEX_UBO_OFFSET);
    }
    if (reflection->fragment_app_ubo_count)
    {
        draw->fragment_default_ubo_gpu_va =
            GPU_CORE_MESART_UNIFORM_POOL_IOVA + resource_offset +
            GPU_CORE_MESART_FRAGMENT_UBO_OFFSET;
        draw->fragment_default_ubo_bytes = GPU_CORE_MESART_DEFAULT_UBO_BYTES;
        draw->fragment_default_ubo_values =
            (const uint32_t *)((const uint8_t *)g_mesart_uniform_pool.cpu + resource_offset +
                               GPU_CORE_MESART_FRAGMENT_UBO_OFFSET);
    }
    if (!write_values)
        return 0;

    words = (uint32_t *)((uint8_t *)g_mesart_uniform_pool.cpu + resource_offset);
    for (uint32_t i = 0u; i < GPU_CORE_MESART_DEFAULT_UBO_BYTES / 4u; ++i)
        words[i] = 0u;
    uint32_t *fragment_words =
        (uint32_t *)((uint8_t *)g_mesart_uniform_pool.cpu + resource_offset +
                     GPU_CORE_MESART_FRAGMENT_UBO_OFFSET);
    for (uint32_t i = 0u; i < GPU_CORE_MESART_DEFAULT_UBO_BYTES / 4u; ++i)
        fragment_words[i] = 0u;
    /* vec2 u_translation = (0.25, -0.125), leaving a visibly shifted
     * triangle; vec4 u_colour = unmistakable orange against the teal seed.
     * Values are exact IEEE
     * literals so the host compiler is never asked to encode test data. */
    /* Full-target compositor geometry is already transformed by its
     * viewport.  Applying the standalone test's translation as well pushes
     * the right edge outside the render target and enters X1-85's currently
     * unsupported clipping path. */
    words[0] = identity_transform ? 0u : 0x3e800000u;
    words[1] = identity_transform ? 0u : 0xbe000000u;
    words[2] = 0u;
    words[3] = 0u;
    fragment_words[0] = 0x3f800000u;
    fragment_words[1] = pipeline->fragment_texture_count ? 0x3f800000u : 0x3e19999au;
    fragment_words[2] = pipeline->fragment_texture_count ? 0x3f800000u : 0x3ca3d70au;
    fragment_words[3] = 0x3f800000u;
    if (vertex_uniform_count)
    {
        const uint32_t *values = (const uint32_t *)vertex_uniforms;
        for (uint32_t i = 0u; i < vertex_uniform_count * 4u; ++i)
            words[i] = values[i];
    }
    if (fragment_uniform_count)
    {
        const uint32_t *values = (const uint32_t *)fragment_uniforms;
        for (uint32_t i = 0u; i < fragment_uniform_count * 4u; ++i)
            fragment_words[i] = values[i];
    }
    asm_dma_clean_range((uint8_t *)g_mesart_uniform_pool.cpu + resource_offset,
                        GPU_CORE_MESART_FRAGMENT_UBO_OFFSET +
                            GPU_CORE_MESART_DEFAULT_UBO_BYTES);
    return 0;
}
