#include "editor.h"

// Sequential decoding keeps animation memory independent of frame count.
// GIF is decoded here; animated WebP frames use DihOS's still WebP decoder.
struct animation_state
{
    uint8_t *data;
    uint32_t size,pos,start,w,h,image,stride,kind;
    uint32_t *pixels,*backup;
    uint32_t palette[256],background,delay,repeat,loops,frame;
    uint32_t previous_x,previous_y,previous_w,previous_h,previous_disposal;
    uint64_t deadline;
    bool paused,ended,loop_extension;
};
static uint32_t le16(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8);}
static uint32_t le24(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16);}
static uint32_t le32(const uint8_t *p){return le24(p)|((uint32_t)p[3]<<24);}
static bool tag(const uint8_t *p,const char *s){return p[0]==(uint8_t)s[0]&&p[1]==(uint8_t)s[1]&&p[2]==(uint8_t)s[2]&&p[3]==(uint8_t)s[3];}
static uint64_t now_ms(void)
{
    if(SACX_API_HAS(g_api,time_monotonic_ms))return g_api->time_monotonic_ms();
    return g_api->time_seconds()*1000;
}
void animation_dispose(void *pointer)
{
    animation_state *a=(animation_state *)pointer;if(!a)return;
    editor_free(a->data);editor_free(a->backup);editor_free(a);
}
static bool palette_read(animation_state *a,uint32_t *palette,uint32_t count)
{
    if(count>256||count*3>a->size-a->pos)return false;
    for(uint32_t i=0;i<count;++i){const uint8_t *p=a->data+a->pos;a->pos+=3;palette[i]=0xFF000000|((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];}return true;
}
static bool blocks_skip(animation_state *a)
{
    while(a->pos<a->size){uint32_t n=a->data[a->pos++];if(!n)return true;if(n>a->size-a->pos)return false;a->pos+=n;}return false;
}
static void dispose_previous(animation_state *a)
{
    if(a->previous_disposal==3&&a->backup)
    {
        for(uint32_t y=0;y<a->h;++y)for(uint32_t x=0;x<a->w;++x)a->pixels[(uint64_t)y*a->stride+x]=a->backup[(uint64_t)y*a->w+x];
    }
    else if(a->previous_disposal==2)
        for(uint32_t y=a->previous_y;y<a->previous_y+a->previous_h;++y)
            for(uint32_t x=a->previous_x;x<a->previous_x+a->previous_w;++x)a->pixels[(uint64_t)y*a->stride+x]=a->background;
    a->previous_disposal=0;
}
static bool lzw_decode(const uint8_t *data,uint32_t bytes,uint32_t minimum,uint8_t *output,uint32_t capacity)
{
    if(minimum<2||minimum>8)return false;
    uint16_t prefix[4096];uint8_t suffix[4096],stack[4096];
    uint32_t clear=1u<<minimum,end=clear+1,next=end+1,bits=minimum+1,bit=0,written=0;
    int32_t old=-1;uint8_t first=0;
    for(uint32_t i=0;i<clear;++i){prefix[i]=0;suffix[i]=(uint8_t)i;}
    while((uint64_t)bit+bits<=(uint64_t)bytes*8)
    {
        uint32_t code=0;for(uint32_t k=0;k<bits;++k)code|=((data[(bit+k)/8]>>((bit+k)%8))&1u)<<k;bit+=bits;
        if(code==clear){next=end+1;bits=minimum+1;old=-1;continue;}
        if(code==end)return written==capacity;
        if(code>next||code>=4096)return false;
        uint32_t current=code,top=0;
        if(code==next){if(old<0)return false;stack[top++]=first;current=(uint32_t)old;}
        while(current>=clear)
        {
            if(current>=next||top>=4095)return false;
            stack[top++]=suffix[current];current=prefix[current];
        }
        first=suffix[current];stack[top++]=first;
        if(top>capacity-written)return false;
        while(top)output[written++]=stack[--top];
        if(old>=0&&next<4096)
        {
            prefix[next]=(uint16_t)old;suffix[next]=first;++next;
            if(next==(1u<<bits)&&bits<12)++bits;
        }
        old=(int32_t)code;
    }
    return written==capacity;
}
static int gif_frame(animation_state *a)
{
    uint32_t disposal=0,delay=100;int32_t transparent=-1;
    for(uint32_t guard=0;guard<100000&&a->pos<a->size;++guard)
    {
        uint8_t type=a->data[a->pos++];
        if(type==0x3B)
        {
            if(!a->loop_extension||(a->repeat&&a->loops>=a->repeat))return 0;
            ++a->loops;a->pos=a->start;a->previous_disposal=2;a->previous_x=a->previous_y=0;a->previous_w=a->w;a->previous_h=a->h;continue;
        }
        if(type==0x21)
        {
            if(a->pos>=a->size)return -1;uint8_t label=a->data[a->pos++];
            if(label==0xF9)
            {
                if(a->size-a->pos<6||a->data[a->pos]!=4||a->data[a->pos+5])return -1;
                const uint8_t *p=a->data+a->pos+1;disposal=(p[0]>>2)&7;delay=le16(p+1)*10;transparent=p[0]&1?p[3]:-1;a->pos+=6;
            }
            else if(label==0xFF&&a->size-a->pos>=12&&a->data[a->pos]==11)
            {
                bool netscape=tag(a->data+a->pos+1,"NETS")||tag(a->data+a->pos+1,"ANIM");a->pos+=12;
                if(netscape&&a->size-a->pos>=5&&a->data[a->pos]==3&&a->data[a->pos+1]==1){a->loop_extension=true;a->repeat=le16(a->data+a->pos+2);}
                if(!blocks_skip(a))return -1;
            }
            else if(!blocks_skip(a))return -1;
            continue;
        }
        if(type!=0x2C||a->size-a->pos<9)return -1;
        const uint8_t *d=a->data+a->pos;uint32_t x=le16(d),y=le16(d+2),w=le16(d+4),h=le16(d+6);uint8_t flags=d[8];a->pos+=9;
        if(!w||!h||(uint64_t)x+w>a->w||(uint64_t)y+h>a->h)return -1;
        uint32_t palette[256];for(uint32_t i=0;i<256;++i)palette[i]=a->palette[i];
        if((flags&128)&&!palette_read(a,palette,2u<<(flags&7)))return -1;
        if(a->pos>=a->size)return -1;uint32_t minimum=a->data[a->pos++];
        uint8_t *compressed=(uint8_t *)editor_alloc(a->size-a->pos+1),*indices=(uint8_t *)editor_alloc(w*h);
        if(!compressed||!indices){editor_free(compressed);editor_free(indices);return -1;}
        uint32_t bytes=0;bool complete=false;
        while(a->pos<a->size){uint32_t n=a->data[a->pos++];if(!n){complete=true;break;}if(n>a->size-a->pos)break;for(uint32_t i=0;i<n;++i)compressed[bytes++]=a->data[a->pos++];}
        bool decoded=complete&&lzw_decode(compressed,bytes,minimum,indices,w*h);editor_free(compressed);
        if(!decoded){editor_free(indices);return -1;}
        if(a->frame==0&&transparent>=0){a->background=0;for(uint32_t iy=0;iy<a->h;++iy)for(uint32_t ix=0;ix<a->w;++ix)a->pixels[(uint64_t)iy*a->stride+ix]=0;}
        dispose_previous(a);
        if(disposal==3)
        {
            if(!a->backup)a->backup=(uint32_t *)editor_alloc(a->w*a->h*4);
            if(!a->backup){editor_free(indices);return -1;}
            for(uint32_t iy=0;iy<a->h;++iy)for(uint32_t ix=0;ix<a->w;++ix)a->backup[(uint64_t)iy*a->w+ix]=a->pixels[(uint64_t)iy*a->stride+ix];
        }
        uint32_t row=0,pass=0;const uint32_t starts[4]={0,4,2,1},steps[4]={8,8,4,2};
        for(uint32_t iy=0;iy<h;++iy)
        {
            uint32_t out_y=flags&64?row:iy;
            for(uint32_t ix=0;ix<w;++ix){uint32_t color=indices[iy*w+ix];if((int32_t)color!=transparent)a->pixels[(uint64_t)(y+out_y)*a->stride+x+ix]=palette[color];}
            if(flags&64){row+=steps[pass];while(row>=h&&pass<3)row=starts[++pass];}
        }
        editor_free(indices);a->previous_x=x;a->previous_y=y;a->previous_w=w;a->previous_h=h;a->previous_disposal=disposal;
        a->background=transparent>=0?0:a->background;a->delay=delay<20?20:delay;++a->frame;return 1;
    }
    return -1;
}
static int webp_frame(animation_state *a)
{
    for(uint32_t guard=0;guard<100000;++guard)
    {
        if(a->pos+8>a->size)
        {if(a->repeat&&a->loops+1>=a->repeat)return 0;++a->loops;a->pos=a->start;}
        const uint8_t *c=a->data+a->pos;uint32_t n=le32(c+4);
        if(n>a->size-a->pos-8)return -1;uint32_t next=a->pos+8+n+(n&1);a->pos=next;
        if(!tag(c,"ANMF"))continue;if(n<16)return -1;
        const uint8_t *d=c+8;uint32_t x=le24(d)*2,y=le24(d+3)*2,w=le24(d+6)+1,h=le24(d+9)+1,delay=le24(d+12),flags=d[15];
        if((uint64_t)x+w>a->w||(uint64_t)y+h>a->h||flags>3)return -1;
        uint32_t payload=n-16;uint8_t *riff=(uint8_t *)editor_alloc(payload+12);if(!riff)return -1;
        const char *magic="RIFFxxxxWEBP";for(uint32_t i=0;i<12;++i)riff[i]=(uint8_t)magic[i];uint32_t length=payload+4;
        for(uint32_t i=0;i<4;++i)riff[4+i]=(uint8_t)(length>>(i*8));for(uint32_t i=0;i<payload;++i)riff[12+i]=d[16+i];
        uint32_t image=0,iw=0,ih=0,*p=0,stride=0;
        int rc=g_api->img_load_memory(riff,payload+12,&image);editor_free(riff);if(rc)return -1;
        if(g_api->img_size(image,&iw,&ih)||iw!=w||ih!=h||g_api->img_pixels(image,&p,&stride)){g_api->img_destroy(image);return -1;}
        dispose_previous(a);
        for(uint32_t iy=0;iy<h;++iy)for(uint32_t ix=0;ix<w;++ix)
        {uint32_t &dest=a->pixels[(uint64_t)(y+iy)*a->stride+x+ix],src=p[(uint64_t)iy*stride+ix];dest=flags&2?src:editor_blend(dest,src,255,0);}
        g_api->img_destroy(image);a->previous_x=x;a->previous_y=y;a->previous_w=w;a->previous_h=h;a->previous_disposal=flags&1?2:0;
        a->delay=delay<20?20:delay;++a->frame;return 1;
    }
    return -1;
}
int animation_open(const char *raw,const char *friendly)
{
    if(!editor_path_has_extension(raw,".gif")&&!editor_path_has_extension(raw,".webp"))return 0;
    uint32_t f=0;if(g_api->file_open(raw,SACX_FILE_READ,&f))return -1;uint64_t size=g_api->file_size(f);
    if(size<13||size>16u*1024*1024){g_api->file_close(f);return -1;}
    animation_state *a=(animation_state *)editor_alloc(sizeof(animation_state));if(!a){g_api->file_close(f);return -1;}
    a->size=(uint32_t)size;a->data=(uint8_t *)editor_alloc(a->size);uint32_t read=0;
    if(!a->data||g_api->file_read(f,a->data,a->size,&read)||read!=a->size){g_api->file_close(f);animation_dispose(a);return -1;}g_api->file_close(f);
    if(tag(a->data,"GIF8"))
    {
        a->kind=1;a->w=le16(a->data+6);a->h=le16(a->data+8);a->pos=13;
        if((a->data[10]&128)&&!palette_read(a,a->palette,2u<<(a->data[10]&7))){animation_dispose(a);return -1;}
        a->background=a->palette[a->data[11]];a->start=a->pos;
    }
    else if(tag(a->data,"RIFF")&&tag(a->data+8,"WEBP"))
    {
        uint32_t pos=12;bool animated=false;
        while(pos+8<=a->size)
        {
            const uint8_t *c=a->data+pos;uint32_t n=le32(c+4);if(n>a->size-pos-8){animation_dispose(a);return -1;}
            if(tag(c,"VP8X")&&n>=10){animated=(c[8]&2)!=0;a->w=le24(c+12)+1;a->h=le24(c+15)+1;}
            if(tag(c,"ANIM")&&n>=6){a->background=le32(c+8);a->repeat=le16(c+12);}
            if(tag(c,"ANMF")){a->start=a->pos=pos;break;}pos+=8+n+(n&1);
        }
        if(!animated){animation_dispose(a);return 0;}a->kind=2;
    }
    else{animation_dispose(a);return 0;}
    if(!a->w||!a->h||a->w>4096||a->h>4096||g_api->img_create(a->w,a->h,a->background,&a->image)||g_api->img_pixels(a->image,&a->pixels,&a->stride))
    {if(a->image)g_api->img_destroy(a->image);animation_dispose(a);return -1;}
    int rc=a->kind==1?gif_frame(a):webp_frame(a);
    if(rc!=1){g_api->img_destroy(a->image);animation_dispose(a);return -1;}
    g_api->img_touch(a->image);
    if(document_open_image(a->image,raw,friendly)){g_api->img_destroy(a->image);animation_dispose(a);return -1;}
    g_doc.animation=a;a->deadline=now_ms()+a->delay;return 1;
}
int animation_step(int force)
{
    animation_state *a=(animation_state *)g_doc.animation;if(!a||a->ended||(!force&&(a->paused||now_ms()<a->deadline)))return 0;
    if(force)a->paused=true;
    int rc=a->kind==1?gif_frame(a):webp_frame(a);
    if(rc<=0){a->ended=true;a->paused=true;return rc;}
    a->deadline=now_ms()+a->delay;g_api->img_touch(a->image);
    for(uint32_t y=0;y<a->h;++y)for(uint32_t x=0;x<a->w;++x)g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x]=a->pixels[(uint64_t)y*a->stride+x];
    g_api->img_touch(g_doc.preview);++g_doc.preview_version;g_doc.render_pending=0;return 1;
}
void animation_toggle(void)
{
    animation_state *a=(animation_state *)g_doc.animation;if(!a)return;
    if(a->ended){a->pos=a->start;a->ended=false;a->frame=a->loops=0;}a->paused=!a->paused;a->deadline=now_ms();
}
void animation_freeze(void)
{
    animation_dispose(g_doc.animation);g_doc.animation=0;
}
