// SPDX-License-Identifier: GPL-3.0-only
#define PILOT 1
#ifndef HOLD
#define HOLD 420
#endif
#include "elite.c"
enum Phase {IDLE,TITLE,READY,MARKET,SELL,EQUIP,FUEL,UPGRADE,BUY,CHART,VERIFY,LAUNCH,
            HYPER,RETURN_CHART,RETURN_CHECK,TRANSIT,APPROACH,HALT};
static const char *const task[]={"Waiting","Countdown","Starting","Market","Selling",
 "Equipment","Refuelling","Upgrading","Buying","Chart","Checking course","Launching","Hyperspace",
 "Plotting return","Checking return","In transit","Approach","Stopped"};
static const Arc *hw;
static void (*boost)(bool);
static bool (*boosting)(void);
static bool auto_turbo;
static enum Phase state;
static unsigned retries,braked,selected,variation,retry_delay;
#ifdef PATROL_LAB
static unsigned return_delay;
#endif
static unsigned age,delay_frames,held,release_in,legs,side,turn,elapsed,arrived;
static unsigned unstable,saving_step,sequence,saving_ticks;
static bool manual,invalid,resumed_pilot;
static const char *reason;
// Fixed field text, validated monitor JSON (320 bytes), bounded system names
// and at most ten decimal digits per counter. Stress tested by guard_tests.
static char report[3072];
static unsigned get(unsigned addr){
    unsigned v=0;
    if(!word(hw,addr,&v))invalid=true;
    return v;
}
static int mag(int n){return n<0?-n:n;}
static bool master_flight,change_angle;
#include "traffic.inc"
static void phase(enum Phase next,unsigned delay){traffic_reset();state=next;age=0;delay_frames=delay;}
static bool release(void){
    if(held>=112){if(!hw->button(held,false))return false;}
    else if(held)hw->base.key(held>>4,held&15,false);
    held=release_in=0;
    return true;
}
static void stop(const char *s){
    if(boost)boost(false);
    if(a3000_has_audio_mute(hw))hw->audio_mute_ms(0);
    if(saving_step)hw->save_window(false);
    saving_step=0;release();manual=true;reason=s;phase(HALT,0);
}
static void tap(unsigned k,unsigned frames,unsigned pause){
    if(invalid||held)return;
    if(k>=112){if(!hw->button(k,true))return;}
    else {
        // Only the pilot's J presses in verified Elite flight request silence.
        if(k==66 && hw->mode13 && (hw->elite_build==0x156d7bd6 || hw->disc_crc==0x156d7bd6)
           && a3000_has_audio_mute(hw))hw->audio_mute_ms(1000);
        hw->base.key(k>>4,k&15,true);
    }
    held=k;release_in=frames;delay_frames=frames+pause;
}
static bool at(int x,int y){
    int dx=x-hw->x,dy=hw->y-y;
    if(!dx&&!dy)return true;
    if(hw->mouse(dx>60?60:dx< -60?-60:dx,dy>60?60:dy< -60?-60:dy))delay_frames=4;
    return false;
}
// F4 equipment rows at Leesti and Zaonce. Check the installed
// component and the actual net charge before spending again.
struct Upgrade { unsigned row,slot,value,cost; };
static const struct Upgrade upgrades[]={
    {68,0,5,7200}, {52,13,1,6000}, {100,8,1,15000},{132,0,13,53000}
};
static unsigned order,quote,upgrade_retries;
static unsigned gear(unsigned slot){return get(0x65310+4*slot);}
static bool plan_upgrade(unsigned cash,int here){
    if(here!=2&&here!=3)return false;
    for(unsigned i=0;i<sizeof upgrades/sizeof *upgrades;i++){
        const struct Upgrade *u=&upgrades[i];
        if((here==3)!=(u->value==13))continue;
        unsigned v=gear(u->slot);
        if(invalid)return false;
        if(v==u->value||(!u->slot && v==13))continue;
        if(v!=(u->slot?0:here==3?5:4)||cash<u->cost+4000)return false;
        order=i;quote=cash;upgrade_retries=selected=0;phase(UPGRADE,0);tap(4,5,55);
        return true;
    }
    return false;
}
// Only retry refused button presses or a selection that stayed on Fuel.
// Once a confirmation was sent the only safe action is to verify it.
static void retry_upgrade(const char *why){
    if(upgrade_retries>=2){stop(why);return;}
    upgrade_retries++;
    delay_frames=10;
}
static void buy_upgrade(unsigned cash){
    const struct Upgrade *u=&upgrades[order];
    if(selected==2){
        if(gear(u->slot)!=u->value||cash!=quote-u->cost||invalid){stop("Check equipment");return;}
        selected=0;phase(BUY,0);tap(3,5,55);return;
    }
    if(cash!=quote){stop("Quote changed");return;}

    // For the fingerprinted ADF, Equip Ship is page 3. During a redraw
    // the highlighted row can change before the item details catch up.
    // Check again on the final frame at the confirmation coordinates.
    unsigned page=get(0x6b070),shown=get(0x6b074);
    unsigned row=get(0x6b018),item=get(0x6b02c),last=get(0x6b020);
    unsigned target=(u->row-28)/8;
    if(invalid || page!=3 || shown!=3 || last!=(order==3?13u:12u)){
        stop("Check equipment screen");return;
    }
    if(selected && (row!=target || item!=target)){
        // A missed click leaves both fields at Fuel. Never buy another row.
        if(!row && !item)selected=0;
        retry_upgrade("Check equipment selection");return;
    }
    if(!selected){
        if(!at(70,u->row))return;
        tap(112,5,30);
        if(held==112)selected=1;
        else retry_upgrade("Equipment input busy");
    }else if(at(65,164)){
        tap(114,5,42);
        if(held==114)selected=2;
        else retry_upgrade("Equipment input busy");
    }
}
static const struct System {const char *name;int x,y;} systems[]={
    {"",0,0},{"LAVE",20,173},{"LEESTI",13,186},{"ZAONCE",33,185},
    {"RIEDQUAT",3,181},{"USZAA",3,153},{"DISO",11,174},{"ORERVE",12,203}
};
static int system_id(unsigned p){
    char name[12];
    if(!label(hw,p,name,sizeof name))return 0;
    for(int i=1;i<sizeof systems/sizeof *systems;i++){
        const char *s=systems[i].name;
        unsigned j=0;
        while(name[j]&&name[j]==s[j])j++;
        if(!name[j]&&!s[j])return i;
    }
    return 0;
}
// Patrol between Riedquat and one of the three tested destinations.
// Fall back to trading before the fuel reserve runs out.
#include "routes.inc"
static bool trading;
static int target(int here){
    if(here==3)return 1;
    if(here==4)return get(0x6534c)<1600?1:route?route:choose();
    if(here==5||here==6||here==7)return 4;
    if(here==2)return 1;
    if(gear(0)==13)return trading?2:4;
    if(gear(0)==5&&gear(13)&&gear(8)&&get(0x6534c)>=57100)return 3;
    return 2;
}
// Project station waypoint into the ship basis. The initial offset takes
// the Cobra around the planet before turning towards the orbital station.
// Fast approach is latched on arrival, never changed during braking.
static unsigned front;
static bool quick,fast_approach=true,fast_final,short_course;
static unsigned returns;
static bool return_course(int here,int dest,unsigned fuel,unsigned distance){
    return here==4&&dest==6&&fuel==36&&distance==34;
}
// Extended combat can leave a Q15 axis beyond 34000 even on final
// approach. Check all nine components before using an outlier. Bound
// component drift to 10%, reject skew or reflection, and scale to Q9
// before the products. The waypoint sum is bounded by
// 3 * 4260000 * 36044 / 256, below INT_MAX.
static bool flight_basis(const int *m){
    int v[9];
    for(int i=0;i<9;i++){
        if(m[i]<-36044||m[i]>36044)return false;
        v[i]=m[i]/64;
    }
    for(int j=0;j<3;j++){
        const int *a=v+j*3,*b=v+((j+1)%3)*3;
        int length=a[0]*a[0]+a[1]*a[1]+a[2]*a[2];
        int dot=a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
        if(length<460*460||length>564*564||mag(dot)>45056)return false;
    }
    return v[0]*(v[4]*v[8]-v[5]*v[7])+v[1]*(v[5]*v[6]-v[3]*v[8])+
           v[2]*(v[3]*v[7]-v[4]*v[6])>0;
}
static bool check_flight_basis(void){
    int m[9];
    for(int j=0;j<3;j++)for(int k=0;k<3;k++)m[j*3+k]=(int)get(0x6460c+j*4+k*16);
    return !invalid&&flight_basis(m);
}
// A torn station angle can span two VSYNC samples. Never steer using
// an invalid sample. Allow three frames before declaring a persistent fault.
static unsigned angle_wait;
static bool angle_ready(int angle){
    if(angle>=-1440&&angle<=1440){angle_wait=0;return true;}
    if(++angle_wait>3)stop("Bad alignment");
    return false;
}
static bool retreat,approach_hit,retry_final;
static unsigned aborts,last_damage;
static void abort_run(void){
    traffic_reset();
    retreat=true;rejoining=approach_hit=false;
    turn=1;braked=3;delay_frames=0;angle_wait=0;aborts++;
}
// A roll towards an offset waypoint is too slow at docking speed. Pitch
// out of the lane first, then brake and reacquire the entrance.
static bool station_dodge(void){
    if(!dodging && !head_on)return false;
    int x=(int)get(0x69560+72),y=(int)get(0x69560+88),z=(int)get(0x69560+104);
    if(invalid || x< -1600 || x>1600 || y< -1600 || y>1600)return false;
    if(!dodging){
        if(z>=64100 || !lane_ship)return false;
        int up=0;
        for(unsigned i=0;i<2;i++){
            int a=(int)get(0x69560+76+4*i),b=(int)get(lane_ship+72+16*i);
            if(invalid || a< -34000 || a>34000 || b< -500 || b>500)return false;
            up+=a*(b-(i?y:x));
        }
        dodge_pitch=up>0?-60:60;
        dodge_start=elapsed;dodge_hold=0;
        dodging=true;dodge_fast=braked==2;
    }
    unsigned dt=elapsed-dodge_start;
    if(!dodge_hold && dt<110 && x*x+y*y<500*500){
        int forward=(int)get(0x69560+100);
        if(!invalid && forward>3500 && !(dt%3))hw->mouse(0,dodge_pitch);
        if(!held && !dodge_fast && dt>=14 && forward<22000 && !invalid){
            tap(114,16,0);
            if(held==114)dodge_fast=true;
        }
        return true;
    }
    if(held)return true;
    if(!dodge_hold){
        if(dodge_fast){
            tap(113,26,0);
            if(held!=113)return true;
            braked=3;
        }
        dodge_hold=elapsed+40;
        return true;
    }
    if((int)(dodge_hold-elapsed)>0)return true;
    // A late dodge consumes the room needed to line up and match roll.
    if(approach_hit || z>=62250){abort_run();return true;}
    dodging=head_on=false;lane_side=0;delay_frames=0;rejoining=true;
    return false;
}
static void guide(void){
    int x=(int)get(0x646f4),y=(int)get(0x646f8),z=(int)get(0x646fc);
    if(invalid||x< -4000000||x>4000000||y< -4000000||y>4000000||z< -4000000||z>4000000){
        stop("Position unavailable");return;
    }
    if(turn==0 && z>235000 && mag(x)>150000)turn=1;
    // Intercept takes a tighter path around the planet. Do not change
    // its waypoint in mid-flight when the dashboard selection changes.
    int offset=short_course?220000:340000;
    int dx=((turn?0:(side?offset:-offset))-x),dy=-y,dz=(turn==2?260000:retreat?238000:225000)-z;
    if(!turn && mag(dx)+mag(dy)+mag(dz)<42000){turn=1;return;}
    int dist=mag(dx)+mag(dy)+mag(dz);
    if(turn==1&&dist<2900&&braked){
        if(retreat){
            // Rescan before committing to a slow approach.
            if(elapsed%5)return;
            traffic();
            if(invalid || lane_ship || rear_ship || lane_side)return;
            retreat=false;retry_final=rejoining=true;
        }
        turn=2;return;
    }
    // Brake twice. Accelerate only on the aligned inbound run. Leave
    // the final 13,144 units for slowing down and matching station roll.
    if(turn==2&&z>262144){stop("Missed entrance");return;}
    if(turn==2 && fast_final && braked==1 && z>225000 && z<240000 &&
       !lane_side && !lane_ship && !rear_ship && mag(x)<2400 && mag(y)<2400 &&
       (int)get(0x64634)>=32400 && !invalid){
        tap(114,20,1);if(held==114)braked=2;return;
    }
    if(turn==2&&braked==2&&z>249000){
        tap(113,26,1);if(held==113)braked=3;return;
    }
    if(turn==1&&dist<(front==13&&fast_final?7000:28000) && !braked){
        tap(113,62,3);if(held==113)braked=1;return;
    }
    // Aim short of the slot after yielding. Level out before switching to roll.
    if(turn==2 && rejoining){
        if(mag(x)<100 && mag(y)<100 && (int)get(0x64634)>32500)rejoining=false;
        else if(z>=254000 || approach_hit){abort_run();return;}
        else dz=256000-z;
    }
    if(turn==2&&!rejoining&&z>252000&&((get(0x646dc)==0&&get(0x646e0)==0)||z>257000)){
        int angle=(int)get(0x6475c);
        int right=(int)get(0x6460c),up=(int)get(0x6461c);
        if(invalid||right< -35000||right>35000||up< -35000||up>35000){stop("Bad alignment");return;}
        if(!angle_ready(angle))return;
        int rot=mag(up)*360/(mag(up)+mag(right)+1);
        if((right<0)!=(up<0))rot=-rot;
        int diff=(angle+rot+2160+16)%720-360;
        if(diff>0)diff-=360;else diff+=360;
        int mouse=-diff*76/100;
        if(mouse)hw->mouse(mouse>48?48:mouse< -48?-48:mouse,0);
        delay_frames=2;return;
    }
    if(turn==2){
        // Stay on the chosen side until the departing ship has passed.
        int error=(lane_side && z<252000 ? lane_side*(master_flight?3000:1500) : 0)-x;
        dx=dz/32+(mag(error)>50?2*error:0);
        dy=dz/32+(mag(y)>50?-2*y:0);
    }
    int axis[3];
    for(int j=0;j<3;j++){
        int sum=0;
        for(int k=0;k<3;k++){
            int q=(int)get(0x6460c+j*4+k*16);
            if(invalid||q< -36044||q>36044||
               ((q< -34000||q>34000)&&!check_flight_basis())){
                stop("Attitude unavailable");return;
            }
            int delta=k==0?dx:k==1?dy:dz;
            sum+=turn==2?(int)(((int64_t)delta*q)>>8):(delta/256)*q;
        }
        axis[j]=sum/128;
    }
    int a=axis[0],b=axis[1],c=axis[2];
    if(mag(a)>c/(turn==2?220:50) && mag(a)>mag(b)/12){
        int d=mag(a)>mag(b)?55:mag(a)*155/(mag(b)+1)+1;
        hw->mouse((a>0?-1:1)*(b<0?-1:1)*(d>55?55:d),0);
    }else if(mag(b)>c/(turn==2?300:70)){
        int d=mag(b)>c/3?42:mag(b)*165/(mag(c)+1)+1;
        hw->mouse(0,(b>0?1:-1)*(d>42?42:d));
    }else if(dist>(short_course?175000:235000) && age>60 && !turn)tap(66,10,49);
    if(!delay_frames)delay_frames=turn==2?4:11;
}
// Check the last attacker against its current target and health. Cached view coordinates can freeze when a
// ship flies behind us. Project relative world coordinates into our axes.
static unsigned score,ecm,energy;
static unsigned bank,fore,aft;
static bool witch;
static unsigned contact,shots;
struct Bearing { int relative[3], axes[2][3]; unsigned hp; };
static bool project_ship(unsigned p,int *view,struct Bearing *sample){
    const unsigned player=0x69560;
    if(p<0x6a000||p>0x7ff00||(p&3)||get(p+144)!=player||
       (get(p+112)!=1&&!(witch&&get(p+108)==30&&get(p+112)==0))||invalid)return false;
    unsigned hp=get(p+116);
    if(invalid||hp>10000)return false;
    if(sample)sample->hp=hp;
    int delta[3];
    for(unsigned i=0;i<3;i++){
        delta[i]=(int)(get(p+72+16*i)-get(player+72+16*i));
        if(invalid||delta[i]< -16000||delta[i]>16000)return false;
        if(sample)sample->relative[i]=delta[i];
    }
    for(unsigned j=0;j<3;j++){
        int sum=0;
        for(unsigned i=0;i<3;i++){
            int basis=(int)get(player+60+j*16+i*4);
            if(invalid||basis< -34000||basis>34000)return false;
            if(sample && j<2)sample->axes[j][i]=basis;
            sum+=delta[i]*basis;
        }
        view[j]=sum/32768;
    }
    return true;
}
static bool position(unsigned p,int *view){return project_ship(p,view,0);}
#include "pursuit.inc"
#include "departure.inc"
// Keep a verified attacker through turns, using live world coordinates.
// Fire and relative throttle use the buttons. Steering uses independent
// mouse deltas, so neither a burst nor braking should freeze the sight.
static bool tracking_pulse(void){
    return master_flight && !retries && !turn && !witch;
}
static bool track_attacker(void){
    int v[3];
    struct Bearing sample;
    if(!contact || !project_ship(contact,v,&sample)){
        contact=get(0x695f4);
        if(!project_ship(contact,v,&sample))return false;
    }
    int a=v[0],b=v[1],c=v[2],off=mag(a)+mag(b);
    int range=off+mag(c);
    if(invalid||range<5)return false;
    unsigned node=get(0x5add4);
    bool lock=node>=0x6a000 && node<=0x7fff4 && !(node&3) && get(node+8)==contact;
    if(invalid)return false;
    unsigned d2=(unsigned)a*a+(unsigned)b*b+(unsigned)c*c;
    if(!pursue_pulse(contact,d2,lock,fore==26 && aft==26,c,off,range))return false;
    if(change_angle && change_pass(contact,sample.hp,lock,b,d2)){
        hw->mouse(0,pass_pitch);
        delay_frames=2;return true;
    }
    if(!held && c>0 && (lock||off<c/22+12)){
        tap(112,5,0);shots++;
    }
    // Anticipate movement only when steering. Fire, throttle and safety
    // decisions above always use the observed target.
    intercept_aim(&sample,contact,elapsed,lock,c,&a,&b);
    off=mag(a)+mag(b);
    if(c>0 && off<c/100+3){delay_frames=1;return true;}
    if(mag(a)>mag(b)/6 && mag(a)>c/110){
        int dx=mag(a)>mag(b)/2?60:mag(a)*120/(mag(b)+1);
        hw->mouse((a>0?-1:1)*(b<0?-1:1)*dx,0);
    }else{
        int dy=c<1||mag(b)>c/3?62:mag(b)*135/(c+1)+1;
        hw->mouse(0,b>0?dy:-dy);
    }
    delay_frames=1;return true;
}
static bool pulse_defence(void){
    if(tracking_pulse())return track_attacker();
    unsigned p=get(0x695f4);
    if(p<0x6a000||p>0x7ff00||(p&3)||get(p+144)!=0x69560||invalid)return false;
    int a=(int)get(p+152),b=(int)get(p+156),c=(int)get(p+160);
    if(invalid||a< -20000||a>20000||b< -20000||b>20000||c< -20000||c>20000)return false;
    if(mag(a)+mag(b)+mag(c)<5)return false;
    contact=p;
    int x=0,y=0;
    if(c>0 && mag(a)+mag(b)<c/18+12){
        if(!held){tap(112,5,0);shots++;}
    }else if(mag(a)>mag(b)/5 && mag(a)>c/40){
        x=(a>0?-1:1)*(b<0?-1:1)*(mag(a)>mag(b)/2?60:mag(a)*120/(mag(b)+1));
    }else{
        int d=c<1||mag(b)>c/3?62:mag(b)*160/(c+1)+2;
        y=b>0?d:-d;
    }
    if(x||y)hw->mouse(x,y);
    delay_frames=3;
    return true;
}
#include "policy.inc"
#ifdef WITCH_REPLAY
#include "encounter.inc"
#define FIRST_PASS(normal,early) (retries?(normal):(early))
#else
#define FIRST_PASS(normal,early) (normal)
#endif
static bool guard,breaking,adaptive,intercept,marksman;
enum PursuitMode {NO_PURSUIT,PURSUIT,HUNTER,WIDE,LEAD,LEAD1,FOCUS};
static enum PursuitMode pursuit;
// Shorten the settling period after arrival only on a military ship.
// Preserve the standard controls when the commander has less equipment.
static bool intercept_ready(void){
    return intercept&&front==13&&ecm&&energy;
}
// Follow a verified attacker through the approach, but hand back
// control permanently at the first braking point for this docking.
static bool following(void){
    return pursuit!=NO_PURSUIT&&intercept_ready();
}
// Three quiet seconds at 50 Hz, with energy reserves and both shields up.
static bool recovery_clear(void){
    return elapsed-last_damage>=150 && bank>=64 && fore && aft && turn<2 && !braked;
}
// Rear defence stays available after upgrades and on retries until braking.
static bool rear_evasion_allowed(bool flight){
    return master_flight && state==APPROACH && flight && !witch &&
           (!turn || (turn==1 && !braked));
}
static bool combat_window(void){
    return !turn||(turn==1&&!braked&&following());
}
static int fire_divisor(void){
    // Focus keeps Lead steering but waits for a narrower firing angle.
    // An actual lock still takes precedence over this estimate.
    return !following()?20:pursuit==FOCUS?16:pursuit==PURSUIT?15:12;
}
static unsigned burst_frames(bool sustained){
    if(pursuit==HUNTER&&intercept_ready()&&bank<48)return 3;
    return sustained?9:10;
}
static unsigned settle_frames(void){return intercept_ready()?36:110;}
static int pitch_gain(bool sustained){
    // Marksman corrects small pitch errors faster. The maximum input,
    // target checks, roll gain and military burst length remain unchanged.
    if(intercept_ready())return marksman?165:130;
    return sustained?88:95;
}
// Separate estimates for each destination. A failed attempt costs its
// full flight and reload time but earns no credit for unbanked kills.
static struct Tactic {unsigned points,seconds;} tactics[sizeof systems/sizeof *systems][2];
static int learning;
static unsigned attempt_start,attempt_score;
static unsigned merit(struct Tactic *t){
    // Neutral prior of one point in six minutes.
    return (t->points+1)*360000u/(t->seconds+360);
}
static void select_tactic(int dest,unsigned points,bool retry){
    if(!adaptive||front!=13||dest<=0||dest>=(int)(sizeof systems/sizeof *systems))return;
    struct Tactic *pair=tactics[dest];
    guard=retry?!guard:merit(pair+1)>=merit(pair);
    learning=dest;attempt_start=frames;attempt_score=points;
}
static void finish_tactic(unsigned points,bool saved){
    if(!learning)return;
    struct Tactic *t=&tactics[learning][guard];
    t->seconds+=(frames-attempt_start)/50;
    if(saved&&points>=attempt_score&&points<=9800)t->points+=points-attempt_score;
    learning=0;
}
static unsigned exposed_at;
static void reset_break(void){breaking=false;exposed_at=0;}
// A healthy opposite shield can hide a fatal hit on the exposed side.
// Recheck for 45 frames after the last low reading. Never request J
// during a witchspace encounter or while approaching the docking slot.
static bool break_away(int b,int c,bool locked){
    unsigned reserve=bank+(fore<aft?fore:aft);
    if(reserve<65){breaking=true;exposed_at=elapsed;}
    if(elapsed-exposed_at>=45||reserve>=89)breaking=false;
    if(!breaking||(locked&&bank>=32))return false;
    low_frames++;
    if(held==112&&!release())return true;
    if(c>0)hw->mouse(0,b>0?-60:60);
    else if(!held&&elapsed%12<4){tap(66,6,2);return true;}
    delay_frames=3;return true;
}
// Project an unlocked target one or two frames ahead. Store raw observations
// so the correction cannot accumulate or carry across a target change.
static void lead_target(int *v,bool locked,int *pitch){
    unsigned dt=elapsed-previous_frame;
    int c=v[2];
    int ahead=pursuit==LEAD1?1:2;
    bool fresh=tracking==contact&&dt&&dt<=6&&c>0&&!locked;
    for(int k=0;k<2;k++){
        int raw=v[k];
        if(fresh){
            int cap=c/20+6;
            v[k]+=clip((raw-previous_view[k])*ahead/(int)dt,-cap,cap);
        }
        previous_view[k]=raw;
    }
    previous_view[2]=c;tracking=contact;previous_frame=elapsed;
    if(c>0&&mag(v[0])+mag(v[1])<c/4)*pitch=220;
}
static bool defend(void){
#ifdef WITCH_REPLAY
    if(!deaths)return legacy();
#endif
    if(gear(0)==4)return pulse_defence();
    int v[3];
    if(!contact||!position(contact,v)){
        contact=get(0x695f4);
        if(!position(contact,v))return false;
    }
    int a=v[0],b=v[1],c=v[2];
    if(mag(a)+mag(b)+mag(c)<5)return false;
    int x=0,y=0;
    // A fitted energy unit supports longer bursts. Steer during fire.
    bool sustained=energy&&(front==5||front==13);
    unsigned node=get(0x5add4);
    bool locked=node>=0x6a000&&node<=0x7fff4&&!(node&3)&&get(node+8)==contact;
    if(master_flight && !turn && !witch){
        int off=mag(a)+mag(b);
        combat_throttle(contact,(unsigned)a*a+(unsigned)b*b+(unsigned)c*c,c,off,locked);
    }
    int pitch=pitch_gain(sustained),roll=120;
    unsigned burst=burst_frames(sustained);
    if(!classic){
        predict(v,locked,&pitch,&roll,&burst);a=v[0];b=v[1];
    }else if((pursuit==LEAD||pursuit==LEAD1||pursuit==FOCUS)&&following()&&!witch){
        lead_target(v,locked,&pitch);a=v[0];b=v[1];
    }
    if(guard&&!witch&&front==13){
        if(break_away(b,c,locked))return true;
    }else if(!classic&&conserving){
        low_frames++;
        if(held==112)release();
        hw->mouse(42,c>0?-50:24);delay_frames=3;return true;
    }
    if(c>0 && (locked||mag(a)+mag(b)<c/fire_divisor()+23) && !held){
        tap(112,burst,0);shots++;
    }
    // Avoid steering past a centred target while waiting for lock.
    if(locked||(following()&&c>0&&mag(a)+mag(b)<c/100+4)){
        delay_frames=1;return true;
    }
    if(mag(a)>mag(b)/6 && mag(a)>c/130){
        x=(a>0?-1:1)*(b<0?-1:1)*(mag(a)>mag(b)/2?60:mag(a)*roll/(mag(b)+1));
    }else if(c<1||mag(b)>c/150){
        int d=c<1||mag(b)>c/3?62:mag(b)*pitch/(c+1)+1;
        y=b>0?d:-d;
    }
    if(x||y)hw->mouse(x,y);
    delay_frames=sustained?1:2;
    return true;
}
// Elite's F12 desktop, icon-bar Save submenu and drag to the open root.
// Coordinates are RISC OS units for the verified 3.11 desktop configuration.

static bool desktop_at(int x,int y){
    int dx=x-hw->x,dy=y-hw->y;
    if(!dx&&!dy)return true;
    if(hw->mouse(dx>48?48:dx< -48?-48:dx,dy>48?48:dy< -48?-48:dy))delay_frames=5;
    return false;
}
static bool manual_save;
// Type 47 mission word. The guest sets -999 when the ship is
// destroyed and grants equipment slot 10 on the subsequent docking.
static unsigned mission47,autolock;
static const char *mission_stage(unsigned v){
    switch(v){
    case 0:return "Waiting";
    case 1:return "Briefed";
    case 3:return "Active";
    case (unsigned)-999:return "Dock for reward";
    case 99999:return "Complete";
    default:return "Unknown";
    }
}
static unsigned saved_score,saved_weapon,saved_ecm,saved_energy,saved_lock,saved_mission;
static void remember_gear(void){
    saved_score=get(0x5a960);saved_weapon=gear(0);
    saved_ecm=gear(13);saved_energy=gear(8);
    saved_lock=gear(10);saved_mission=get(0x5ae18);
}
static int saved_system;
static void save_tick(void){
    if((hw->disc_crc!=0x156d7bd6&&hw->elite_build!=0x156d7bd6)||++saving_ticks>1400){stop("Save interrupted");return;}
    if(delay_frames){delay_frames--;return;}
    if(saving_step==1){
        if(hw->mode13)return;
        saving_step++;
    }
    if(saving_step<9 && hw->mode13){stop("Desktop changed");return;}
    switch(saving_step){
    case 2:if(desktop_at(1016,72)){tap(113,12,42);saving_step++;}break;
    case 3:if(desktop_at(1016,156))saving_step++;break;
    case 4:if(desktop_at(1180,156)){delay_frames=60;saving_step++;}break;
    case 5:
        // Elite remembers the pathname after a successful Save As or load.
        // Return submits that name. Never retry a slow SD commit by dragging.
        if(hw->save_seq || (resumed_pilot && hw->jameson_file && hw->jameson_reads)){
            if(held)return;
            hw->save_window(true);
            tap(71,10,60); // RISC OS Return
            saving_step=7;
            break;
        }
        if(desktop_at(1140,124)){
            hw->save_window(true);
            if(hw->button(112,true)){held=112;release_in=400;delay_frames=20;saving_step++;}
        }break;
    case 6:if(desktop_at(564,892)&&release()){delay_frames=60;saving_step++;}break;
    case 7:if(hw->save_seq!=sequence)saving_step++;break;
    case 8:if(desktop_at(1016,72)){tap(112,5,50);saving_step++;}break;
    case 9:if(hw->mode13 && result!=waiting){
        saving_step=0;
        finish_tactic(saved_score,true);
        bank_return(saved_system,saved_score);
        if(manual_save){manual_save=false;stop("Saved");}
        else if(saved_score>=9800)stop("Elite achieved");
        else phase(READY,30);
    }break;
    }
}
static unsigned saved_cash;
static unsigned last_save;
static bool fuel_retry;
static bool can_retry_fuel(unsigned cargo,unsigned food,unsigned computers){
    // The market quantities have already been checked against hold capacity.
    return !fuel_retry&&cargo<=1&&cargo==food+computers;
}
static bool autosave=true;
static bool jameson(void){
    return get(0x5a698)==0x656d614a && get(0x5a69c)==0x006e6f73 && !invalid;
}
static void begin_save(void){
    remember_gear();
    if(invalid){stop("Commander unreadable");return;}
    manual=false;reason=0;saving_step=1;saving_ticks=0;sequence=hw->save_seq;
    tap(12,8,100);
}
// On death, let the title reappear, then load the saved commander via Filer.
static bool short_reload(void){return quick&&saved_weapon==13&&strategy!=RAID;}
// A death can leave the title visible after F12. Retry once, only
// while the verified game remains in mode 13. Keep the original deadline.
static bool instruments;
#include "jameson_icon.inc"
static unsigned file_x,file_y;
static bool desktop_retry,loading_jameson;
static unsigned launch_reads,launch_disc;
static bool cmd(const char *,char *,uint32_t);
static void recover_tick(void){
    if((hw->disc_crc!=0x156d7bd6&&hw->elite_build!=0x156d7bd6)||++saving_ticks>1900){stop("Recovery timeout");return;}
    if(delay_frames){delay_frames--;return;}
    if(loading_jameson && (!hw->writable||!hw->jameson_file||hw->disc_crc!=launch_disc)){
        stop("Check commander disc");return;
    }
    switch(saving_step){
    case 10:
        desktop_retry=false;file_x=0;
        if(!hw->mode13||!recognised(hw)){stop("Session lost");return;}
        if(get(0x651d8)==640 && get(0x653a0)!=6){tap(12,6,short_reload()?42:65);saving_step++;}
        break;
    case 11:
        if(!desktop_retry&&saving_ticks>580&&hw->mode13&&recognised(hw)&&
           get(0x651d8)==640&&get(0x653a0)!=6&&!invalid){
            desktop_retry=true;tap(12,10,65);break;
        }
        if(hw->mode13)break;
        if(!jameson_at(hw->base.ram,file_x,file_y)){
            file_x=0;
            if(!find_jameson(hw->base.ram,&file_x,&file_y)){
                file_x=0;
                if(saving_ticks>1100)stop("Show Jameson and load manually");
                else delay_frames=20;
                break;
            }
        }
        if(desktop_at(file_x*2,1024-file_y*4)){
            if(!find_jameson(hw->base.ram,&file_x,&file_y) ||
               hw->x!=(int)file_x*2 || hw->y!=1024-(int)file_y*4){
                file_x=0;break;
            }
            launch_reads=hw->jameson_reads;
            tap(112,2,1);saving_step++;
        }
        break;
    case 12:tap(112,2,short_reload()?70:110);saving_step++;break;
    case 13:
        if(hw->jameson_reads==launch_reads){
            if(saving_ticks>1100)stop("Load Jameson manually");
            return;
        }
        if(!hw->mode13 && desktop_at(1016,72)){tap(112,5,short_reload()?60:100);saving_step++;}
        break;
    case 14:
        if(hw->mode13 && recognised(hw)){tap(112,5,short_reload()?50:75);saving_step++;}
        break;
    case 15:
        if(loading_jameson){
            if(result==waiting||!instruments||held)return;
            loading_jameson=false;saving_step=0;phase(IDLE,0);
            char reply[4];
            if(get(0x6534c)==1000 && system_id(0x65258)==1 && score==0)
                stop("Confirm Jameson with Start");
            else if(!cmd("start",reply,sizeof reply))stop("Check loaded Jameson");
            return;
        }
        if(result!=waiting && !get(0x65910) && get(0x6534c)==saved_cash && system_id(0x65258)==saved_system &&
           get(0x5a960)==saved_score && gear(0)==saved_weapon && gear(13)==saved_ecm &&
           gear(8)==saved_energy && gear(10)==saved_lock && get(0x5ae18)==saved_mission &&
           jameson() && !invalid){
            saving_step=0;contact=tracking=0;turn=0;invalid=false;reloads++;conserving=false;reset_break();
            finish_tactic(0,false);
            variation=(retries*67)%300;retry_delay=(retries*123)%600;
            phase(READY,30);
        }
        break;
    }
}
// Derived from the ARM status routine at &1c1bc. Each limit is inclusive.
static const struct Grade {unsigned minimum;const char *name;} grades[]={
    {0,"Harmless"},{50,"Mostly Harmless"},{400,"Poor"},{1000,"Average"},
    {1500,"Above Average"},{2500,"Competent"},{4500,"Dangerous"},
    {6000,"Deadly"},{8000,"Very Deadly"},{9800,"Elite"}
};
static unsigned grade(unsigned score){
    unsigned n=0;
    while(n+1<sizeof grades/sizeof *grades && score>=grades[n+1].minimum)n++;
    return n;
}
static void observe(void){
    instruments=false;
    if(result==waiting)return;
    invalid=false;
    score=get(0x5a960);front=gear(0);ecm=gear(13);energy=gear(8);
    mission47=get(0x5ae18);autolock=gear(10);
    instruments=!invalid && score<=0x7fffffff;
}
// Walk at most 32 live object nodes. Type 54 is the missile tested by
// the game's ECM handler. Ignore missiles heading towards other ships.
static bool scan_threats(bool acquire){
    unsigned best=0,nearest=16000;
    unsigned node=get(0x5adcc);
    for(unsigned i=0;i<32&&node;i++){
        if(node<0x6a000||node>0x7fff4||(node&3)||invalid)return false;
        unsigned p=get(node+8);
        if(p>=0x6a000&&p<=0x7ff00&&!(p&3)&&get(p+108)==54&&
           get(p+144)==0x69560&&get(p+116)<=10000&&!invalid)return true;
        if(acquire){
            int v[3];
            if(position(p,v)){
                unsigned range=mag(v[0])+mag(v[1])+mag(v[2]);
                if(range<nearest){nearest=range;best=p;}
            }
        }
        node=get(node);
    }
    if(!invalid&&best)contact=best;
    return false;
}
static unsigned last_ecm,ecm_uses;
static unsigned diversions,witch_start,witch_gain,last_alien;
// The diversion routine at &19780 creates type 30 ships with type 13
// escorts. Only engage live objects targeting the player.
static void hunt(unsigned dest,unsigned fuel){
    if(!witch){
        witch=true;diversions++;witch_start=score;last_alien=elapsed;
        contact=tracking=0;
    }
    if(age>3600||dest!=arrived||get(0x65288)>fuel||invalid){stop("Check escape course");return;}
    if(held&&held!=112)return;
    bool countdown=get(0x653a0)==3;
    if(!countdown&&(front!=13||bank<72||age>=1450||score>witch_start)){
        if(held&&!release())return;
        tap(65,6,1);return;
    }
    if(front==13){
        int v[3];
        if(!contact||!position(contact,v)){contact=0;scan_threats(true);}
        if(contact&&defend()){last_alien=elapsed;return;}
        if(countdown||elapsed-last_alien<80)return;
    }
    if(held&&!release())return;
    tap(65,8,25);
}
static void fly(const struct machine_hook_io *io){
    if(held && (!release_in||!--release_in) && !release())return;
    monitor(io);observe();
    if(manual)return;
    if(started)frames++;
    else if(instruments&&state>=READY){started=true;initial_score=banked=score;}
    if(saving_step){
        invalid=false;
        unsigned before=saving_step;
        if(before>=10)recover_tick();else save_tick();
        // Drag timing follows guest frames and the observed desktop pointer.
        // Both Return and mouse release end turbo until the SD commit is acknowledged.
        if(auto_turbo && boost && !invalid && !manual && before<10 &&
           ((saving_step>=1 && saving_step<=6) ||
            ((saving_step==8 || saving_step==9) && hw->save_seq!=sequence)))
            boost(true);
        return;
    }
    if(!compatible(io)||!hw->mode13||!recognised(hw)){
        if(state>TITLE)stop("Session lost");
        else phase(IDLE,0);
        return;
    }
    invalid=false;
    unsigned session=get(0x654b8),flight=get(0x65910),cash=get(0x6534c),fuel=get(0x65394);
    int here=system_id(0x65258),dest=system_id(0x6524c);
    if(invalid||!here||fuel>70||(flight!=0&&flight!=10)){
        if(state>TITLE){if(++unstable>60)stop("Unknown state");}
        else phase(IDLE,0);
        return;
    }
    if(state==IDLE){
        if(hw->disc_crc!=0x156d7bd6 && hw->elite_build==0x156d7bd6 && hw->jameson_file &&
           hw->writable && !session && !flight && get(0x651d8)==640 && !invalid){
            launch_disc=hw->disc_crc;launch_reads=hw->jameson_reads;
            phase(TITLE,0);return;
        }
        if(hw->disc_crc==0x156d7bd6 && !hw->save_seq && hw->writable&&here==1&&!flight&&session==0&&get(0x651d8)==640&&cash==1000&&!invalid)phase(TITLE,0);
        return;
    }
    age++;elapsed++;
    if(state==TITLE){
        if(session==21){stop("Use Start when docked");return;}
        if(age>=HOLD && hw->disc_crc!=0x156d7bd6){
            loading_jameson=true;saving_step=10;saving_ticks=delay_frames=0;return;
        }
        if(age>=HOLD){phase(READY,0);tap(112,5,36);}
        return;
    }
    if(state==READY && !session && age<160)return;
    if(get(0x653a0)==6){
        deaths++;witch=false;
        if(!autosave||(!hw->save_seq&&!resumed_pilot)||!saved_cash||retries>=12){stop("Game over");return;}
        release();retries++;saving_step=10;saving_ticks=0;delay_frames=short_reload()?110:230;return;
    }
    if(session!=21 || result==waiting){if(++unstable>60)stop("Session changed");return;}
    unstable=0;
    if(age>40000 || (state<TRANSIT && age>1800)){stop("Action timeout");return;}
    // Check before the launch delay and held-key returns. Continue during
    // countdown, but never treat the destination or witchspace as an exit.
    if(departing && (state==HYPER || state==TRANSIT) && flight && here!=arrived){
        if(departure_guard(get(0x653a0)))return;
    }else if(state!=HYPER)departing=yielding_exit=false;
    bool diverted=state==TRANSIT&&flight&&(get(0x653a0)==4||(witch&&get(0x653a0)==3));
    if(witch&&!diverted){
        if(score>witch_start)witch_gain+=score-witch_start;
        witch=false;contact=tracking=0;age=0;if(held==112)release();
    }
    bool rear_hit=false;
    bool allow_evasion=rear_evasion_allowed(flight);
    if((state==APPROACH||diverted)&&flight){
        unsigned old_fore=fore,old_aft=aft,old_bank=bank;
        bank=get(0x5a93c);fore=get(0x5a934);aft=get(0x5a938);
        if(invalid||bank>255||fore>255||aft>255){stop("Check shields");return;}
        if(fore<old_fore || aft<old_aft || bank<old_bank){
            last_damage=elapsed;
            if(turn==2 && (lane_side || dodging || rejoining || retry_final))approach_hit=true;
        }
        if(allow_evasion)rear_hit=rear_pressure(old_fore,old_aft,old_bank);
        // Re-engage if fresh damage makes the abandoned target relevant again.
        if(ignored && (fore<old_fore || aft<old_aft || bank<old_bank))ignored=0;
        conserving=bank<(conserving?42:24);
    }
    if((state==APPROACH||diverted)&&flight&&ecm&&(!held||held==112)&&!(elapsed%FIRST_PASS(5,4))&&
       scan_threats(energy&&combat_window()&&!contact&&age>(intercept_ready()?35:FIRST_PASS(100,80)))&&elapsed-last_ecm>FIRST_PASS(50,40)){
        if(held&&!release())return;
        tap(41,8,2);last_ecm=elapsed;ecm_uses++;return;
    }
    // Keep collision prediction independent of weapon and retry count.
    if(master_flight && state==APPROACH && flight && !turn && !witch && !invalid &&
       (contact||fore<26||aft<26||breaking_off()) && collision_turn())return;
    // Keep aft defence on retries and on the inbound leg until braking.
    if(allow_evasion && !invalid && rear_turn(rear_hit))return;
    if(state==APPROACH && flight && turn==2 && !invalid){
        traffic();
        if(!invalid && station_dodge())return;
        if(!invalid && approach_hit && !held && (int)get(0x646fc)<256000 && !invalid){
            abort_run();return;
        }
    }
    // Cruise includes time spent mass locked. Never accelerate final alignment,
    // known hostiles, recent hits, an invalid read or a save transition.
    if(auto_turbo && boost && !lane_side && !retreat && !rejoining && !lane_ship && !rear_ship && state==APPROACH && flight && here==arrived &&
       !witch && !contact && (!tracking || elapsed-previous_frame>50) && !conserving && (turn<2 || (int)get(0x646fc)<250000) &&
       ((fore>=26 && aft>=26) || recovery_clear()) && !invalid && (!held||held==66||held==113||held==114))boost(true);
    if(delay_frames){delay_frames--;return;}
    if(diverted){hunt(dest,fuel);return;}
    bool steering=state==APPROACH && (front==4 ?
        contact && tracking_pulse() && held>=112 : held==112 || (contact && brake_frames && held==113));
    if(held && !steering)return;
    if(state>=READY && state<=LAUNCH && flight){stop("Unexpected launch");return;}
    unsigned cargo=get(0x6539c),food=get(0x65350),computers=get(0x6536c);
    if(invalid||cargo>20||food>20||computers>20){stop("Cargo unavailable");return;}
    if(state==BUY && !cargo && fuel==70 && !selected && jameson() && plan_upgrade(cash,here))return;
    if(state==BUY && autosave && legs>last_save && !cargo && fuel==70){
        if(!hw->writable||!jameson()){stop("Check commander");return;}
        manual_save=false;last_save=legs;saved_cash=cash;saved_system=here;retries=0;begin_save();return;
    }
    switch(state){
    case READY:
        if(flight){stop("Start docked");break;}
        fuel_retry=false;selected=0;phase(MARKET,0);tap(3,5,(legs||resumed_pilot)?55:23);break;
    case MARKET: case SELL:
        if(food||computers){
            if(at(food?210:45,food?36:92)){state=SELL;if(!selected){selected=1;tap(112,4,14);}else tap(113,4,9);}
        }else if(fuel<70){phase(EQUIP,0);tap(4,5,22);}
        else phase(BUY,0);
        break;
    case EQUIP:
        if(at(210,36)){phase(FUEL,0);tap(114,5,28);}
        break;
    case FUEL:
        if(fuel<70){
            // If the market consumed the fuel click, clear only recognised
            // trade cargo through the usual sell path and retry once.
            if(flight||invalid||!can_retry_fuel(cargo,food,computers)){stop("Refuel failed");break;}
            fuel_retry=true;selected=0;phase(MARKET,0);tap(3,8,100);break;
        }
        selected=0;phase(BUY,0);tap(3,5,48);break;
    case UPGRADE:buy_upgrade(cash);break;
    case BUY:{
        if(!cargo&&!selected&&here==1&&front==13){
            if(cash<1600)trading=true;
            else if(cash>=4000)trading=false;
        }
        if(target(here)>2||here>2){
            phase(CHART,0);tap(6,5,23);break;
        }
        unsigned price=get(0x6551c+(here==1?0:28)),stock=get(0x65560+(here==1?0:28));
        if(invalid||!price||price>10000){stop("Bad quote");break;}
        if(cargo<20&&stock&&cash>=price){
            if(at(here==1&&!legs&&!resumed_pilot?210:45,here==1?36:92)){if((here==2||legs||resumed_pilot)&&!selected){selected=1;tap(112,4,14);}else tap(114,4,9);}
        }else if(!cargo)stop("Insufficient trading funds");
        else {phase(CHART,0);tap(6,5,23);}
        break;}
    case CHART:{
        int to=target(here);
        if(at(160+4*(systems[to].x-systems[here].x),94+2*(systems[to].y-systems[here].y))){
            phase(VERIFY,0);tap(112,5,23);
        }
        break;}
    case VERIFY:
        if(dest!=target(here)||get(0x65288)>fuel||invalid){stop("Check destination");break;}
        if(here==4&&!route&&front==13&&strategy!=RAID){
            route=dest;round_start=frames;round_score=score;
        }
        select_tactic(dest,score,retries!=0);
        arrived=dest;phase(LAUNCH,0);tap(8,5,23);break;
    case LAUNCH:
#ifdef PATROL_LAB
        // Optional second launch offset for paired cold-start comparisons.
        // Keep the normal recovery timing after a death.
        if(legs==1&&!retries)retry_delay=return_delay;
#endif
        begin_departure();phase(HYPER,0);tap(1,5,168+retry_delay);retry_delay=0;break;
    // Diso to Riedquat leaves 3.6 LY. Recheck the actual chart
    // selection and fuel before using H from the forward view.
    case RETURN_CHART:
        if(!flight||here!=4||fuel!=36){stop("Return state changed");break;}
        if(at(160+4*(systems[6].x-systems[4].x),94+2*(systems[6].y-systems[4].y))){
            phase(RETURN_CHECK,0);tap(112,5,23);
        }
        break;
    case RETURN_CHECK:
        if(!flight||!return_course(here,dest,fuel,get(0x65288))||invalid){
            stop("Check Diso return");break;
        }
        arrived=6;phase(HYPER,0);tap(1,6,35);break;
    case HYPER:
        if(!flight||dest!=arrived){stop("Launch failed");break;}
        if(fuel!=70&&(!return_course(here,dest,fuel,get(0x65288))||invalid)){
            stop("Check jump fuel");break;
        }
        phase(TRANSIT,0);tap(65,5,25);break;
    case TRANSIT:
        if(here==arrived && flight){
            int x=(int)get(0x646f4);
            if(!invalid && (x || get(0x646f8))){
                if(here==6&&fuel==2)returns++;
                reset_pursuit();reset_break();fast_final=fast_approach||strategy==RAID;
                short_course=front==13&&(quick||strategy==RAID)&&intercept_ready();
                retreat=retry_final=approach_hit=rejoining=false;last_damage=elapsed;side=x>0;angle_wait=turn=braked=0;phase(APPROACH,settle_frames()+variation);
            }
        }else if(age>2700)stop("Jump failed");
        else if(age>=950 && flight && dest==arrived && (fuel==70||(fuel==36&&dest==6)))tap(65,8,470);
        break;
    case APPROACH:
        if(!flight&&turn==2){legs++;variation=0;phase(READY,65);break;}
        if(!flight||here!=arrived){stop("Lost course");break;}
        if(combat_window() && (contact||get(0x5a938)<24||get(0x5a934)<24) && defend()){if(boost)boost(false);break;}
        contact=0;intercept_sample.ship=0;pass_ship=0;
        if(strategy==RAID&&front==13&&ecm&&energy&&here==4&&fuel==36&&cash>=1600&&
           !turn&&!held&&age>=1800&&bank>50){
            phase(RETURN_CHART,0);tap(6,5,30);break;
        }
        if(brake_frames && !turn && !held){restore_throttle();return;}
        guide();
        if(boost && (invalid || retreat || ((fore<26 || aft<26) && !recovery_clear())))boost(false);
        break;
    default:break;
    }
}
#include "docking_music.inc"
static bool same(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static bool cmd(const char *s,char *reply,uint32_t n){
    if(n<3)return false;
    invalid=false;
    if(same(s,"tune")){
        if(!a3000_has_notes(hw))return false;
        silence_score();dock_tune=dock_tune==CAUTION?DANUBE:dock_tune==DANUBE?LIGHTS:CAUTION;
    }else if(same(s,"music") || same(s,"level")){
        if(!a3000_has_notes(hw))return false;
        silence_score();
        if(same(s,"music"))music_volume=music_volume?0:50;
        else music_volume=music_volume>=100?25:music_volume+25;
    }else if(same(s,"boost")||same(s,"pace")){
        if(!boost)return false;
        auto_turbo=same(s,"boost");
        if(!auto_turbo)boost(false);
    }else if(same(s,"newpass")||same(s,"keepcourse")){
        if(!master_flight||saving_step||state==APPROACH||witch||held)return false;
        change_angle=same(s,"newpass");
        reset_pursuit();
    }else if(same(s,"masterflight")||same(s,"normalflight")){
        if(saving_step||state==APPROACH||witch||held)return false;
        master_flight=same(s,"masterflight");
        reset_pursuit();
    }else if(same(s,"quick")||same(s,"standard")){
        if(saving_step||strategy==RAID)return false;
        fast_approach=quick=same(s,"quick");
    }else if(same(s,"scout")||same(s,"efficient")||same(s,"curious")||same(s,"raid")){
        if(saving_step||state==CHART||state==VERIFY||state==RETURN_CHART||state==RETURN_CHECK)return false;
        if(same(s,"raid")){
            if(!instruments||front!=13||!ecm||!energy)return false;
            route=0;strategy=RAID;
        }else strategy=same(s,"scout")?SCOUT:same(s,"efficient")?EFFICIENT:CURIOUS;
    }else if(same(s,"focus")||same(s,"lead1")||same(s,"lead")||same(s,"wide")||same(s,"pursuit")||same(s,"hunter")||same(s,"marksman")||same(s,"intercept")||same(s,"adaptive")||same(s,"hybrid")||same(s,"guard")||same(s,"gunner")||same(s,"neural")||same(s,"predict")||same(s,"classic")){
        reset_break();tracking=0;
        adaptive=same(s,"adaptive");learning=0;
        pursuit=same(s,"focus")?FOCUS:same(s,"lead1")?LEAD1:same(s,"lead")?LEAD:same(s,"wide")?WIDE:same(s,"hunter")?HUNTER:same(s,"pursuit")?PURSUIT:NO_PURSUIT;
        marksman=pursuit!=NO_PURSUIT||same(s,"marksman");
        intercept=marksman||same(s,"intercept");
        classic=intercept||adaptive||same(s,"classic")||same(s,"hybrid");
        guard=adaptive||same(s,"guard")||same(s,"hybrid");
        gunner=(!classic&&guard)||same(s,"gunner");
        neural=gunner||same(s,"neural");
    }else if(same(s,"patrol")){
        if(!instruments||front!=13||saving_step||state==CHART||state==VERIFY||state==RETURN_CHART||state==RETURN_CHECK)return false;
        strategy=FIXED;patrol=patrol==1?5:patrol==5?7:1;
    }else if(same(s,"save")){
        if(!hw->writable||!hw->save_window||held||saving_step||!result||result==waiting||get(0x65910)||!jameson()||invalid)return false;
        manual_save=true;saved_cash=get(0x6534c);saved_system=system_id(0x65258);begin_save();
    }else if(same(s,"stop")){loading_jameson=false;stop("Manual");}
    else if(same(s,"start")){
        if(!result||result==waiting||(state!=HALT&&state!=IDLE)||held||saving_step||
           !hw->writable||get(0x65910)||!system_id(0x65258)||!jameson()||invalid)return false;
        if(!instruments)return false;
        loading_jameson=false;started=true;frames=0;initial_score=banked=score;route=0;learning=0;witch=false;
        tracking=contact=0;conserving=false;reset_break();
        resumed_pilot=true;last_save=legs;retries=0;saved_cash=0;unstable=0;
        if(hw->disc_crc!=0x156d7bd6 && !get(0x6539c) && get(0x65394)==70){
            saved_cash=get(0x6534c);saved_system=system_id(0x65258);remember_gear();
            if(invalid)return false;
        }
        manual=false;reason=0;phase(READY,0);
    }else return false;
    reply[0]='O';reply[1]='K';reply[2]=0;return true;
}
static char *number(char *p,unsigned v){
    char digits[10];unsigned i=0;
    do{digits[i++]='0'+v%10;v/=10;}while(v);
    while(i)*p++=digits[--i];
    return p;
}
static const char *status(void){
    char *p=append(report,"{\"title\":\"Elite Agent\",\"fields\":[[\"Pilot\",\"");
    p=append(p,loading_jameson&&saving_step?"Loading Jameson":saving_step>=10?"Reloading":saving_step?"Saving":reason?reason:witch?"Witchspace":yielding_exit?"Avoiding exit traffic":(state==APPROACH && retreat)?"Going around":lane_side?"Yielding":task[state]);
    p=append(p,"\"],[\"Legs\",\"");
    p=number(p,legs);
    p=number(append(p,"\"],[\"Traffic yields\",\""),yields);
    if(a3000_has_notes(hw))p=append(p,dock_tune==CAUTION?"\"],[\"Tune\",\"No Time for Caution":dock_tune==LIGHTS?"\"],[\"Tune\",\"Station Lights":"\"],[\"Tune\",\"Blue Danube");
    if(a3000_has_notes(hw))p=number(append(p,"\"],[\"Docking music %\",\""),music_volume);
    if(aborts)p=number(append(p,"\"],[\"Docking aborts\",\""),aborts);
    if(exit_yields)p=number(append(p,"\"],[\"Departure yields\",\""),exit_yields);
    if(master_flight && front==4){
        p=append(p,retries?"\"],[\"Pulse flight\",\"Standard retry":"\"],[\"Pulse flight\",\"Master + lead");
        if(change_angle)p=number(append(p,"\"],[\"New attack runs\",\""),new_passes);
        p=number(append(p,"\"],[\"Chases abandoned\",\""),chase_exits);
    }
    if(master_flight){
        p=number(append(p,"\"],[\"Combat brakes / breaks\",\""),brake_count);
        p=number(append(p," / "),breakaways);
        p=number(append(p,"\"],[\"Reacquisitions\",\""),returns_to_target);
    }
    if(master_flight)p=number(append(p,"\"],[\"Rear evasions\",\""),rear_count);
    if(boost)p=append(p,auto_turbo?(boosting()?"\"],[\"Turbo\",\"Active":"\"],[\"Turbo\",\"Armed"):"\"],[\"Turbo\",\"Off");
    p=number(append(p,"\"],[\"Saves\",\""),hw->save_seq);
    p=number(append(p,"\"],[\"Shots attempted\",\""),shots);
    p=append(p,"\"]");
    p=number(append(p,",[\"ECM attempts\",\""),ecm_uses);
    p=append(p,"\"]");
    if(instruments){
        if(front==13){
            p=append(append(p,",[\"Patrol from Riedquat\",\""),systems[route?route:choose()].name);
            p=append(p,"\"]");
        }
        unsigned n=grade(score);
        p=append(append(p,",[\"Rating\",\""),grades[n].name);
        p=number(append(p,"\"],[\"Combat score\",\""),score);
        if(n+1<sizeof grades/sizeof *grades)
            p=number(append(p,"\"],[\"Next rank in\",\""),grades[n+1].minimum-score);
        p=append(append(p,"\"],[\"Front laser\",\""),front==4?"Pulse":front==5?"Beam":front==13?"Military":"Other");
        p=append(append(p,"\"],[\"ECM\",\""),ecm?"Fitted":"None");
        p=append(append(p,"\"],[\"Energy unit\",\""),energy?"Fitted":"None");
        p=append(append(p,"\"],[\"Mission 47\",\""),mission_stage(mission47));
        p=append(append(p,"\"],[\"Missile AutoLock\",\""),autolock==1?"Fitted":autolock?"Unknown":"None");
        p=append(p,"\"]");
    }
    if(result && result!=waiting){
        const char *s=result;while(*s&&*s!='[')s++;
        if(*s){p=append(append(p,","),s+1);p-=2;}
    }
    unsigned gain=banked>=initial_score?banked-initial_score:0;
    unsigned seconds=frames/50,rate=rate100(gain,frames);
    p=append(append(p,",[\"Strategy\",\""),strategy==SCOUT?"Scout":strategy==RAID?"Diso raid":strategy==CURIOUS?"Curious":strategy==FIXED?"Fixed":"Efficient");
    p=append(append(p,"\"],[\"Combat pilot\",\""),pursuit==FOCUS?"Focus":pursuit==LEAD1?"Lead1":pursuit==LEAD?"Lead":pursuit==WIDE?"Wide":pursuit==HUNTER?"Hunter":pursuit==PURSUIT?"Pursuit":marksman?"Marksman":intercept?"Intercept":adaptive?"Adaptive":classic?(guard?"Hybrid":"Classic"):guard?"Guard":gunner?"Gunner":neural?"Neural":"Predictive");
    if(adaptive)p=append(append(p,"\"],[\"Active tactic\",\""),guard?"Hybrid":"Classic");
    p=number(append(p,"\"],[\"Diso returns\",\""),returns);
    p=append(append(p,"\"],[\"Approach\",\""),(state==APPROACH?fast_final:fast_approach||strategy==RAID)?"Fast":"Standard");
    p=number(append(p,"\"],[\"Banked score\",\""),banked);
    p=number(append(p,"\"],[\"Session gain\",\""),gain);
    p=number(append(p,"\"],[\"Emulated time\",\""),seconds/3600);
    *p++=':';
    if(seconds%3600<600)*p++='0';
    p=number(p,seconds/60%60);*p++=':';
    if(seconds%60<10)*p++='0';
    p=number(p,seconds%60);
    p=number(append(p,"\"],[\"Banked points/h\",\""),rate/100);
    *p++='.';if(rate%100<10)*p++='0';
    p=number(p,rate%100);
    p=number(append(p,"\"],[\"Deaths / reloads\",\""),deaths);
    p=number(append(p," / "),reloads);
    p=number(append(p,"\"],[\"Witchspace visits / points on exit\",\""),diversions);
    p=number(append(p," / "),witch_gain);
    if(instruments&&(state==APPROACH||witch)){
        p=number(append(p,"\"],[\"Energy / front / rear\",\""),bank);
        p=number(append(p," / "),fore);p=number(append(p," / "),aft);
        if(guard&&breaking&&elapsed-exposed_at<45&&contact)p=append(p," evading");
        else if(conserving&&!classic)p=append(p," conserving");
    }
    if(!classic){
        p=number(append(p,"\"],[\"Evasive actions\",\""),low_frames);
    }
    if(instruments&&front==13)for(unsigned i=0;i<NROUTES;i++){
        struct Route *r=routes+i;
        p=append(append(p,"\"],[\""),systems[r->id].name);
        p=number(append(p," round trips / points\",\""),r->visits);
        p=number(append(p," / "),r->points);
    }
    p=number(append(p,"\"]],\"progress\":{\"label\":\"Elite • banked combat points\",\"max\":9800,\"value\":"),banked);
    p=append(p,"},\"actions\":["
        "{\"label\":\"Efficient\",\"cmd\":\"efficient\"},{\"label\":\"Curious\",\"cmd\":\"curious\"},"
        "{\"label\":\"Classic\",\"cmd\":\"classic\"},{\"label\":\"Predictive\",\"cmd\":\"predict\"},"
        "{\"label\":\"Neural\",\"cmd\":\"neural\"},{\"label\":\"Gunner\",\"cmd\":\"gunner\"},{\"label\":\"Guard\",\"cmd\":\"guard\"},{\"label\":\"Hybrid\",\"cmd\":\"hybrid\"},{\"label\":\"Adaptive\",\"cmd\":\"adaptive\"},{\"label\":\"Scout\",\"cmd\":\"scout\"},{\"label\":\"Intercept\",\"cmd\":\"intercept\"},{\"label\":\"Marksman\",\"cmd\":\"marksman\"},{\"label\":\"Pursuit\",\"cmd\":\"pursuit\"},{\"label\":\"Hunter\",\"cmd\":\"hunter\"},{\"label\":\"Wide\",\"cmd\":\"wide\"},{\"label\":\"Lead\",\"cmd\":\"lead\"},{\"label\":\"Lead1\",\"cmd\":\"lead1\"},{\"label\":\"Focus\",\"cmd\":\"focus\"},");
    if(instruments&&front==13&&ecm&&energy)p=append(p,"{\"label\":\"Diso raid\",\"cmd\":\"raid\"},");
    if(strategy!=RAID)p=append(p,fast_approach?"{\"label\":\"Standard approach\",\"cmd\":\"standard\"},":"{\"label\":\"Fast approach\",\"cmd\":\"quick\"},");
    if(instruments&&front==13)p=append(p,"{\"label\":\"Cycle patrol\",\"cmd\":\"patrol\"},");
    if((front==4 || master_flight) && state!=APPROACH && !saving_step && !witch && !held){
        if(master_flight)p=append(p,change_angle?"{\"label\":\"Lead only\",\"cmd\":\"keepcourse\"},":"{\"label\":\"Try new angle\",\"cmd\":\"newpass\"},");
        p=append(p,master_flight?"{\"label\":\"Standard flight\",\"cmd\":\"normalflight\"},":"{\"label\":\"Master flight (test)\",\"cmd\":\"masterflight\"},");
    }
    if(a3000_has_notes(hw)){
        p=append(p,dock_tune==LIGHTS?"{\"label\":\"Use No Time for Caution\",\"cmd\":\"tune\"},":dock_tune==CAUTION?"{\"label\":\"Use Blue Danube\",\"cmd\":\"tune\"},":"{\"label\":\"Use Station Lights\",\"cmd\":\"tune\"},");
        p=append(p,music_volume?"{\"label\":\"Music off\",\"cmd\":\"music\"},":"{\"label\":\"Music on\",\"cmd\":\"music\"},");
        if(music_volume)p=append(p,"{\"label\":\"Cycle music volume\",\"cmd\":\"level\"},");
    }
    if(boost)p=append(p,auto_turbo?"{\"label\":\"Disable auto turbo\",\"cmd\":\"pace\"},":"{\"label\":\"Enable auto turbo\",\"cmd\":\"boost\"},");
    *append(p,"{\"label\":\"Start\",\"cmd\":\"start\"},{\"label\":\"Save\",\"cmd\":\"save\"},{\"label\":\"Stop\",\"cmd\":\"stop\"}]}")=0;
    return report;
}
static bool init(const struct app_api *api){
    if(!init_monitor(api))return false;
    music_clock=api->time_us;
    boost=api->turbo_get?api->turbo_set:0;
    boosting=api->turbo_get;
#ifdef R39W_FLIGHT_TEST
    master_flight=true;
    change_angle=true;
    auto_turbo=boost!=0;
#endif
    hw=(const Arc*)api->io;
    return hw->mouse&&hw->button&&hw->base.key&&hw->save_window;
}
#ifdef ARC_SPLASH
extern const struct machine_boot_image elite_splash;
static const struct machine_boot_image *pilot_splash(void){return &elite_splash;}
#else
#define pilot_splash NULL
#endif
APP_HEADER(.boot_image=pilot_splash,.machine=MACHINE_MODEL_A3000,.name="elite-agent",.version="bbc-auto-20261215",
           .stack_size=1024,.init=init,.frame=pilot_frame,.command=cmd,.program_json=status);
