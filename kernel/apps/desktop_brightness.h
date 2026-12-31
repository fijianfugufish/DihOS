#pragma once

// Desktop-only dimming. The panel remains at its firmware backlight level.
struct DesktopBrightness {
    unsigned percent=100;
    bool step(bool down,bool up,bool modified){
        if(modified || down==up)return false;
        if(down && percent>10)percent-=5;
        if(up && percent<100)percent+=5;
        return true;
    }
    unsigned alpha() const { return ((100-percent)*255+50)/100; }
};
