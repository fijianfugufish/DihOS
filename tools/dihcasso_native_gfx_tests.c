/* Use the production scene allocator with the existing renderer host shims. */
#define main dihcasso_unused_renderer_tests
#include "hyperv_render_tests.c"
#undef main

int dihcasso_test_gfx_reserve(unsigned count)
{
    kgfx_obj_handle objects[64];
    assert(count<=64);
    for(unsigned i=0;i<count;++i) {
        objects[i]=kgfx_obj_add_rect(0,0,1,1,0,black,0);
        if(objects[i].idx<0) {
            while(i)(void)kgfx_obj_destroy(objects[--i]);
            return -1;
        }
    }
    return 0;
}

void dihcasso_test_gfx_busy_desktop(void)
{
    /* Leave the old 1024-object scene with room through the main textbox,
       then exhaust it while the modal's text objects are constructed. */
    for(unsigned i=0;i<860;++i)assert(!dihcasso_test_gfx_reserve(1));
}
