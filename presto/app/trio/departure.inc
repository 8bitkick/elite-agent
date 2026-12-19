// SPDX-License-Identifier: GPL-3.0-only
// Launch runs on the negative Z axis. Status 9 is the scripted tunnel.
// Keep the launch timer independent of the relative throttle buttons.
static bool departing,yielding_exit;
static unsigned exit_yields,exit_clear,exit_brake;
static int exit_pitch;
static void begin_departure(void){
    departing=true;yielding_exit=false;
    exit_clear=exit_brake=next_slot=0;
    for(unsigned i=0;i<8;i++)nearby[i].ship=0;
}
static bool departure_guard(unsigned status){
    if(invalid)return true;
    if(status==9)return false;
    if(status!=0 && status!=3){departing=yielding_exit=false;return false;}
    int z=(int)get(0x69560+104);
    if(invalid)return true;
    if(!yielding_exit && z<54000){departing=false;return false;}
    if(elapsed%4==0 || (state==HYPER && !delay_frames)){
        int pitch;
        bool conflict=projected_conflict(true,&pitch);
        if(invalid)return true;
        if(conflict){
            if(!yielding_exit){
                exit_pitch=pitch;exit_yields++;
                yielding_exit=true;
            }
            exit_clear=elapsed+20;
        }
    }
    if(!yielding_exit)return false;
    if((int)(exit_clear-elapsed)>0){
        if(!held && !exit_brake){
            unsigned wait=delay_frames;
            tap(113,BRAKE_FRAMES,0);
            if(held==113)exit_brake=BRAKE_FRAMES;
            delay_frames=wait;
        }
        if(!(elapsed%3))hw->mouse(0,exit_pitch);
        return true;
    }
    if(held)return true;
    if(exit_brake){
        unsigned wait=delay_frames;
        tap(114,exit_brake,0);
        if(held==114)exit_brake=0;
        delay_frames=wait;
        return true;
    }
    yielding_exit=false;
    return false;
}
