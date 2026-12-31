#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <fstream>
#include <filesystem>
#include <unordered_map>
#include "../sdk/sacx/apps/image_viewer/main.cpp"
struct Node {int x=0,y=0;unsigned w=1,h=1,parent=0,image=0,scale=1,align=0;int z=0,line_spacing=0;bool visible=true;unsigned kind=0,color=0,alpha=255,outline=0,outline_width=0;std::string text;const char *text_ref=nullptr;};
static Node nodes[8192];static unsigned next_node=1,root_node,focused=0;
struct Image {unsigned w=0,h=0;std::vector<uint32_t> pixels;};static Image imgs[4096];
static unsigned screen_w=1120,screen_h=720,button_count=0,textbox_count=0;
static uint64_t ui_seconds=1,ui_real_ms=0;
static uint8_t test_pressed=0;static bool test_held[256]={};
static sacx_mouse_state test_mouse={};
static uint32_t io_checkpoints=0;
static unsigned view_touches=0,title_updates=0,app_log_calls=0,text_set_calls=0;
static unsigned file_write_calls=0,file_read_calls=0,scene_setter_calls=0;
static bool interrupt_recovery_write=false;
static uint64_t view_region_pixels=0,image_region_pixels[4096]={};
static unsigned image_full_touches[4096]={};
static std::vector<uint32_t> published_view;
static unsigned fail_image_create_countdown=0;
static unsigned font_height=29,font_width=12,font_advance[256];
static unsigned scaled(unsigned value,unsigned scale)
{
    unsigned tenths=(scale&0x80000000u)?(((scale&0x7FFFFFFFu)*10+512)/1024):10+scale-1;
    return std::max(1u,(value*std::max(1u,tenths)+5)/10);
}
static unsigned measure(const char *s,unsigned scale)
{unsigned result=0;for(;*s&&*s!='\n';++s)result+=scaled(font_advance[(unsigned char)*s],scale);return result;}
static void load_font_metrics()
{
    std::ifstream f("build/hyperv-assets/OS/System/Fonts/Solarize.psf",std::ios::binary);
    if(!f)f.open("OS/System/Fonts/Solarize.psf",std::ios::binary);
    assert(f&&"Tests require the packaged system font");
    std::vector<unsigned char> data((std::istreambuf_iterator<char>(f)),{});
    auto u32=[&](unsigned offset){unsigned n=0;for(unsigned i=0;i<4;++i)n|=(unsigned)data[offset+i]<<(8*i);return n;};
    assert(u32(0)==0x864AB572);font_height=u32(24);font_width=u32(28);
    for(unsigned c=0;c<256;++c)
    {
        unsigned left=font_width,right=0;bool ink=false;
        for(unsigned y=0;y<font_height;++y)for(unsigned x=0;x<font_width;++x)
            if(data[u32(8)+c*u32(20)+y*((font_width+7)/8)+(x/8)]&(128>>(x%8))){left=std::min(left,x);right=std::max(right,x);ink=true;}
        font_advance[c]=ink?right-left+1:c==' '?std::max(1u,font_width/2):font_width;
    }
}
#ifdef DIHCASSO_NATIVE_GFX
extern "C" int dihcasso_test_gfx_reserve(unsigned);
extern "C" void dihcasso_test_gfx_busy_desktop(void);
static sacx_api native_original;
#endif
static std::unordered_map<std::string,std::vector<uint8_t>> memory_files;
struct OpenFile{std::string path;uint64_t offset=0;bool used=false;};static OpenFile open_files[32];
static unsigned add(unsigned kind,int x,int y,unsigned w,unsigned h){unsigned n=next_node++;assert(n<512);nodes[n].kind=kind;nodes[n].x=x;nodes[n].y=y;nodes[n].w=w;nodes[n].h=h;return n;}
template<typename R,typename... A>static R zero(A...){return R();}
template<typename R,typename... A>static void noop(R(*&p)(A...)){p=zero<R,A...>;}
static bool effective(unsigned i){for(unsigned steps=0;i&&steps<32;++steps){if(!nodes[i].visible)return false;i=nodes[i].parent;}return true;}
static void position(unsigned i,int &x,int &y){x=y=0;for(unsigned steps=0;i&&steps<32;++steps){x+=nodes[i].x;y+=nodes[i].y;i=nodes[i].parent;}}
static std::string node_text(unsigned i){return nodes[i].text_ref?nodes[i].text_ref:nodes[i].text;}
static std::string visible_scene_fingerprint()
{
    std::string result;
    for(unsigned i=1;i<next_node;++i)if(effective(i))
    {
        auto &n=nodes[i];
        for(auto v:{(int)i,n.x,n.y,(int)n.w,(int)n.h,(int)n.parent,n.z,(int)n.scale,(int)n.color,(int)n.alpha,(int)n.outline,(int)n.outline_width,(int)n.image}){result+=std::to_string(v);result+=';';}
        result+=node_text(i);result+='\n';
    }
    return result;
}
static void check_label_lifetimes()
{
    auto check=[](const ui_button &b){if(!b.label)return;const char *p=nodes[b.label].text_ref;assert(p==b.text||p==b.display_text||(b.label==g_zoom_text_obj&&p==g_zoom_text));};
    for(auto &b:g_top)check(b);for(auto &b:g_tools)check(b);for(auto &b:g_layer_rows)check(b);for(auto &b:g_properties)check(b);for(auto &b:g_colors)check(b);for(auto &b:g_workspace)check(b);for(auto &b:g_tab_buttons)check(b);for(auto &b:g_menus)check(b);for(auto &b:g_menu_items)check(b);for(auto &b:g_recent_buttons)check(b);for(auto &b:g_play_buttons)check(b);for(auto &b:g_panel_tabs)check(b);for(auto &b:g_recent_colour_buttons)check(b);for(auto &b:g_film_buttons)check(b);for(auto &b:g_modal_buttons)check(b);check(g_edit_text_button);
    for(auto &b:g_colour_targets)check(b);check(g_deselect_button);assert(nodes[g_heading].text_ref==g_heading_text);
}
static void check_layout()
{
    check_label_lifetimes();
    std::vector<unsigned> controls;
    auto button=[&](const ui_button &b){if(!effective(b.root))return;controls.push_back(b.root);if(!effective(b.label))return;const auto &r=nodes[b.root],&l=nodes[b.label];auto text=node_text(b.label);if(text.find_first_not_of(" \t\n")==std::string::npos)return;assert(measure(text.c_str(),l.scale)<=r.w-8);assert(l.y>=0&&l.y+(int)scaled(font_height,l.scale)<=(int)r.h);};
    if(g_modal_mode!=MODAL_NONE){for(auto &b:g_modal_buttons)button(b);}
    else if(g_open_menu){for(auto &b:g_menu_items)button(b);}
    else
    {
        for(auto &b:g_top)button(b);for(auto &b:g_tools)button(b);for(auto &b:g_layer_rows)button(b);for(auto &b:g_properties)button(b);for(auto &b:g_colors)button(b);for(auto &b:g_workspace)button(b);for(auto &b:g_tab_buttons)button(b);for(auto &b:g_menus)button(b);for(auto &b:g_recent_buttons)button(b);for(auto &b:g_play_buttons)button(b);for(auto &b:g_panel_tabs)button(b);for(auto &b:g_recent_colour_buttons)button(b);for(auto &b:g_film_buttons)button(b);button(g_edit_text_button);
        button(g_deselect_button);for(auto &b:g_colour_targets)button(b);
        for(unsigned i=0;i<FIELD_COUNT;++i)if(g_field_visible[i])
        {
            const auto &label=nodes[g_field_labels[i]],&input=nodes[g_field_roots[i]];
            assert(label.y+(int)scaled(font_height,label.scale)+3<=input.y);assert(measure(node_text(g_field_labels[i]).c_str(),label.scale)<=input.w);
            assert(input.y+(int)input.h+3<=g_field_track_y[i]);assert(input.x>=0&&input.x+(int)input.w<=(int)screen_w);
            controls.push_back(g_field_roots[i]);
        }
    }
    for(unsigned i=0;i<controls.size();++i)
    {
        int x,y;position(controls[i],x,y);const auto &a=nodes[controls[i]];
        assert(x>=0&&y>=0&&x+(int)a.w<=(int)screen_w&&y+(int)a.h<=(int)screen_h);
        for(unsigned j=i+1;j<controls.size();++j)
        {
            int bx,by;position(controls[j],bx,by);const auto &b=nodes[controls[j]];
            bool overlap=x<bx+(int)b.w&&bx<x+(int)a.w&&y<by+(int)b.h&&by<y+(int)a.h;
            if(overlap)std::fprintf(stderr,"overlap: %u (%s) and %u (%s)\n",controls[i],a.text.c_str(),controls[j],b.text.c_str());
            assert(!overlap);
        }
    }
    for(unsigned i=1;i<next_node;++i)if(effective(i)&&nodes[i].kind==1&&!node_text(i).empty())
    {
        const auto &n=nodes[i];auto text=node_text(i);int x,y;position(i,x,y);unsigned widest=0,lines=0;
        for(size_t start=0;start<=text.size();){size_t end=text.find('\n',start);if(end==std::string::npos)end=text.size();widest=std::max(widest,measure(text.substr(start,end-start).c_str(),n.scale));++lines;if(end==text.size())break;start=end+1;}
        if(n.align==1)x-=widest/2;else if(n.align==2)x-=widest;
        if(x<0||x+(int)widest>(int)screen_w||y<0||y+(int)(lines*(scaled(font_height,n.scale)+n.line_spacing)-n.line_spacing)>(int)screen_h)
            std::fprintf(stderr,"text outside window: %u %s\n",i,n.text.c_str());
        assert(x>=0&&x+(int)widest<=(int)screen_w&&y>=0&&y+(int)(lines*(scaled(font_height,n.scale)+n.line_spacing)-n.line_spacing)<=(int)screen_h);
    }
}
static void write_image(const std::string &path,const Image &im)
{
    std::ofstream p(path,std::ios::binary);unsigned char header[18]={};header[2]=2;header[12]=im.w&255;header[13]=im.w>>8;header[14]=im.h&255;header[15]=im.h>>8;header[16]=32;header[17]=0x28;p.write((const char *)header,18);
    for(auto v:im.pixels){char c[4]={(char)v,(char)(v>>8),(char)(v>>16),(char)(v>>24)};p.write(c,4);}
}
static void snapshot(const char *name)
{
    check_layout();
    std::filesystem::create_directories("build/dihcasso-ui");
    std::ofstream f(std::string("build/dihcasso-ui/")+name+".json");
    f<<"{\"width\":"<<screen_w<<",\"height\":"<<screen_h<<",\"nodes\":[";bool first=true;
    for(unsigned i=1;i<next_node;++i)if(effective(i))
    {
        int x,y;position(i,x,y);if(!first)f<<",";first=false;
        int total_z=0;for(unsigned p=i;p;p=nodes[p].parent)total_z+=nodes[p].z;
        f<<"{\"kind\":"<<nodes[i].kind<<",\"x\":"<<x<<",\"y\":"<<y<<",\"w\":"<<nodes[i].w<<",\"h\":"<<nodes[i].h<<",\"color\":"<<nodes[i].color<<",\"scale\":"<<nodes[i].scale<<",\"align\":"<<nodes[i].align<<",\"line_spacing\":"<<nodes[i].line_spacing<<",\"z\":"<<total_z<<",\"text\":\"";
        for(char c:node_text(i)){if(c=='\\'||c=='\"')f<<'\\';if(c=='\n')f<<"\\n";else f<<c;}f<<"\"";
        if(nodes[i].image){auto &im=imgs[nodes[i].image];std::string path=std::string(name)+"_"+std::to_string(i)+".tga";write_image("build/dihcasso-ui/"+path,im);f<<",\"image\":\""<<path<<"\"";}
        f<<",\"alpha\":"<<nodes[i].alpha<<",\"outline\":"<<nodes[i].outline<<",\"outline_width\":"<<nodes[i].outline_width<<"}";
    }f<<"]}";
}
int main()
{
    std::setvbuf(stdout,nullptr,_IONBF,0);
    load_font_metrics();
    sacx_api a={};a.abi_version=1;a.struct_size=sizeof(a);
    noop(a.app_arg_image);
    a.app_exit=[](int status,const char *reason)->int{std::fprintf(stderr,"app_exit(%d): %s\n",status,reason);return status;};
    noop(a.app_set_update);
    noop(a.app_yield);
    noop(a.button_add_rect);
    noop(a.button_root);
    noop(a.button_set_enabled);
    noop(a.button_set_style);
    noop(a.dialog_active);
    noop(a.dialog_open_file);
    noop(a.dialog_save_file);
    noop(a.dir_close);
    noop(a.dir_next);
    noop(a.dir_open);
    noop(a.file_close);
    noop(a.file_mkdir);
    noop(a.file_open);
    noop(a.file_read);
    noop(a.file_size);
    noop(a.file_unlink);
    noop(a.file_write);
    noop(a.gfx_image_set_pos);
    noop(a.gfx_image_set_sample_mode);
    noop(a.gfx_image_set_size);
    noop(a.gfx_obj_add_image_from_img);
    noop(a.gfx_obj_add_rect);
    noop(a.gfx_obj_add_text);
    noop(a.gfx_obj_destroy);
    noop(a.gfx_obj_get_rect);
    noop(a.gfx_obj_set_alpha);
    noop(a.gfx_obj_set_clip_to_parent);
    noop(a.gfx_obj_set_outline_rgb);
    noop(a.gfx_obj_set_outline_width);
    noop(a.gfx_obj_set_parent);
    noop(a.gfx_obj_set_rect);
    noop(a.gfx_obj_set_visible);
    noop(a.gfx_obj_set_z);
    noop(a.gfx_text_set);
    noop(a.gfx_text_set_pos);
    noop(a.gfx_text_set_scale);
    noop(a.gfx_text_set_align);
    noop(a.img_clipboard_get);
    noop(a.img_clipboard_set);
    noop(a.img_create);
    noop(a.img_destroy);
    noop(a.img_load);
    noop(a.img_pixels);
    noop(a.img_size);
    noop(a.img_touch);
    noop(a.input_key_down);
    noop(a.input_key_pressed);
    a.log=[](const char *){++app_log_calls;};
    noop(a.mouse_current_cursor);
    noop(a.mouse_get_state);
    noop(a.mouse_set_cursor);
    noop(a.text_line_height);
    noop(a.textbox_add_rect);
    noop(a.textbox_clear_focus);
    noop(a.textbox_focused);
    noop(a.textbox_root);
    noop(a.textbox_set_bounds);
    noop(a.textbox_set_enabled);
    noop(a.textbox_set_focus);
    noop(a.textbox_set_text);
    noop(a.textbox_text_copy);
    noop(a.time_seconds);
    noop(a.ui_dropdown_create);
    noop(a.window_close_accept);
    noop(a.window_close_cancel);
    noop(a.window_close_requested);
    noop(a.window_create_ex);
    noop(a.window_focused);
    noop(a.window_point_can_receive_input);
    noop(a.window_root);
    noop(a.window_set_close_deferred);
    noop(a.window_set_title);
    noop(a.window_set_visible);
    noop(a.window_visible);

    noop(a.textbox_set_max_len);
    noop(a.ui_dropdown_set_selected);
    noop(a.window_fullscreen);
    noop(a.window_set_fullscreen);
    noop(a.time_ticks);
    a.input_key_down=[](uint8_t key)->int{return test_held[key];};
    a.input_key_pressed=[](uint8_t key)->int{return test_pressed&&key==test_pressed;};
    a.mouse_get_state=[](sacx_mouse_state *mouse)->int{*mouse=test_mouse;return 0;};
    a.mem_alloc=[](uint32_t n,void **out)->int{*out=std::calloc(1,n);return *out?0:-1;};a.mem_free=[](void *p)->int{std::free(p);return 0;};
    noop(a.img_save_cancel);
    a.file_open=[](const char *path,uint32_t flags,uint32_t *out)->int{
        auto it=memory_files.find(path);if(it==memory_files.end()&&!(flags&SACX_FILE_CREATE))return -1;
        if(flags&SACX_FILE_TRUNC)memory_files[path].clear();else if(it==memory_files.end())memory_files[path]={};
        for(unsigned i=1;i<32;++i)if(!open_files[i].used){open_files[i].used=true;open_files[i].path=path;open_files[i].offset=0;*out=i;return 0;}return -1;};
    a.file_read=[](uint32_t i,void *out,uint32_t n,uint32_t *read)->int{++file_read_calls;if(!i||i>=32||!open_files[i].used)return -1;auto &f=open_files[i];auto &v=memory_files[f.path];*read=f.offset<v.size()?(uint32_t)(v.size()-f.offset):0;if(*read>n)*read=n;for(unsigned k=0;k<*read;++k)((uint8_t *)out)[k]=v[f.offset+k];f.offset+=*read;return 0;};
    a.file_write=[](uint32_t i,const void *in,uint32_t n,uint32_t *written)->int{++file_write_calls;if(!i||i>=32||!open_files[i].used)return -1;auto &f=open_files[i];auto &v=memory_files[f.path];if(v.size()<f.offset+n)v.resize((size_t)f.offset+n);for(unsigned k=0;k<n;++k)v[f.offset+k]=((const uint8_t *)in)[k];f.offset+=n;*written=n;if(interrupt_recovery_write){interrupt_recovery_write=false;++test_mouse.x;}return 0;};
    a.file_seek=[](uint32_t i,uint64_t offset)->int{if(!i||i>=32||!open_files[i].used)return -1;open_files[i].offset=offset;return 0;};
    a.file_size=[](uint32_t i)->uint64_t{return memory_files[open_files[i].path].size();};
    a.file_close=[](uint32_t i)->int{if(i<32)open_files[i].used=false;return 0;};
    a.file_unlink=[](const char *path)->int{return memory_files.erase(path)?0:-1;};
    a.file_rename=[](const char *from,const char *to)->int{auto it=memory_files.find(from);if(it==memory_files.end()||memory_files.count(to))return -1;memory_files[to]=std::move(it->second);memory_files.erase(it);return 0;};
    a.time_seconds=[]()->uint64_t{return ui_seconds;};
    a.img_create=[](uint32_t w,uint32_t h,uint32_t c,uint32_t *out)->int{if(fail_image_create_countdown&&!--fail_image_create_countdown)return -1;for(unsigned i=1;i<4096;++i)if(!imgs[i].w){imgs[i].w=w;imgs[i].h=h;imgs[i].pixels.assign((size_t)w*h,c);*out=i;return 0;}return -1;};
    a.img_destroy=[](uint32_t i)->int{imgs[i]=Image{};return 0;};
    a.img_size=[](uint32_t i,uint32_t *w,uint32_t *h)->int{*w=imgs[i].w;*h=imgs[i].h;return *w?0:-1;};
    a.img_pixels=[](uint32_t i,uint32_t **p,uint32_t *s)->int{*p=imgs[i].pixels.data();*s=imgs[i].w;return *s?0:-1;};
    a.img_touch=[](uint32_t image)->int{++image_full_touches[image];if(image==g_view_image){++view_touches;published_view=imgs[image].pixels;}return 0;};
    a.img_publish_region=[](uint32_t image,const uint32_t *source,uint32_t stride,uint32_t x,uint32_t y,uint32_t w,uint32_t h)->int{
        image_region_pixels[image]+=(uint64_t)w*h;auto &im=imgs[image];assert(x+w<=im.w&&y+h<=im.h&&stride>=im.w);
        for(unsigned yy=y;yy<y+h;++yy)for(unsigned xx=x;xx<x+w;++xx)im.pixels[(uint64_t)yy*im.w+xx]=source[(uint64_t)yy*stride+xx];
        if(image==g_view_image){++view_touches;view_region_pixels+=(uint64_t)w*h;assert(published_view.size()==im.pixels.size());for(unsigned yy=y;yy<y+h;++yy)for(unsigned xx=x;xx<x+w;++xx)published_view[(uint64_t)yy*im.w+xx]=im.pixels[(uint64_t)yy*im.w+xx];}return 0;};
    a.window_set_title=[](uint32_t,const char *)->int{++title_updates;return 0;};
    a.img_load=[](const char *,uint32_t *out)->int{if(g_api->img_create(640,400,0xFF53687C,out))return -1;auto &im=imgs[*out];for(unsigned y=0;y<400;++y)for(unsigned x=0;x<640;++x)im.pixels[y*640+x]=0xFF000000|((40+x*160/640)<<16)|((60+y*100/400)<<8)|150;return 0;};
    a.window_create_ex=[](int32_t,int32_t,uint32_t,uint32_t,int32_t,const char *,const sacx_window_style *style,uint32_t *out)->int{*out=1;root_node=add(0,0,0,screen_w,screen_h);nodes[root_node].color=(style->body_fill.r<<16)|(style->body_fill.g<<8)|style->body_fill.b;return 0;};
    a.window_root=[](uint32_t,uint32_t *out)->int{*out=root_node;return 0;};
    a.window_visible=[](uint32_t)->int{return 1;};a.window_focused=[](uint32_t)->int{return 1;};
    a.gfx_obj_add_rect=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,sacx_color color,uint32_t visible,uint32_t *out)->int{*out=add(0,x,y,w,h);nodes[*out].z=z;nodes[*out].color=(color.r<<16)|(color.g<<8)|color.b;nodes[*out].visible=visible;return 0;};
    a.gfx_obj_add_text=[](const char *text,int32_t x,int32_t y,int32_t z,sacx_color color,uint8_t,uint32_t scale,int32_t,int32_t ls,uint32_t align,uint32_t visible,uint32_t *out)->int{*out=add(1,x,y,1,1);nodes[*out].text_ref=text;nodes[*out].scale=scale;nodes[*out].align=align;nodes[*out].line_spacing=ls;nodes[*out].z=z;nodes[*out].color=(color.r<<16)|(color.g<<8)|color.b;nodes[*out].visible=visible;return 0;};
    a.gfx_obj_add_image_from_img=[](uint32_t image,int32_t x,int32_t y,uint32_t *out)->int{*out=add(2,x,y,imgs[image].w,imgs[image].h);nodes[*out].image=image;return 0;};
    a.gfx_obj_set_parent=[](uint32_t i,uint32_t parent)->int{nodes[i].parent=parent;return 0;};
    a.gfx_obj_set_rect=[](uint32_t i,int32_t x,int32_t y,uint32_t w,uint32_t h)->int{++scene_setter_calls;nodes[i].x=x;nodes[i].y=y;nodes[i].w=w;nodes[i].h=h;return 0;};
    a.gfx_obj_get_rect=[](uint32_t i,int32_t *x,int32_t *y,uint32_t *w,uint32_t *h)->int{*x=nodes[i].x;*y=nodes[i].y;*w=nodes[i].w;*h=nodes[i].h;return 0;};
    a.gfx_obj_set_visible=[](uint32_t i,uint32_t v)->int{++scene_setter_calls;nodes[i].visible=v;return 0;};a.gfx_obj_visible=[](uint32_t i)->int{return nodes[i].visible;};
    a.gfx_obj_destroy=[](uint32_t i)->int{nodes[i].visible=false;return 0;};
    a.gfx_obj_set_alpha=[](uint32_t i,uint8_t alpha)->int{nodes[i].alpha=alpha;return 0;};
    a.gfx_obj_set_outline_rgb=[](uint32_t i,uint8_t r,uint8_t g,uint8_t b)->int{nodes[i].outline=(r<<16)|(g<<8)|b;return 0;};
    a.gfx_obj_set_outline_width=[](uint32_t i,uint32_t width)->int{nodes[i].outline_width=width;return 0;};
    a.gfx_obj_set_z=[](uint32_t i,int32_t z)->int{nodes[i].z=z;return 0;};
    a.gfx_text_set=[](uint32_t i,const char *s)->int{++text_set_calls;if(nodes[i].kind==1)nodes[i].text_ref=s;else nodes[i].text=s;return 0;};
    a.gfx_text_set_scale=[](uint32_t i,uint32_t scale)->int{nodes[i].scale=scale;return 0;};
    a.gfx_text_set_align=[](uint32_t i,uint32_t align)->int{nodes[i].align=align;return 0;};
    a.gfx_text_set_pos=[](uint32_t i,int32_t x,int32_t y)->int{nodes[i].x=x;nodes[i].y=y;return 0;};
    a.gfx_image_set_pos=a.gfx_text_set_pos;
    a.gfx_image_set_size=[](uint32_t i,uint32_t w,uint32_t h)->int{nodes[i].w=w;nodes[i].h=h;return 0;};
    a.button_add_rect=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const sacx_button_style *style,sacx_button_on_click_fn,void *,uint32_t *out)->int{assert(++button_count<=192);*out=add(0,x,y,w,h);nodes[*out].z=z;nodes[*out].color=(style->fill.r<<16)|(style->fill.g<<8)|style->fill.b;return 0;};
    a.button_root=[](uint32_t i,uint32_t *out)->int{*out=i;return 0;};
    a.button_set_style=[](uint32_t i,const sacx_button_style *style)->int{nodes[i].color=(style->fill.r<<16)|(style->fill.g<<8)|style->fill.b;nodes[i].outline=(style->outline.r<<16)|(style->outline.g<<8)|style->outline.b;nodes[i].outline_width=style->outline_width;return 0;};
    a.textbox_add_rect=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const sacx_textbox_style *style,sacx_textbox_on_submit_fn,void *,uint32_t *out)->int{assert(++textbox_count<=32);*out=add(0,x,y,w,h);nodes[*out].scale=style->text_scale;nodes[*out].z=z;nodes[*out].color=(style->fill.r<<16)|(style->fill.g<<8)|style->fill.b;return 0;};
    a.textbox_root=a.button_root;a.textbox_set_bounds=a.gfx_obj_set_rect;a.textbox_set_text=a.gfx_text_set;
    a.textbox_text_copy=[](uint32_t i,char *s,uint32_t cap)->int{if(!cap)return -1;editor_copy_text(s,cap,nodes[i].text.c_str());return (int)std::strlen(s);};
    a.ui_dropdown_set_selected=[](uint32_t,uint32_t)->int{return 0;};
    a.textbox_set_focus=[](uint32_t i,uint32_t on)->int{focused=on?i:0;return 0;};a.textbox_clear_focus=[](){focused=0;};a.textbox_focused=[](uint32_t i)->int{return i==focused;};
    a.ui_dropdown_create=[](uint32_t parent,int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const char *const *items,uint32_t,uint32_t selected,sacx_ui_on_change_fn,void *,uint32_t *out,uint32_t *obj)->int{*out=*obj=add(3,x,y,w,h);nodes[*obj].text=std::string(items[selected])+" v";nodes[*obj].color=0x333840;nodes[*obj].parent=parent;nodes[*obj].z=z;return 0;};
    a.text_line_height=[](uint32_t scale,int32_t spacing)->uint32_t{return scaled(font_height,scale)+spacing;};
    a.text_measure_line_px=[](const char *s,uint32_t scale,int32_t)->uint32_t{return measure(s,scale);};
    a.dir_open=[](const char *,uint32_t *out)->int{*out=1;return 0;};
#ifdef DIHCASSO_NATIVE_GFX
    dihcasso_test_gfx_busy_desktop();native_original=a;
    // Account for the native widgets' unregistered child objects as well as
    // the task-visible roots. Allocation uses the actual kernel scene pool.
    a.window_create_ex=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const char *t,const sacx_window_style *s,uint32_t *o)->int{if(dihcasso_test_gfx_reserve(7))return -1;return native_original.window_create_ex(x,y,w,h,z,t,s,o);};
    a.gfx_obj_add_rect=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,sacx_color c,uint32_t v,uint32_t *o)->int{if(dihcasso_test_gfx_reserve(1))return -1;return native_original.gfx_obj_add_rect(x,y,w,h,z,c,v,o);};
    a.gfx_obj_add_text=[](const char *t,int32_t x,int32_t y,int32_t z,sacx_color c,uint8_t alpha,uint32_t scale,int32_t cs,int32_t ls,uint32_t align,uint32_t v,uint32_t *o)->int{if(dihcasso_test_gfx_reserve(1))return -1;return native_original.gfx_obj_add_text(t,x,y,z,c,alpha,scale,cs,ls,align,v,o);};
    a.gfx_obj_add_image_from_img=[](uint32_t im,int32_t x,int32_t y,uint32_t *o)->int{if(dihcasso_test_gfx_reserve(1))return -1;return native_original.gfx_obj_add_image_from_img(im,x,y,o);};
    a.button_add_rect=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const sacx_button_style *s,sacx_button_on_click_fn fn,void *u,uint32_t *o)->int{if(dihcasso_test_gfx_reserve(1))return -1;return native_original.button_add_rect(x,y,w,h,z,s,fn,u,o);};
    a.textbox_add_rect=[](int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const sacx_textbox_style *s,sacx_textbox_on_submit_fn fn,void *u,uint32_t *o)->int{if(dihcasso_test_gfx_reserve(3))return -1;return native_original.textbox_add_rect(x,y,w,h,z,s,fn,u,o);};
    a.ui_dropdown_create=[](uint32_t parent,int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const char *const *items,uint32_t n,uint32_t selected,sacx_ui_on_change_fn fn,void *u,uint32_t *o,uint32_t *root)->int{if(dihcasso_test_gfx_reserve(3+2*n))return -1;return native_original.ui_dropdown_create(parent,x,y,w,h,z,items,n,selected,fn,u,o,root);};
#endif
#ifdef DIHCASSO_EXPECT_GFX_EXHAUSTION
    assert(sacx_main(&a)==-1);assert(std::string(g_ui_failure).find("modal")!=std::string::npos);
    std::puts("PASS: old shared scene limit reproduces modal initialization failure on a busy desktop");return 0;
#else
    assert(sacx_main(&a)==0);
#endif
    layout();assert(!g_doc.canvas_w);snapshot("home");
    assert(workspace_open("0:/Pictures/photo2.png","/Pictures/photo2.png",false)==0);document_render_now();layout();redraw_view_image();assert(!g_doc.edit_mode);
    for(unsigned i=0;i<EDITOR_TOOL_COUNT;++i)assert(!effective(g_tools[i].root));snapshot("viewer");
    for(unsigned i=0;i<5;++i)editor_update(&a);
    unsigned idle_touches=view_touches,idle_titles=title_updates;uint64_t idle_samples=g_view_resampled_pixels;
    for(unsigned i=0;i<30;++i)editor_update(&a);
    assert(view_touches==idle_touches&&title_updates==idle_titles&&g_view_resampled_pixels==idle_samples);
    assert(node_text(g_top[0].label)=="Open"&&node_text(g_top[2].label)=="Export"&&nodes[g_top[0].label].text_ref!=nodes[g_play_buttons[1].label].text_ref);check_label_lifetimes();
    g_zoom_pct=300;g_fit_mode=0;sync_image_layout();g_image_x=g_image_y=-100;redraw_view_image();
    for(auto delta:std::vector<std::pair<int,int>>{{7,5},{-9,4},{6,-7},{-5,-8}})
    {
        uint64_t before=g_view_resampled_pixels;g_image_x+=delta.first;g_image_y+=delta.second;clamp_pan();redraw_view_image();
        assert(g_view_resampled_pixels-before<(uint64_t)g_view_w*g_view_h/8);
        auto cached=imgs[g_view_image].pixels;g_view_base_valid=false;redraw_view_image();assert(cached==imgs[g_view_image].pixels);
    }
    auto reference=imgs[g_view_image].pixels;fail_image_create_countdown=2;g_view_alloc_w=0;redraw_view_image();assert(!g_view_base_image&&reference==imgs[g_view_image].pixels);
    g_view_alloc_w=0;redraw_view_image();assert(g_view_base_image&&reference==imgs[g_view_image].pixels);
    std::puts("PASS: borrowed label storage stays independent; idle updates do no repaint; cached pans match full redraw below 1/8 resampling; cache allocation failure preserves output");
    g_fit_mode=1;sync_image_layout();
    uint32_t vx=(uint32_t)(g_image_x+(int32_t)g_scaled_w/2),vy=(uint32_t)g_image_y;
    uint32_t displayed=g_view_pixels[vy*g_view_stride+vx];
    document_request_render();document_render_step(1);assert(g_doc.preview_incomplete);redraw_view_image();assert(g_view_pixels[vy*g_view_stride+vx]==displayed);document_render_now();assert(!g_doc.preview_incomplete);
    process_action(ACTION_MODE);layout();assert(g_doc.edit_mode);assert(effective(g_tools[0].root));snapshot("editor");
    process_action(521);layout();assert(effective(g_picker_object));snapshot("colour");
    process_action(522);layout();snapshot("properties");
    process_action(ACTION_MODE);assert(!g_doc.edit_mode);g_doc.dirty=1;
    assert(workspace_open("0:/Pictures/photo3.png","/Pictures/photo3.png",true)==0);assert(g_tab_count==2);assert(g_tabs[0].document->dirty);assert(!g_doc.edit_mode);
    tab_activate(0);assert(g_doc.dirty);process_action(ACTION_MODE);screen_w=800;screen_h=600;nodes[root_node].w=800;nodes[root_node].h=600;g_layout_w=0;layout();redraw_view_image();snapshot("editor800");
    assert(g_view_w>=450&&g_view_h>=320);process_action(ACTION_EXPORT);assert(g_modal_mode==MODAL_EXPORT_SETTINGS);layout();snapshot("export800");
    process_modal_action(ACTION_MODAL_CANCEL);assert(g_modal_mode==MODAL_NONE);
    process_action(ACTION_MENU_BASE+5);process_action(ACTION_MENU_ITEM_BASE+4);assert(g_modal_mode==MODAL_EFFECT);process_modal_action(ACTION_MODAL_CANCEL);assert(g_modal_mode==MODAL_NONE);
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_TEXT);begin_tool_drag(20,20);assert(g_modal_mode==MODAL_TEXT);process_modal_action(ACTION_MODAL_CANCEL);assert(g_modal_mode==MODAL_NONE);
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_LASSO);begin_tool_drag(20,20);update_tool_drag(80,20);update_tool_drag(80,80);finish_tool_drag(20,80);
    assert(g_doc.selection&&g_lasso_count==0);uint32_t *selection=0,selection_stride=0;assert(!a.img_pixels(g_doc.selection,&selection,&selection_stride));assert(selection[40*selection_stride+40]==255&&selection[4*selection_stride+4]==0);document_select_none();
    document_render_now();redraw_view_image();
    auto pixel_at=[](int x,int y){int sx=g_image_x+(int)((int64_t)x*g_scaled_w/g_doc.canvas_w),sy=g_image_y+(int)((int64_t)y*g_scaled_h/g_doc.canvas_h);return g_view_pixels[(uint64_t)sy*g_view_stride+sx];};
    unsigned before_selection_history=g_doc.history_pos;
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_RECT_SELECT);begin_tool_drag(20,30);update_tool_drag(100,90);
    uint64_t guide_samples=g_view_resampled_pixels;
    for(unsigned i=0;i<30;++i)update_tool_drag(100+i,90+i);
    assert(g_view_resampled_pixels==guide_samples);update_tool_drag(100,90);
    std::puts("PASS: 30 live selection guide moves require no photo resampling");
    assert(!g_doc.selection&&g_doc.history_pos==before_selection_history&&pixel_at(20,30)==0xFF32D6FF);layout();snapshot("selection_rect800");finish_tool_drag(100,90);assert(g_doc.selection);document_select_none();
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_ELLIPSE_SELECT);begin_tool_drag(20,30);update_tool_drag(100,90);
    assert(!g_doc.selection&&pixel_at(60,30)==0xFF32D6FF&&pixel_at(60,60)!=0xFF32D6FF);layout();snapshot("selection_ellipse800");cancel_tool_drag();document_render_now();redraw_view_image();
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_POLYGON);begin_tool_drag(20,20);begin_tool_drag(80,20);
    test_mouse.x=g_view_screen_x+g_image_x+(int)((uint64_t)80*g_scaled_w/g_doc.canvas_w);test_mouse.y=g_view_screen_y+g_image_y+(int)((uint64_t)80*g_scaled_h/g_doc.canvas_h);handle_mouse();
    assert(!g_doc.selection&&g_lasso_count==2&&g_polygon_hover_y>20);assert(pixel_at(g_polygon_hover_x,g_polygon_hover_y)==0xFFA7EDFF);layout();snapshot("selection_polygon800");
    begin_tool_drag(g_polygon_hover_x,g_polygon_hover_y);process_action(534);assert(!g_lasso_count&&g_doc.selection);document_select_none();
    g_doc.selected_layer=0;process_action(ACTION_TOOL_BASE+EDITOR_TOOL_BRUSH);g_doc.brush_size=1;g_doc.brush_smoothing=80;g_doc.foreground=0xFFFF0000;
    begin_tool_drag(10,10);update_tool_drag(110,10);assert(g_last_doc_x>10&&g_last_doc_x<110);finish_tool_drag(110,10);assert(g_doc.layers[0].pixels[10*g_doc.layers[0].stride+110]==0xFFFF0000);
    uint32_t original=g_doc.layers[0].pixels[10*g_doc.layers[0].stride+200],history=g_doc.history_pos;
    begin_tool_drag(200,10);test_pressed=SACX_KEY_ESCAPE;handle_shortcuts();test_pressed=0;
    assert(!g_dragging&&!g_doc.pending_patches&&g_doc.history_pos==history&&g_doc.layers[0].pixels[10*g_doc.layers[0].stride+200]==original);
    a.app_checkpoint=[]()->int{++io_checkpoints;field_submit(g_fields[3],"MUTATED",(void *)3);return 0;};
    document_request_render_rect(0,0,32,32);tab_activate(1);ui_seconds=62;g_recovery_observed_valid=true;g_recovery_observed_mouse=test_mouse;g_recovery_last_input_ms=1000;
    for(unsigned i=0;!memory_files.count(g_tabs[0].recovery);++i){assert(i<1000);workspace_recovery_step();}
    assert(io_checkpoints>0&&std::string(g_tabs[0].document->layers[0].name)=="Image");
    assert(memory_files.count(g_tabs[0].recovery));assert(g_active_tab==1&&g_active_document==g_tabs[1].document);assert(g_tabs[0].document->dirty&&!g_tabs[0].document->project_raw[0]);
    g_doc.foreground=0xFFFF0000;g_doc.brush_size=1;document_paint(2,2,2,2,0,0,0,0);document_commit();workspace_recovery_step();assert(!memory_files.count(g_tabs[1].recovery));document_render_now();ui_seconds=67;workspace_recovery_step();
    assert(memory_files.count(g_tabs[1].recovery));assert(std::string(g_tabs[0].recovery)!=g_tabs[1].recovery);
    assert(g_doc.dirty&&!g_doc.project_raw[0]);execute_project_save("0:/Pictures/test.dihc","/Pictures/test.dihc");assert(!g_doc.dirty&&!memory_files.count(g_tabs[1].recovery));
    tab_activate(0);process_action(ACTION_CLOSE_TAB);assert(g_modal_mode==MODAL_CLOSE);process_modal_action(ACTION_MODAL_CANCEL);assert(g_doc.dirty&&g_tab_count==2);
    assert(natural_compare("photo2.png","photo10.png")<0);assert(natural_compare("IMG001.png","img2.png")<0);
    for(unsigned i=0;i<7;++i){int n=document_add_layer(EDITOR_LAYER_RECT);assert(n>=0);editor_copy_text(g_doc.layers[n].name,sizeof(g_doc.layers[n].name),"A deliberately long layer name to test label fitting");}
    int text_index=document_add_layer(EDITOR_LAYER_TEXT);assert(text_index>=0);document_commit();document_render_now();
    for(auto dimensions:std::vector<std::pair<unsigned,unsigned>>{{800,600},{1120,720},{1920,1080}})
    {
        screen_w=dimensions.first;screen_h=dimensions.second;nodes[root_node].w=screen_w;nodes[root_node].h=screen_h;
        for(unsigned page=0;page<4;++page)
        {
            g_doc.edit_mode=1;g_show_panel=true;g_panel_page=page;g_panel_scroll[page]=0;refresh_properties();layout();redraw_view_image();
            std::string name="layout_"+std::to_string(screen_w)+"_panel"+std::to_string(page);snapshot(name.c_str());
            if(g_panel_max_scroll[page]>0)
            {
                g_panel_scroll[page]=g_panel_max_scroll[page];g_layout_w=0;layout();snapshot((name+"_scrolled").c_str());
                if(page==1)assert(g_field_visible[12]);
            }
        }
        for(unsigned menu=0;menu<8;++menu){workspace_menu(menu);check_layout();workspace_menu(menu);}
        g_doc.selected_layer=text_index;refresh_properties();text_open();layout();snapshot(("text_"+std::to_string(screen_w)).c_str());
        const auto &modal=nodes[g_modal_panel];assert(modal.y>=38&&modal.y+(int)modal.h<=(int)screen_h);process_modal_action(ACTION_MODAL_CANCEL);
        process_action(ACTION_EXPORT);layout();snapshot(("export_"+std::to_string(screen_w)).c_str());process_modal_action(ACTION_MODAL_CANCEL);
        process_action(ACTION_NEW);layout();snapshot(("canvas_"+std::to_string(screen_w)).c_str());process_modal_action(ACTION_MODAL_CANCEL);
        process_action(ACTION_HELP);layout();snapshot(("help_"+std::to_string(screen_w)).c_str());process_modal_action(ACTION_MODAL_PRIMARY);
        g_doc.edit_mode=0;g_show_info=true;g_show_film=true;workspace_refresh();layout();redraw_view_image();snapshot(("viewer_"+std::to_string(screen_w)).c_str());
        g_doc.edit_mode=1;g_show_info=g_show_film=false;workspace_refresh();layout();
    }
    uint32_t icon[400];for(unsigned tool=0;tool<EDITOR_TOOL_COUNT;++tool)
    {
        render_tool_icon(tool,icon,20);unsigned partial=0,ink=0;
        for(unsigned y=0;y<20;++y)for(unsigned x=0;x<20;++x){unsigned alpha=icon[y*20+x]>>24;ink+=alpha>0;partial+=alpha>0&&alpha<255;if(x==0||y==0||x==19||y==19)assert(!alpha);}
        assert(ink>20&&partial>10);
    }
    screen_w=800;screen_h=600;nodes[root_node].w=800;nodes[root_node].h=600;workspace_new(64,64);
    for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)g_doc.layers[0].pixels[y*g_doc.layers[0].stride+x]=0xFF404040;document_commit();document_render_now();
    document_select_shape(8,8,48,48,1,0);process_action(ACTION_TOOL_BASE+EDITOR_TOOL_PEN);begin_tool_drag(0,24);update_tool_drag(63,24);finish_tool_drag(63,24);layout();
    assert(g_panel_page==2&&g_field_visible[13]&&g_field_visible[16]&&effective(g_deselect_button.root));
    assert(node_text(g_field_labels[13])=="Stroke width (px)"&&node_text(g_field_labels[16])=="Softness %");
    field_submit(g_fields[13],"12",(void*)13);field_submit(g_fields[16],"65",(void*)16);assert(g_doc.layers[g_doc.selected_layer].stroke==12&&g_doc.layers[g_doc.selected_layer].softness==65);document_render_now();layout();redraw_view_image();snapshot("pen_properties800");
    unsigned clip=g_doc.layers[g_doc.selected_layer].clip;process_action(ACTION_DESELECT);layout();assert(!g_doc.selection&&!effective(g_deselect_button.root)&&g_doc.layers[g_doc.selected_layer].clip==clip);
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_PIXELATE);begin_tool_drag(0,0);finish_tool_drag(63,63);layout();assert(g_field_visible[8]&&node_text(g_field_labels[8])=="Pixel size (px)"&&!g_field_visible[13]);field_submit(g_fields[8],"17",(void*)8);assert(g_doc.layers[g_doc.selected_layer].effect_strength==17);layout();snapshot("pixelate_properties800");
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_BLUR);begin_tool_drag(0,0);finish_tool_drag(63,63);layout();assert(node_text(g_field_labels[8])=="Blur radius (px)");
    document_select_shape(8,8,48,48,1,0);effect_open(1);layout();assert(g_modal_mode==MODAL_EFFECT&&effective(g_textbox_root)&&nodes[g_textbox_root].z>nodes[g_modal_panel].z);snapshot("filter_input800");process_modal_action(ACTION_MODAL_CANCEL);
    effect_open(5);layout();process_modal_action(ACTION_MODAL_SECONDARY);layout();
    assert(node_text(g_field_labels[5])=="Curve at 0"&&node_text(g_field_labels[10])=="Curve at 255");snapshot("curve_properties800");
    assert(g_panel_max_scroll[2]>0);sacx_mouse_state bar={};bar.x=nodes[root_node].x+screen_w-11;bar.y=nodes[root_node].y+g_panel_bottom-2;bar.buttons=1;g_previous_buttons=0;
    assert(workspace_mouse(bar)&&g_panel_scroll[2]>0);bar.buttons=0;assert(workspace_mouse(bar)&&!g_panel_bar_drag);g_panel_scroll[2]=0;g_layout_w=0;layout();
    process_action(ACTION_DESELECT);effect_open(1);g_api->textbox_set_text(g_textbox,"100");process_modal_action(ACTION_MODAL_SECONDARY);document_render_now();
    unsigned filter_count=g_doc.layer_count;int filter_index=g_doc.selected_layer;document_select_shape(8,8,48,48,1,0);effect_open(1);assert(!g_effect_scope.split&&g_doc.layer_count==filter_count);
    g_api->textbox_set_text(g_textbox,"200");process_modal_action(ACTION_MODAL_PRIMARY);assert(g_doc.layers[g_doc.selected_layer].parameters[0]==200);process_modal_action(ACTION_MODAL_CANCEL);document_render_now();
    assert(g_doc.layer_count==filter_count&&g_doc.selected_layer==filter_index&&g_doc.layers[filter_index].parameters[0]==100&&!g_doc.layers[filter_index].clip);
    process_action(ACTION_DESELECT);process_action(ACTION_RESIZE);layout();assert(effective(g_textbox_root)&&nodes[g_textbox_root].z>nodes[g_modal_panel].z);snapshot("resize_input800");process_modal_action(ACTION_MODAL_CANCEL);
    assert(cursor_for_resize_handle(RESIZE_HANDLE_TOP_LEFT)==SACX_MOUSE_CURSOR_SIZE2&&cursor_for_resize_handle(RESIZE_HANDLE_BOTTOM_RIGHT)==SACX_MOUSE_CURSOR_SIZE2);
    assert(cursor_for_resize_handle(RESIZE_HANDLE_TOP_RIGHT)==SACX_MOUSE_CURSOR_SIZE1&&cursor_for_resize_handle(RESIZE_HANDLE_BOTTOM_LEFT)==SACX_MOUSE_CURSOR_SIZE1);
    process_action(ACTION_DESELECT);workspace_new(64,64);document_select_shape(8,8,48,48,1,0);
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_RECT);begin_tool_drag(0,0);finish_tool_drag(63,63);process_action(593);process_action(ACTION_DESELECT);document_render_now();
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);layout();redraw_view_image();update_selection_overlay();
    editor_layer &cut=g_doc.layers[g_doc.selected_layer];int32_t vx0=0,vy0=0,vx1=0,vy1=0;assert(document_visible_bounds(&cut,&vx0,&vy0,&vx1,&vy1));
    assert(vx0>=8&&vy0>=8&&vx1<=48&&vy1<=48&&nodes[g_selection].x==document_to_canvas_x(vx0)&&nodes[g_selection].w==(unsigned)(document_to_canvas_x(vx1+1)-document_to_canvas_x(vx0)));
    unsigned cut_count=g_doc.layer_count;assert(selected_resize_handle_at(vx1,vy1)==RESIZE_HANDLE_BOTTOM_RIGHT);begin_tool_drag(vx1,vy1);finish_tool_drag(vx1+6,vy1+6);document_render_now();layout();redraw_view_image();assert(g_doc.layer_count==cut_count&&cut.type==EDITOR_LAYER_RECT);
    int32_t nx0=0,ny0=0,nx1=0,ny1=0;assert(document_visible_bounds(&cut,&nx0,&ny0,&nx1,&ny1)&&std::abs(nx0-vx0)<=1&&std::abs(ny0-vy0)<=1&&std::abs(nx1-vx1-6)<=2&&std::abs(ny1-vy1-6)<=2);snapshot("cut_object_bounds800");
    document_select_shape(8,8,48,48,1,0);process_action(ACTION_TOOL_BASE+EDITOR_TOOL_PEN);begin_tool_drag(0,30);finish_tool_drag(63,30);process_action(ACTION_DESELECT);document_render_now();process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);layout();redraw_view_image();update_selection_overlay();
    editor_layer &cut_pen=g_doc.layers[g_doc.selected_layer];assert(document_visible_bounds(&cut_pen,&vx0,&vy0,&vx1,&vy1)&&vx0>=8&&vx1<=48&&nodes[g_selection].x==document_to_canvas_x(vx0));
    assert(document_hit_test((vx0+vx1)/2,(vy0+vy1)/2)==g_doc.selected_layer);snapshot("cut_stroke_bounds800");
    effect_open(7);g_api->textbox_set_text(g_textbox,"10000");process_modal_action(ACTION_MODAL_SECONDARY);assert(g_doc.layers[g_doc.selected_layer].parameters[0]==10000);field_submit(g_fields[5],"-2147483648",(void*)5);assert(g_doc.layers[g_doc.selected_layer].parameters[0]==(-2147483647-1));
    effect_open(7);char extreme_text[32]={};g_api->textbox_text_copy(g_textbox,extreme_text,sizeof(extreme_text));assert(!std::strcmp(extreme_text,"-2147483648"));process_modal_action(ACTION_MODAL_CANCEL);
    for(unsigned type:{EDITOR_LAYER_BLUR,EDITOR_LAYER_PIXELATE,EDITOR_LAYER_ADJUSTMENT})
    {
        workspace_new(64,64);for(unsigned i=0;i<4096;++i)g_doc.layers[0].pixels[i]=0xFF204060;document_commit();
        if(type==EDITOR_LAYER_ADJUSTMENT){document_select_shape(8,8,32,32,0,0);effect_open(1);g_api->textbox_set_text(g_textbox,"100");process_modal_action(ACTION_MODAL_SECONDARY);process_action(ACTION_DESELECT);}
        else {process_action(ACTION_TOOL_BASE+(type==EDITOR_LAYER_BLUR?EDITOR_TOOL_BLUR:EDITOR_TOOL_PIXELATE));begin_tool_drag(8,8);finish_tool_drag(32,32);}
        int filter_index=g_doc.selected_layer;document_render_now();process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);g_doc.selected_layer=0;refresh_properties();
        int32_t oldx=g_doc.layers[filter_index].x0,oldy=g_doc.layers[filter_index].y0;begin_tool_drag(20,20);assert(g_doc.selected_layer==filter_index&&g_dragging&&!g_resizing);
        int32_t outline_x=nodes[g_selection].x,outline_y=nodes[g_selection].y;update_tool_drag(23,22);assert(effective(g_selection)&&nodes[g_selection].x==outline_x+document_to_canvas_x(3)-document_to_canvas_x(0)&&nodes[g_selection].y==outline_y+document_to_canvas_y(2)-document_to_canvas_y(0));
        finish_tool_drag(26,24);document_render_now();
        assert(g_doc.layers[filter_index].x0==oldx+6&&g_doc.layers[filter_index].y0==oldy+4&&g_doc.layers[0].x0==0&&g_doc.layers[0].y0==0);
        int32_t fx0=0,fy0=0,fx1=0,fy1=0;assert(document_visible_bounds(&g_doc.layers[filter_index],&fx0,&fy0,&fx1,&fy1));assert(selected_resize_handle_at(fx1,fy1)==RESIZE_HANDLE_BOTTOM_RIGHT);
        begin_tool_drag(fx1,fy1);assert(g_resizing);finish_tool_drag(fx1+5,fy1+5);document_render_now();layout();redraw_view_image();update_selection_overlay();assert(effective(g_selection)&&g_doc.layer_count==2);
        if(type==EDITOR_LAYER_ADJUSTMENT)snapshot("movable_filter800");
        g_doc.layers[filter_index].locked=1;g_doc.selected_layer=0;begin_tool_drag(26,24);assert(g_doc.selected_layer==0);cancel_tool_drag();g_panel_page=0;g_layer_row_base=0;process_action(ACTION_LAYER_ROW_BASE+filter_index);assert(g_doc.selected_layer==filter_index);update_selection_overlay();assert(!effective(g_selection_handles[0]));g_doc.layers[filter_index].visible=0;document_request_render();document_render_now();assert(document_hit_test(26,24)==0);
    }
    workspace_new(64,64);process_action(ACTION_TOOL_BASE+EDITOR_TOOL_GRADIENT);unsigned gradient_layers=g_doc.layer_count;auto gradient_source=imgs[g_doc.layers[0].image].pixels;
    g_doc.foreground=0xFFFF0000;g_doc.background=0xFF0000FF;test_held[SACX_KEY_LSHIFT]=true;begin_tool_drag(16,16);update_tool_drag(32,16);finish_tool_drag(32,16);test_held[SACX_KEY_LSHIFT]=false;
    assert(g_doc.layer_count==gradient_layers+1&&g_doc.selected_layer==(int)gradient_layers&&imgs[g_doc.layers[0].image].pixels==gradient_source&&!std::strcmp(g_doc.layers[g_doc.selected_layer].name,"Radial gradient"));
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);document_render_now();layout();redraw_view_image();snapshot("gradient_layer800");
    document_new(64,64,0xFF406080);g_doc.edit_mode=1;document_render_now();reset_document_view();g_tool=EDITOR_TOOL_RECT_SELECT;g_fit_mode=0;g_zoom_pct=50;layout();sync_image_layout();
    auto ant_at=[&](int x,int y){uint32_t p=pixel_at(x,y);return p==0xFF101820||p==0xFFE7F5FF;};
    document_select_shape(4,4,59,59,0,0);redraw_view_image();uint64_t selection_samples=g_view_resampled_pixels;
    document_select_shape(20,20,43,43,0,2);redraw_view_image();
    assert(ant_at(18,30)&&ant_at(44,30)&&ant_at(30,18)&&ant_at(30,44));
    assert(!ant_at(32,32)&&!ant_at(10,32));
    document_select_shape(28,28,35,35,0,1);redraw_view_image();assert(ant_at(28,32)&&ant_at(34,32)&&!ant_at(32,32));
    assert(g_view_resampled_pixels==selection_samples);snapshot("selection_hole_island50");
    g_zoom_pct=400;sync_image_layout();int32_t edge_x=document_to_canvas_x(4),edge_y=document_to_canvas_y(10);
    assert(ant_at(4,10));uint32_t inside_edge=g_view_pixels[(uint64_t)edge_y*g_view_stride+edge_x+1];assert(inside_edge!=0xFF101820&&inside_edge!=0xFFE7F5FF);snapshot("selection_hole_island400");
    document_select_shape(20,4,59,30,0,2);redraw_view_image();uint32_t notch_edge=g_view_pixels[(uint64_t)document_to_canvas_y(10)*g_view_stride+document_to_canvas_x(20)-1];assert(notch_edge==0xFF101820||notch_edge==0xFFE7F5FF);snapshot("selection_concave400");process_action(ACTION_DESELECT);assert(!ant_at(4,10));
    std::puts("PASS: inner and outer selection contours, islands, concavities, 50%/400% zoom, thin screen-space edges and photo-cache reuse");
    document_new(512,384,0xFF406080);g_doc.edit_mode=1;int fast_rect=document_add_layer(EDITOR_LAYER_RECT);g_doc.layers[fast_rect].x0=g_doc.layers[fast_rect].y0=40;g_doc.layers[fast_rect].x1=g_doc.layers[fast_rect].y1=70;g_doc.layers[fast_rect].filled=1;g_doc.layers[fast_rect].fill_color=0xA0FF8020;document_commit();document_render_now();reset_document_view();g_fit_mode=0;g_zoom_pct=100;layout();sync_image_layout();process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);begin_tool_drag(55,55);
    uint64_t drag_samples=g_view_resampled_pixels,drag_pixels=g_doc.render_pixels,drag_copies=g_view_copied_pixels;
    for(int i=1;i<=8;++i){update_tool_drag(55+i,55+i);document_render_now();redraw_view_image();}
    uint64_t copied=g_view_copied_pixels-drag_copies;assert(copied*10<(uint64_t)g_view_w*g_view_h*8);
    std::printf("PASS: eight square moves copied %llu cached viewport pixels (viewport %ux%u)\n",(unsigned long long)copied,g_view_w,g_view_h);
    uint64_t sampled=g_view_resampled_pixels-drag_samples,visited=g_doc.render_pixels-drag_pixels;auto fast_view=imgs[g_view_image].pixels;auto fast_document=imgs[g_doc.preview].pixels;
    uint64_t stationary_samples=g_view_resampled_pixels;unsigned stationary_version=g_doc.preview_version;for(int i=0;i<20;++i)update_tool_drag(63,63);assert(g_view_resampled_pixels==stationary_samples&&g_doc.preview_version==stationary_version&&!g_doc.render_pending);
    document_request_render();document_render_now();g_view_base_valid=false;redraw_view_image();assert(imgs[g_doc.preview].pixels==fast_document&&imgs[g_view_image].pixels==fast_view);assert(sampled*10<(uint64_t)g_view_w*g_view_h*8&&visited*10<(uint64_t)512*384*2*8);
    uint64_t release_work=g_doc.render_pixels,release_samples=g_view_resampled_pixels;unsigned release_logs=app_log_calls;finish_tool_drag(63,63);assert(app_log_calls==release_logs);assert(g_doc.render_pixels==release_work&&g_view_resampled_pixels==release_samples&&!g_doc.render_pending);std::printf("PASS: 8 live square moves sampled %llu viewport pixels and visited %llu document pixels; full redraw agrees exactly; stationary drags do no work\n",(unsigned long long)sampled,(unsigned long long)visited);
    // Cat-sized, six-raster project: move continuously without draining the
    // renderer between input events. Every event must publish a complete shape.
    assert(!document_new(1200,1600,0xFF406080));g_doc.edit_mode=1;
    for(unsigned n=1;n<6;++n){int i=document_add_layer(EDITOR_LAYER_RECT);assert(i>=0);auto &l=g_doc.layers[i];l.type=EDITOR_LAYER_RASTER;assert(!a.img_create(1200,1600,0x70408020+n*0x00080408,&l.image));assert(!a.img_pixels(l.image,&l.pixels,&l.stride));l.raster_w=1200;l.raster_h=1600;l.x0=l.y0=0;l.x1=1199;l.y1=1599;}
    document_commit();document_render_now();reset_document_view();g_fit_mode=0;g_zoom_pct=50;layout();sync_image_layout();
    auto shape_background=imgs[g_doc.preview].pixels;
    for(unsigned tool:{EDITOR_TOOL_RECT,EDITOR_TOOL_ELLIPSE,EDITOR_TOOL_ARROW,EDITOR_TOOL_PEN,EDITOR_TOOL_HIGHLIGHTER})
    {
        process_action(ACTION_TOOL_BASE+tool);begin_tool_drag(100,120);assert(g_shape_preview);

        auto &shape=g_doc.layers[g_doc.selected_layer];shape.opacity=137;shape.filled=1;shape.fill_color=0x8077CC44;shape.stroke=7;
        uint64_t shape_work=g_doc.render_pixels,region_start=view_region_pixels;
        for(int i=1;i<=12;++i){unsigned v=g_doc.preview_version;update_tool_drag(100+i*(i<=6?40:18),120+i*20);assert(g_doc.preview_version!=v&&!g_doc.render_pending&&!g_doc.preview_incomplete&&g_view_preview_version==g_doc.preview_version);assert(published_view==imgs[g_view_image].pixels);}
        uint64_t release_work=g_doc.render_pixels;finish_tool_drag(316,360);assert(g_doc.render_pixels==release_work&&!g_doc.render_pending);
        auto live_shape=imgs[g_doc.preview].pixels,live_shape_view=imgs[g_view_image].pixels;
        assert(view_region_pixels>region_start&&g_doc.render_pixels-shape_work<(uint64_t)1200*1600*12);
        document_request_render();document_render_now();g_view_base_valid=false;redraw_view_image();assert(imgs[g_doc.preview].pixels==live_shape&&imgs[g_view_image].pixels==live_shape_view&&published_view==live_shape_view);
        assert(document_undo());document_render_now();assert(imgs[g_doc.preview].pixels==shape_background);
        assert(document_redo());document_render_now();assert(imgs[g_doc.preview].pixels==live_shape);
        assert(document_undo());document_render_now();g_view_base_valid=false;redraw_view_image();
    }
    std::puts("PASS: continuous rectangle/ellipse/arrow/pen/highlighter previews on six-layer 1200x1600 project, partial viewport publication, no release render, exact full-render parity and undo/redo");
    // Existing raster transforms cannot reuse the background above. Their
    // active composition must nevertheless complete during continuous input.
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);begin_tool_drag(500,600);assert(g_dragging&&!g_shape_preview);
    unsigned move_version=g_doc.preview_version;
    for(int i=1;i<=180;++i)update_tool_drag(500+i,600+i);
    assert(g_doc.preview_version>move_version+1);
    uint64_t move_release_work=g_doc.render_pixels;finish_tool_drag(680,780);assert(g_doc.render_pixels==move_release_work);
    document_render_now();auto moved_raster=imgs[g_doc.preview].pixels;document_request_render();document_render_now();assert(imgs[g_doc.preview].pixels==moved_raster);
    // Region effects keep their cheap guide until release. Blur then advances
    // in separate snapshot / horizontal / vertical / output slices.
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_BLUR);begin_tool_drag(100,120);uint64_t blur_work=g_doc.render_pixels;update_tool_drag(400,420);assert(!g_doc.render_pending&&g_doc.render_pixels==blur_work);
    finish_tool_drag(400,420);assert(g_doc.render_pending&&g_doc.render_pixels==blur_work);
    bool phases[4]={};unsigned blur_steps=0;while(g_doc.render_pending){document_render_step(1);if(g_doc.render_layer==g_doc.layer_count&&g_doc.effect_phase<4)phases[g_doc.effect_phase]=true;assert(++blur_steps<30000);}
    assert(phases[0]&&phases[1]&&phases[2]&&phases[3]);auto sliced_blur=imgs[g_doc.preview].pixels;document_request_render();document_render_now();assert(imgs[g_doc.preview].pixels==sliced_blur);
    std::puts("PASS: continuous raster transforms finish compositions while moving; release does no render drain; blur stays a guide until release and all four effect phases cooperate with exact output");
    // Optional local reproduction uses a read-only copy, never the USB project.
    std::ifstream cat_file("build/dihcasso-native-sample.dihc",std::ios::binary);
    if(cat_file)
    {
        memory_files["0:/cat-regression.dihc"]=std::vector<uint8_t>((std::istreambuf_iterator<char>(cat_file)),{});
        assert(!project_load("0:/cat-regression.dihc","cat-regression"));document_render_now();reset_document_view();layout();sync_image_layout();
        unsigned cat_layers=g_doc.layer_count;process_action(ACTION_TOOL_BASE+EDITOR_TOOL_RECT);begin_tool_drag(100,100);assert(g_shape_preview);
        for(int i=1;i<=16;++i){unsigned v=g_doc.preview_version;update_tool_drag(100+i*12,100+i*12);assert(g_doc.preview_version!=v&&!g_doc.render_pending);}
        uint64_t work=g_doc.render_pixels;finish_tool_drag(292,292);assert(g_doc.render_pixels==work&&g_doc.layer_count==cat_layers+1);auto cat_preview=imgs[g_doc.preview].pixels;
        document_request_render();document_render_now();assert(imgs[g_doc.preview].pixels==cat_preview);
        std::printf("PASS: supplied cat project %ux%u with %u layers publishes every square drag event, releases without a render drain and matches a full render\n",g_doc.canvas_w,g_doc.canvas_h,cat_layers);
        redraw_view_image();test_mouse={};g_previous_buttons=0;a.textbox_clear_focus();
        unsigned idle_touches=view_touches,idle_version=g_doc.preview_version,idle_writes=file_write_calls;
        uint64_t idle_work=g_doc.render_pixels;
        auto idle_scene=visible_scene_fingerprint();
        for(unsigned i=0;i<120;++i){assert(editor_update(&a)==0);assert(visible_scene_fingerprint()==idle_scene);}
        assert(view_touches==idle_touches&&g_doc.preview_version==idle_version&&g_doc.render_pixels==idle_work&&file_write_calls==idle_writes);
        std::puts("PASS: placed square stays idle for 120 updates without image publication, composition or disk writes");
        process_action(ACTION_TOOL_BASE+EDITOR_TOOL_SELECT);assert(editor_update(&a)==0);
        unsigned idle_setters=scene_setter_calls;auto selected_scene=visible_scene_fingerprint();
        for(unsigned i=0;i<120;++i){assert(editor_update(&a)==0);assert(visible_scene_fingerprint()==selected_scene);}
        assert(scene_setter_calls==idle_setters);
        // A dirty edit used to trigger a whole synchronous recovery save on
        // the first post-release update if the previous interval had elapsed.
        ui_seconds=200;g_tabs[g_active_tab].recovery_tick_ms=0;g_tabs[g_active_tab].recovered_version=~0u;
        for(unsigned i=0;i<g_tab_count;++i)if(i!=g_active_tab)g_tabs[i].recovery_tick_ms=ui_seconds*1000;
        g_doc.last_edit_ms=ui_seconds*1000;
        unsigned reads_before=file_read_calls,writes_before=file_write_calls;workspace_recovery_step();assert(file_write_calls==writes_before);
        ui_seconds+=5;workspace_recovery_step();
        auto &recovery=memory_files[g_tabs[g_active_tab].recovery];assert(!recovery.empty());
        unsigned recovery_writes=file_write_calls-writes_before;assert(file_read_calls==reads_before);
        assert(recovery_writes<=(recovery.size()+16383)/16384+2);
        std::printf("PASS: selected square issues zero overlay setters across 120 idle updates; recovery waits after release and writes %zu bytes in %u block calls\n",recovery.size(),recovery_writes);
        auto preserved_recovery=recovery;ui_seconds+=61;g_tabs[g_active_tab].recovery_tick_ms=0;g_tabs[g_active_tab].recovered_version=~0u;
        unsigned interrupt_writes=file_write_calls;interrupt_recovery_write=true;workspace_recovery_step();
        assert(g_recovery_interrupted&&file_write_calls-interrupt_writes==1&&memory_files[g_tabs[g_active_tab].recovery]==preserved_recovery);
        assert(!memory_files.count(std::string(g_tabs[g_active_tab].recovery)+".tmp")&&g_doc.dirty);
        std::puts("PASS: recovery backs off after resumed input, stops after the current write and preserves the previous valid snapshot");
        assert(!project_load(g_tabs[g_active_tab].recovery,"recovery-regression"));document_render_now();assert(imgs[g_doc.preview].pixels==cat_preview);
        assert(!load_path("0:/cat-regression.dihc","cat-regression"));
        assert(g_loading_progress&&g_progress_visible&&effective(g_progress_track));
        for(unsigned i=0;g_loading_progress;++i){assert(i<3000);assert(editor_update(&a)==0);}
        assert(!effective(g_progress_track)&&!effective(g_progress_fill));
    }
    document_new(64,64,0xFF406080);g_doc.edit_mode=1;document_render_now();reset_document_view();g_fit_mode=0;g_zoom_pct=100;g_panel_scroll[1]=0;layout();sync_image_layout();
    for(unsigned tool:{EDITOR_TOOL_BLUR,EDITOR_TOOL_PIXELATE,EDITOR_TOOL_REDACT})
    {
        process_action(ACTION_TOOL_BASE+tool);uint64_t samples=g_view_resampled_pixels,copies=g_view_copied_pixels;auto guide_background=imgs[g_view_image].pixels;
        begin_tool_drag(10,10);update_tool_drag(40,40);
        for(auto point:std::vector<std::pair<int,int>>{{45,45},{20,30},{55,25},{8,8},{40,40}}){update_tool_drag(point.first,point.second);assert(published_view==imgs[g_view_image].pixels);}
        assert(pixel_at(10,25)==0xFF32D6FF&&pixel_at(25,10)==0xFF32D6FF&&g_view_resampled_pixels==samples);
        assert(g_view_copied_pixels-copies<(uint64_t)g_view_w*g_view_h);snapshot(("region_guide"+std::to_string(tool)).c_str());cancel_tool_drag();
        assert(imgs[g_view_image].pixels==guide_background&&published_view==guide_background);
    }
    int32_t outside_x=0,outside_y=0;assert(screen_to_document_clamped(g_view_screen_x+g_image_x-20,g_view_screen_y+g_image_y+10,&outside_x,&outside_y)&&outside_x<0);assert(screen_to_document_clamped(g_view_screen_x+g_image_x+(int)g_scaled_w+20,g_view_screen_y+g_image_y+10,&outside_x,&outside_y)&&outside_x>=(int)g_doc.canvas_w);
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_RECT);begin_tool_drag(10,10);finish_tool_drag(84,84);assert(g_doc.layers[g_doc.selected_layer].x1==84&&g_doc.layers[g_doc.selected_layer].y1==84);document_render_now();
    process_action(521);g_panel_scroll[1]=0;g_layout_w=0;layout();assert(g_colour_target==1&&effective(g_colour_targets[0].root)&&effective(g_colour_targets[1].root)&&effective(g_colour_targets[2].root));
    int colour_layer=g_doc.selected_layer;process_action(632);field_submit(g_fields[15],"0055FF",(void*)15);assert(g_doc.layers[colour_layer].filled&&g_doc.layers[colour_layer].fill_color==0xFF0055FF);
    process_action(631);field_submit(g_fields[15],"FFAA00",(void*)15);assert(g_doc.layers[colour_layer].color==0xFFFFAA00&&g_doc.layers[colour_layer].fill_color==0xFF0055FF);
    process_action(630);field_submit(g_fields[15],"00CC55",(void*)15);assert(g_doc.foreground==0xFF00CC55&&g_doc.layers[colour_layer].color==0xFFFFAA00);
    process_action(631);process_action(ACTION_COLOR_RED);assert(g_doc.layers[colour_layer].color==g_swatches[0]);g_doc.layers[colour_layer].color=0x80123456;workspace_refresh();layout();
    sacx_mouse_state hue_drag={};hue_drag.x=nodes[root_node].x+g_picker_x+180;hue_drag.y=nodes[root_node].y+g_picker_y+64;hue_drag.buttons=1;g_previous_buttons=0;assert(workspace_mouse(hue_drag));layout();g_previous_buttons=1;uint32_t held_colour=g_doc.foreground;unsigned held_picker_touches=image_full_touches[g_picker_image];unsigned held_text_sets=text_set_calls;for(unsigned held=0;held<30;++held)assert(workspace_mouse(hue_drag));assert(g_doc.foreground==held_colour&&image_full_touches[g_picker_image]==held_picker_touches&&text_set_calls==held_text_sets&&g_layout_w!=0);hue_drag.buttons=0;g_previous_buttons=1;assert(workspace_mouse(hue_drag));g_previous_buttons=0;assert((g_doc.layers[colour_layer].color>>24)==128&&g_doc.layers[colour_layer].color!=0x80123456);layout();snapshot("colour_targets800");
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_PEN);process_action(552);assert(g_tool==EDITOR_TOOL_BRUSH&&g_doc.brush_size==1&&!g_doc.brush_smoothing&&g_doc.brush_hardness==100);
    process_action(ACTION_MENU_BASE+5);process_action(ACTION_MENU_ITEM_BASE+13);assert(g_open_menu==9);process_action(ACTION_MENU_ITEM_BASE);assert(g_modal_mode==MODAL_EFFECT&&g_doc.layers[g_effect_index].effect_kind==9);process_modal_action(ACTION_MODAL_CANCEL);
    for(unsigned kind=9;kind<=14;++kind){effect_open(kind);process_modal_action(ACTION_MODAL_PRIMARY);assert(g_doc.layers[g_effect_index].effect_kind==kind);process_modal_action(ACTION_MODAL_CANCEL);}
    document_reset();process_action(ACTION_NEW);layout();assert(effective(g_size_root)&&nodes[g_size_root].z>nodes[g_modal_panel].z);
    for(int preset=1;preset<=10;++preset){size_preset_changed(0,preset,0);char text[64];a.textbox_text_copy(g_textbox,text,sizeof(text));unsigned pw=0,ph=0;assert(!parse_dimensions(text,&pw,&ph)&&pw==g_size_w[preset]&&ph==g_size_h[preset]);}snapshot("new_presets800");
    a.textbox_set_text(g_textbox,"13 x 17");process_modal_action(ACTION_MODAL_PRIMARY);assert(g_doc.canvas_w==13&&g_doc.canvas_h==17&&g_doc.brush_size==1&&!g_doc.resample);
    process_action(ACTION_RESIZE);a.textbox_set_text(g_textbox,"26 x 34");process_modal_action(ACTION_MODAL_PRIMARY);assert(g_doc.canvas_w==26&&g_doc.canvas_h==34&&g_doc.layers[0].x1==25);assert(document_undo()==1&&g_doc.canvas_w==13&&g_doc.canvas_h==17);
    process_action(646);a.textbox_set_text(g_textbox,"52 x 68");process_modal_action(ACTION_MODAL_PRIMARY);assert(g_doc.canvas_w==13&&g_doc.resize_w==52&&g_doc.resize_h==68);
    document_reset();process_action(ACTION_NEW);size_preset_changed(0,9,0);process_modal_action(ACTION_MODAL_PRIMARY);assert(g_modal_mode==MODAL_NONE&&g_doc.canvas_w==16&&g_doc.canvas_h==16);
    for(const char *dimensions:{"16x16","16 x 16","16X16","16 \xC3\x97 16"," \t16 x 16\t"})
    {
        document_reset();process_action(ACTION_NEW);a.textbox_set_text(g_textbox,dimensions);char copied[64];assert(a.textbox_text_copy(g_textbox,copied,sizeof(copied))==(int)std::strlen(dimensions));process_modal_action(ACTION_MODAL_PRIMARY);assert(g_modal_mode==MODAL_NONE&&g_doc.canvas_w==16&&g_doc.canvas_h==16);
    }
    for(const char *dimensions:{"16","16x0","0x16","16x16junk","8193x16","999999999999999x16"})
    {process_action(ACTION_RESIZE);a.textbox_set_text(g_textbox,dimensions);process_modal_action(ACTION_MODAL_PRIMARY);assert(g_modal_mode==MODAL_RESIZE&&g_doc.canvas_w==16&&g_doc.canvas_h==16);process_modal_action(ACTION_MODAL_CANCEL);}
    std::puts("PASS: native textbox character-count contract, 16x16/16 x 16/uppercase/multiplication sign canvas creation, invalid dimensions leave document unchanged");
    document_new(64,64,0xFF406080);g_doc.edit_mode=1;document_render_now();reset_document_view();g_fit_mode=1;g_tool=EDITOR_TOOL_PEN;g_doc.foreground=0xFFFF0000;layout();sync_image_layout();auto undo_baseline=imgs[g_view_image].pixels;
    begin_tool_drag(5,10);finish_tool_drag(50,10);document_render_now();redraw_view_image();auto undo_painted=imgs[g_view_image].pixels;assert(undo_painted!=undo_baseline);
    test_mouse={};g_previous_buttons=0;a.textbox_clear_focus();test_held[SACX_KEY_LCTRL]=true;test_pressed=SACX_KEY_Z;unsigned before_undo_touches=view_touches;assert(editor_update(&a)==0);test_pressed=0;test_held[SACX_KEY_LCTRL]=false;assert(imgs[g_view_image].pixels==undo_baseline&&view_touches>before_undo_touches);
    test_held[SACX_KEY_LCTRL]=test_held[SACX_KEY_LSHIFT]=true;test_pressed=SACX_KEY_Z;assert(editor_update(&a)==0);test_pressed=0;test_held[SACX_KEY_LCTRL]=test_held[SACX_KEY_LSHIFT]=false;assert(imgs[g_view_image].pixels==undo_painted);
    // A deferred redraw must not be recorded as published before pixels can
    // actually be shown; completion must update with a stationary mouse.
    unsigned displayed_version=g_view_preview_version;g_doc.preview_incomplete=1;++g_doc.preview_version;assert(editor_update(&a)==0&&g_view_preview_version==displayed_version);g_doc.preview_incomplete=0;assert(editor_update(&a)==0&&g_view_preview_version==g_doc.preview_version);
    field_submit(g_fields[0],"12",(void*)0);assert(g_doc.layers[g_doc.selected_layer].stroke==12&&tool_width_value(EDITOR_TOOL_PEN)==12);field_submit(g_fields[13],"24",(void*)13);assert(g_doc.layers[g_doc.selected_layer].stroke==24&&tool_width_value(EDITOR_TOOL_PEN)==12);uint32_t next_pen_colour=g_doc.foreground;field_submit(g_fields[15],"ABCDEF",(void*)15);assert(g_doc.layers[g_doc.selected_layer].color==0xFFABCDEF&&g_doc.foreground==next_pen_colour);
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_HIGHLIGHTER);field_submit(g_fields[0],"30",(void*)0);assert(g_doc.layers[g_doc.selected_layer].stroke==24&&tool_width_value(EDITOR_TOOL_HIGHLIGHTER)==30);process_action(ACTION_TOOL_BASE+EDITOR_TOOL_PEN);begin_tool_drag(5,25);finish_tool_drag(50,25);assert(g_doc.layers[g_doc.selected_layer].stroke==12&&g_doc.layers[g_doc.selected_layer].color==g_doc.foreground);
    field_submit(g_fields[1],"80",(void*)1);field_submit(g_fields[14],"20",(void*)14);assert(g_doc.layers[g_doc.selected_layer].opacity==51&&tool_alpha_value(EDITOR_TOOL_PEN)==204);begin_tool_drag(5,40);finish_tool_drag(50,40);assert(g_doc.layers[g_doc.selected_layer].stroke==12&&g_doc.layers[g_doc.selected_layer].opacity==204);
    unsigned before_tool_switch=g_doc.layer_count;a.textbox_set_focus(g_fields[0],1);process_action(ACTION_TOOL_BASE+EDITOR_TOOL_HIGHLIGHTER);assert(node_text(g_fields[0])=="30"&&!a.textbox_focused(g_fields[0])&&g_doc.layer_count==before_tool_switch);process_action(ACTION_TOOL_BASE+EDITOR_TOOL_PEN);assert(node_text(g_fields[0])=="12"&&node_text(g_fields[1])=="80"&&g_doc.layer_count==before_tool_switch);
    document_render_now();redraw_view_image();auto before_active_undo=imgs[g_view_image].pixels;unsigned active_history=g_doc.history_pos,active_layers=g_doc.layer_count;begin_tool_drag(5,55);update_tool_drag(20,55);assert(g_dragging&&g_doc.layer_count==active_layers+1);test_mouse.buttons=1;g_previous_buttons=1;test_held[SACX_KEY_LCTRL]=true;test_pressed=SACX_KEY_Z;assert(editor_update(&a)==0);test_pressed=0;test_held[SACX_KEY_LCTRL]=false;test_mouse.buttons=0;g_previous_buttons=0;assert(!g_dragging&&g_doc.layer_count==active_layers&&g_doc.history_pos==active_history&&imgs[g_view_image].pixels==before_active_undo);
    std::puts("PASS: stationary-pointer keyboard undo/redo, deferred redraw publication, persistent toolbar widths/opacity per tool, Properties isolated from next-stroke defaults");
    a.img_save=[](uint32_t,const char *path,uint32_t,uint32_t)->int{memory_files[path]={1,2,3,4};return 0;};
    execute_export("0:/progress-export.png");assert(g_export_busy&&g_progress_visible&&effective(g_progress_track));
    bool saw_render_progress=false;
    for(unsigned i=0;g_export_busy;++i){assert(i<3000);update_export_job();if(g_export_busy&&g_progress_percent>0&&g_progress_percent<100){saw_render_progress=true;assert(nodes[g_progress_fill].w>0&&nodes[g_progress_fill].w<=nodes[g_progress_track].w);}}
    assert(saw_render_progress&&!g_progress_visible&&memory_files.count("0:/progress-export.png"));
    execute_export("0:/cancel-progress.png");assert(g_progress_visible);project_export_cancel();update_export_job();assert(!g_export_busy&&!g_progress_visible&&!memory_files.count("0:/cancel-progress.png"));
    execute_export("0:/progress-preview.png");update_export_job();snapshot("export_progress");project_export_cancel();update_export_job();
    assert(load_path("0:/missing-progress.dihc","missing-progress")!=0&&!g_loading_progress&&!g_progress_visible);
    assert(!document_new(512,384,0xFF203040));document_render_now();g_doc.selected_layer=0;
    g_doc.foreground=0xFFFF0000;g_doc.brush_size=1;g_doc.brush_opacity=255;g_doc.brush_hardness=100;g_doc.brush_spacing=1;
    uint32_t paint_image=g_doc.layers[0].image;uint64_t paint_regions=image_region_pixels[paint_image];unsigned paint_full=image_full_touches[paint_image];
    assert(!document_paint(100,100,104,100,0,0,0,0));assert(image_region_pixels[paint_image]-paint_regions==5&&image_full_touches[paint_image]==paint_full);document_render_now();
    unsigned still_version=g_doc.preview_version;uint64_t still_regions=image_region_pixels[paint_image];
    assert(!document_paint(100,100,104,100,0,0,0,0));assert(!g_doc.render_pending&&g_doc.preview_version==still_version&&image_region_pixels[paint_image]==still_regions);
    document_commit(1);assert(document_undo());assert(g_doc.layers[0].pixels[100*g_doc.layers[0].stride+100]==0xFF203040);
    assert(document_redo());assert(g_doc.layers[0].pixels[100*g_doc.layers[0].stride+100]==0xFFFF0000&&image_full_touches[paint_image]==paint_full);
    assert(image_region_pixels[paint_image]-paint_regions==5+2*32*32);
    std::puts("PASS: five-pixel brush edit publishes five source pixels; stationary input does no work; undo/redo publish only changed history tiles");
    uint64_t legacy_seconds=ui_seconds;ui_real_ms=400000;a.time_monotonic_ms=[]()->uint64_t{return ui_real_ms;};
    assert(!document_new(32,32,0xFF203040));document_render_now();workspace_recovery_allocate();g_doc.last_edit_ms=ui_real_ms;
    for(unsigned i=0;i<g_tab_count;++i)if(i!=g_active_tab)g_tabs[i].recovery_tick_ms=ui_real_ms+600000;
    g_recovery_observed_valid=true;g_recovery_observed_mouse=test_mouse;g_recovery_last_input_ms=ui_real_ms;
    unsigned clock_writes=file_write_calls;
    assert(editor_now_ms()==ui_real_ms);
    for(unsigned i=0;i<120;++i){ui_seconds+=10000;workspace_recovery_step();}
    assert(file_write_calls==clock_writes);
    ui_real_ms=459999;workspace_recovery_step();assert(file_write_calls==clock_writes);
    ui_real_ms=460000;workspace_recovery_step();assert(file_write_calls>clock_writes);
    unsigned saved_writes=file_write_calls;
    for(unsigned i=0;i<120;++i){ui_seconds+=10000;workspace_recovery_step();}
    assert(file_write_calls==saved_writes);
    g_tabs[g_active_tab].recovered_version=~0u;ui_real_ms=520000;++test_mouse.x;workspace_recovery_step();assert(file_write_calls==saved_writes);
    ui_real_ms=524999;workspace_recovery_step();assert(file_write_calls==saved_writes);
    ui_real_ms=525000;workspace_recovery_step();assert(file_write_calls>saved_writes);
    a.time_monotonic_ms=nullptr;ui_seconds=legacy_seconds;
    std::puts("PASS: recovery ignores accelerated frame clocks, waits 60 real seconds between attempts and observes five real seconds of input idle");
    process_action(ACTION_TOOL_BASE+EDITOR_TOOL_BRUSH);field_submit(g_fields[1],"0",(void *)1);layout();assert(g_field_visible[1]);
    sacx_mouse_state slider={};slider.x=nodes[root_node].x+g_field_x[1];slider.y=nodes[root_node].y+g_field_track_y[1];slider.buttons=1;g_previous_buttons=0;
    assert(workspace_mouse(slider)&&g_slider==1);g_previous_buttons=1;
    unsigned slider_text_sets=text_set_calls,slider_history=g_doc.history_pos;
    for(unsigned i=0;i<60;++i)assert(workspace_mouse(slider));
    slider.buttons=0;assert(workspace_mouse(slider));g_previous_buttons=0;
    assert(g_slider==-1&&text_set_calls==slider_text_sets&&g_doc.history_pos==slider_history);
    std::puts("PASS: stationary colour-picker/slider holds avoid repeated text, palette, layout and history work");
    std::puts("PASS: small progress bar during project reading/rendering and export, bounded fill geometry, success/cancel/failure cleanup");
    std::puts("PASS: live region guides, unclamped drawing capture, stroke/fill/drawing colour targets, hue alpha, six fun filters, size presets, arbitrary new canvas, editable image resize and separate export sizing");
    std::puts("PASS: blur, pixelate and adjustment region clicks, movement, resize handles, locking and hidden-layer fallback");
    std::puts("PASS: element-specific stroke/filter/curve controls, persistent selection clips, deselect button, popup input stacking, packaged resize cursor directions");
    std::puts("Dihcasso UI: viewer defaults, tabs, dirty navigation, panels, export and layouts passed");return 0;
}
