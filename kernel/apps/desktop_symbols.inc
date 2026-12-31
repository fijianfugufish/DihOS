// Built-in Graphite symbols. User BMPs take precedence. Immutable storage
// is shared by the desktop and dock, with one rasterisation per symbol.
static uint32_t symbol_pixel(unsigned kind,int x,int y)
{
    auto box=[&](int l,int t,int r,int b,int radius){
        if(x<l || x>r || y<t || y>b)return false;
        int dx=x<l+radius?l+radius-x:x>r-radius?x-r+radius:0;
        int dy=y<t+radius?t+radius-y:y>b-radius?y-b+radius:0;
        return dx*dx+dy*dy<=radius*radius;
    };
    auto disk=[&](int cx,int cy,int r){int a=x-cx,b=y-cy;return a*a+b*b<=r*r;};
    auto fade=[&](uint32_t a,uint32_t b){
        uint32_t c=0xff000000u;
        for(int s=0;s<=16;s+=8)c|=((((a>>s)&255)*(128-y)+((b>>s)&255)*y)/128)<<s;
        return c;
    };
    constexpr uint32_t symbol_white=0xfff4f9ff,ink=0xff233350;
    if(kind==1 || kind==6){
        if(box(5,42,122,112,11))return fade(0xffe389,0xe69629);
        if(box(15,32,112,67,6))return symbol_white;
        if(box(7,16,55,54,9)||box(7,27,120,92,10))return fade(0xf5b532,0xc58119);
        return 0;
    }
    if(kind==7 || kind==2){
        uint32_t paper=0;
        if(box(18,6,109,121,11))paper=fade(0xffffff,0xcedef0);
        if(kind==2 && box(18,6,109,37,9))paper=fade(0xffca63,0xe98423);
        if(kind==2 && box(18,26,109,37,0))paper=0xfff9b345;
        if(box(34,50,92,55,2)||box(34,69,92,74,2)||box(34,88,75,93,2))paper=0xff65819c;
        if(kind==7 && x>74 && y<41){
            if(x-y>68)return 0;
            paper=0xff91b7ec;
        }
        return paper;
    }
    if(kind==5){
        if(box(44,9,84,26,8) || box(15,22,113,32,5))return symbol_white;
        if(y<38 || y>116 || x<23+(y-38)/12 || x>105-(y-38)/12)return 0;
        if(box(44,53,50,99,3)||box(61,53,67,99,3)||box(78,53,84,99,3))return 0xff398990;
        return fade(0xe6ffff,0x7acbd1);
    }
    if(!box(5,5,122,122,26))return 0;
    if(kind==0){
        int dy=y-64;if(dy<0)dy=-dy;
        if((dy<=24 && x+dy>=47 && x+dy<=58) || box(65,80,96,88,3))return 0xff83f2ce;
        return box(9,9,118,118,22)?fade(0x34465f,0x101824):0xff71839f;
    }
    if(kind==3){
        if(box(28,62,43,94,4)||box(56,35,71,94,4)||box(84,48,99,94,4))return symbol_white;
        return fade(0x2fbdaf,0x096578);
    }
    if(kind==4){
        if(disk(45,41,8)||disk(82,84,8))return ink;
        if(disk(45,41,16)||disk(82,84,16)||box(24,37,103,45,4)||box(24,80,103,88,4))return symbol_white;
        return fade(0x8d9fb9,0x42516a);
    }
    if(box(30,30,97,97,10) && !box(39,39,88,88,5))return symbol_white;
    if(box(36,49,90,55,1))return symbol_white;
    return fade(0x669cf5,0x344cb2);
}

static kimg desk_symbol(unsigned kind)
{
    static uint32_t pixels[9][64*64];
    static bool ready[9];
    if(kind>8)kind=8;
    if(!ready[kind]){
        for(int y=0;y<64;++y)for(int x=0;x<64;++x){
            unsigned count=0,r=0,g=0,b=0;
            for(int i=0;i<4;++i){
                uint32_t c=symbol_pixel(kind,x*2+(i&1),y*2+(i>>1));
                if(!c)continue;
                ++count;r+=(c>>16)&255;g+=(c>>8)&255;b+=c&255;
            }
            if(count)pixels[kind][64*y+x]=(count*255/4<<24)|(r/count<<16)|(g/count<<8)|(b/count);
        }
        ready[kind]=true;
    }
    return {64,64,pixels[kind]};
}
