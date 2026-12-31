#pragma once
// Keep open directories only for the current search. Advance by a small
// batch each frame so a large USB directory cannot monopolise the shell.
struct DesktopFind {
    enum Kind {App,Page,Directory,File,Calculation,Clip,Handler};
    struct Result {Kind kind;unsigned id;char value[256],title[128];};
    Result rows[128];
    unsigned count,root,depth,revision;
    struct Level {KDir dir;char path[256];};
    Level levels[7];
    bool running,limited;
    char query[40];
    uint64_t due;
    void stop(){
        while(depth)kdir_close(&levels[--depth].dir);
        running=false;
    }
    void begin(const char *text,bool files,uint64_t now){
        stop();count=root=0;limited=false;
        copy_text(query,sizeof query,text);
        running=files && *query;due=now+180;
    }
    static const char *prefix(Kind kind,bool has_icon){
        if(kind==Calculation)return "=   ";
        if(has_icon)return "";
        switch(kind){
        case App:return "App   ";
        case Page:return "Settings   ";
        case Directory:return "Folder   ";
        case File:return "File   ";
        default:return "";
        }
    }
    void add(Kind kind,unsigned id,const char *name,const char *value){
        if(count>=128){limited=true;return;}
        auto &r=rows[count++];
        r.kind=kind;r.id=id;
        copy_text(r.value,sizeof r.value,value);
        unsigned n=0;
        for(unsigned i=0;name[i] && n+1<sizeof r.title;++i){
            unsigned char c=name[i];
            r.title[n++]=c<32?' ':c;
        }
        r.title[n]=0;
    }
    void push(const char *path){
        if(depth>=7){limited=true;return;}
        Level &l=levels[depth];
        copy_text(l.path,sizeof l.path,path);
        if(!kdir_open(&l.dir,l.path))++depth;
    }
    bool tick(uint64_t now){
        if(!running || now<due)return false;
        unsigned old=count;
        for(unsigned i=0;i<10;++i){
            if(count>=128){limited=true;stop();break;}
            if(!depth){
                if(root==2){stop();break;}
                push(root++?"0:/Documents":"0:/Desktop");
                continue;
            }
            Level &l=levels[depth-1];
            kdirent e;
            int status=kdir_next(&l.dir,&e);
            if(status<=0){
                if(status<0)limited=true;
                kdir_close(&l.dir);--depth;continue;
            }
            char path[256];
            if(!desk_path(path,l.path,e.name)){limited=true;continue;}
            if(settings_match(query,e.name,"")){
                add(e.is_dir?Directory:File,0,e.name,path);
                auto &r=rows[count-1];
                uint32_t n=strlen(r.title);
                append_text(r.title,sizeof r.title,&n,"   /   ");
                append_text(r.title,sizeof r.title,&n,l.path+3);
                r.title[n]=0;
            }
            if(e.is_dir)push(path);
        }
        return old!=count || !running;
    }
};
