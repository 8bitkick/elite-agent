// SPDX-License-Identifier: GPL-3.0-only
// Estimate the point of closest approach in world axes, independent of roll.
// Units are ship-list coordinates, time in guest frames.
struct PursuitSample { unsigned ship,tick; int r[3]; };
enum { LOOKAHEAD=24, CLEARANCE=280, BREAK_FRAMES=12, BRAKE_FRAMES=8 };
static unsigned brake_frames,breakaways,brake_count,turn_until;
static int escape_pitch;
static bool predict_pass(const int r[3],const int prev[3],unsigned dt,int q[3],int horizon){
    if(!dt || dt>10)return false;
    int dot=0,vv=0,v[3];
    for(int i=0;i<3;i++){
        if(r[i]< -4000||r[i]>4000||prev[i]< -5000||prev[i]>5000)return false;
        v[i]=r[i]-prev[i];
        if(mag(v[i])>800)return false;
        dot+=r[i]*v[i];vv+=v[i]*v[i];
    }
    if(dot>=0 || -dot*(int)dt>vv*horizon)return false;
    // Q5 time in sample intervals. The bounds above keep products in int32.
    int time_q5=(-dot*32)/vv;
    int miss=0;
    for(int i=0;i<3;i++){
        q[i]=r[i]+v[i]*time_q5/32;
        if(mag(q[i])>=CLEARANCE)return false;
        miss+=q[i]*q[i];
    }
    return miss<CLEARANCE*CLEARANCE;
}
static inline bool closing_pass(const int r[3],const int prev[3],unsigned dt,int q[3]){
    return predict_pass(r,prev,dt,q,LOOKAHEAD);
}
static struct PursuitSample nearby[8];
static unsigned next_slot;
static struct PursuitSample intercept_sample;
// Predict two motion updates (four guest frames). Differencing relative
// world positions before projection keeps our own roll out of the lead.
static void intercept_aim(const struct Bearing *s,unsigned ship,unsigned now,
                          bool locked,int forward,int *x,int *y){
    struct PursuitSample *old=&intercept_sample;
    unsigned dt=now-old->tick;
    bool fresh=ship && ship==old->ship && dt>=2 && dt<=6;
    int change[3];
    for(int i=0;i<3;i++){
        change[i]=s->relative[i]-old->r[i];
        old->r[i]=s->relative[i];
        if(mag(change[i])>800)fresh=false;
    }
    old->ship=ship;old->tick=now;
    if(!fresh || locked || forward<=0)return;
    int limit=forward/12+8;
    for(int j=0;j<2;j++){
        // project_ship bounds each axis component to +/-34000.
        int n=0;
        for(int i=0;i<3;i++)n+=s->axes[j][i]*change[i];
        int lead=(n/32768)*4/(int)dt;
        if(lead>limit)lead=limit;
        if(lead< -limit)lead=-limit;
        if(j)*y+=lead;else *x+=lead;
    }
}
// Range squared stays independent of our roll and pitch. At most
// 3 * 16000^2 in world coordinates, with room for attitude rounding.
static unsigned quarry,last_lock,last_range,range2,ignored;
static bool not_closing;
static unsigned chase_exits;
static unsigned pass_ship,pass_health,pass_start,pass_until,new_passes;
static int pass_pitch;
static bool rear_seen,rear_returned;
static unsigned throttle_target,throttle_tick,throttle_d2,returns_to_target;
static unsigned rear_start,rear_count,previous_hit,first_hit,hit_count;
static void reset_pursuit(void){
    throttle_target=0;rear_returned=rear_seen=false;rear_start=elapsed-50;hit_count=0;
    pass_ship=0;
    intercept_sample.ship=0;
    quarry=ignored=0;not_closing=false;
    brake_frames=next_slot=0;
    turn_until=elapsed;
    for(unsigned i=0;i<8;i++)nearby[i].ship=0;
}
static bool breaking_off(void){return (int)(turn_until-elapsed)>0;}
static bool projected_conflict(bool departure,int *pitch){
    // Keep the eight most recently acquired tracks. Match on type and
    // object address, never on list order. Compare all projected misses.
    unsigned node=get(0x5adcc),best=CLEARANCE*CLEARANCE;
    int player[3],miss[3]={0};
    for(int k=0;k<3;k++)player[k]=(int)get(0x69560+72+16*k);
    for(unsigned i=0;i<32 && node;i++){
        if(node<0x6a000||node>0x7fff4||(node&3)||invalid)return false;
        unsigned p=get(node+8);node=get(node);
        if(p<0x6a000||p>0x7ff00||(p&3)||p==0x69560)continue;
        unsigned type=get(p+108);
        if(!type || type>=49)continue;
        int r[3],q[3],k;
        for(k=0;k<3;k++){
            r[k]=(int)(get(p+72+16*k)-(unsigned)player[k]);
            if(r[k]< -3000||r[k]>3000)break;
        }
        if(k<3)continue;
        unsigned id=p|(type<<20);
        struct PursuitSample *s=0;
        for(k=0;k<8;k++)if(nearby[k].ship==id){s=&nearby[k];break;}
        if(!s)s=&nearby[next_slot++&7];
        else if(predict_pass(r,s->r,elapsed-s->tick,q,departure?60:LOOKAHEAD)){
            unsigned d=q[0]*q[0]+q[1]*q[1]+q[2]*q[2];
            if(d<best){
                best=d;
                for(k=0;k<3;k++)miss[k]=q[k];
            }
        }
        s->ship=id;s->tick=elapsed;
        for(k=0;k<3;k++)s->r[k]=r[k];
    }
    if(invalid||best>=CLEARANCE*CLEARANCE)return false;
    int up=0;
    for(int i=0;i<3;i++){
        int basis=(int)get(0x69560+76+4*i);
        if(invalid||basis< -34000||basis>34000)return false;
        up+=basis*miss[i];
    }
    // Row 1 of the player attitude matrix gives the vertical miss.
    *pitch=up>0?-60:60;
    return true;
}
static bool collision_turn(void){
    if(breaking_off()){
        if(!(elapsed%3))hw->mouse(0,escape_pitch);
        return true;
    }
    if(elapsed%4)return false;
    if(!projected_conflict(false,&escape_pitch))return false;
    turn_until=elapsed+BREAK_FRAMES;
    breakaways++;
    hw->mouse(0,escape_pitch);
    return true;
}

// Mouse-button throttle is relative. Restore the same number of frames
// after opening range or losing contact. Hysteresis prevents rapid cycling.
static bool restore_throttle(void){
    if(!brake_frames || held || invalid)return false;
    tap(114,brake_frames,0);
    if(held!=114)return false;
    brake_frames=0;
    return true;
}
// Use change in squared distance over a short sample window. Ignore old
// samples after an evasive turn, a target swap or a long gap between reads.
static unsigned requested_brake(unsigned id,unsigned d2,int forward,int off,bool locked){
    unsigned dt=elapsed-throttle_tick;
    bool same_target=id && id==throttle_target && dt<=18;
    bool opening=same_target && dt>=2 && d2>throttle_d2+throttle_d2/32;
    bool closing=same_target && dt>=2 && d2+d2/32<throttle_d2;
    if(!same_target || dt>=2){
        throttle_target=id;throttle_tick=elapsed;throttle_d2=d2;
    }
    bool wide=forward<=0 || off>forward/4;
    int range=off+mag(forward);
    if(range>5500 || (opening && !wide && forward>3900))return 0;
    if(!locked && wide && d2<1200u*1200u && closing)return 12;
    if(!locked && wide && d2<2200u*2200u)return 10;
    if(range<3900 || (wide && range<4900))return BRAKE_FRAMES;
    return brake_frames;
}
static void combat_throttle(unsigned id,unsigned d2,int forward,int off,bool locked){
    if(invalid || !id)return;
    unsigned want=requested_brake(id,d2,forward,off,locked);
    if(held)return;
    if(!want){restore_throttle();return;}
    if(want<=brake_frames)return;
    tap(113,want-brake_frames,0);
    if(held==113){brake_frames=want;brake_count++;}
}

// Guest time at 50 Hz. Leave collision avoidance in charge of close passes.
static bool pursue_pulse(unsigned id,unsigned d2,bool lock,bool full_shields,
                         int forward,int off,int range){
    if(id==ignored)return false;
    if(id!=quarry){
        quarry=id;last_lock=last_range=elapsed;
        range2=d2;not_closing=false;
    }
    if(lock)last_lock=elapsed;
    if(elapsed-last_range>=25){
        // Less than 1/32 reduction in squared range over half a second.
        not_closing=d2>=range2-range2/32;
        range2=d2;last_range=elapsed;
    }
    unsigned unlocked=elapsed-last_lock;
    if(full_shields && unlocked>=500 && !held){
        ignored=id;quarry=0;chase_exits++;
        return false; // The approach controller restores throttle and course.
    }
    // Undo only our own braking. Hold cruise until the sight or range changes.
    if(full_shields && forward>3900 && off<forward/2 && unlocked>=175 &&
       (not_closing || !brake_frames))restore_throttle();
    else combat_throttle(id,d2,forward,off,lock);
    return true;
}

// A brief change in attack angle after eight seconds without progress.
static bool change_pass(unsigned id,unsigned hp,bool locked,int b,unsigned d2){
    if(pass_ship!=id || hp<pass_health){
        pass_ship=id;pass_start=pass_until=elapsed;
    }
    pass_health=hp;
    if(elapsed-pass_start>=400 && !locked && !held && bank>=64 && d2>600u*600u){
        pass_start=elapsed;pass_until=elapsed+10;
        pass_pitch=b>=0?-42:42;
        new_passes++;
    }
    return (int)(pass_until-elapsed)>0;
}
// Ignore the first reading, simultaneous front damage and large impacts.
// Once aft is empty, infer rear fire from small energy losses only while
// the front shield is intact. The first hit starts a sliding 36-frame window.
static bool rear_pressure(unsigned f,unsigned a,unsigned energy_before){
    bool valid=rear_seen;
    rear_seen=true;
    if(!valid || f>fore || (a>aft && a-aft>4))return false;
    bool exposed=!aft && fore && energy_before>bank && energy_before-bank<=12;
    if(a<=aft && !exposed)return false;
    bool sustained=(hit_count>=2 && elapsed-first_hit<=36) ||
                   (exposed && hit_count && elapsed-previous_hit<=36);
    first_hit=previous_hit;previous_hit=elapsed;
    if(hit_count<2)hit_count++;
    return sustained && aft<=12;
}
// Navigation can still be waiting for a jump or waypoint update. Clear
// only an idle wait. Leave the button release timer and throttle alone.
static bool rear_break(bool hit){
    unsigned since=elapsed-rear_start;
    if(hit && since>=50){
        rear_returned=false;rear_start=elapsed;since=0;rear_count++;
        if(!held)delay_frames=0;
    }
    return since<30;
}
static bool rear_turn(bool hit){
    if(!rear_break(hit)||rear_returned)return false;
    unsigned since=elapsed-rear_start;
    // Once clear of the initial burst, hand steering back to the live
    // attacker. Never point at an unverified ship or override docking.
    if(!turn && since>=18 && !witch){
        unsigned attacker=get(0x695f4);
        int view[3];
        if(!invalid && attacker && position(attacker,view) && !invalid){
            contact=attacker;returns_to_target++;
            if(!held)delay_frames=0;
            rear_returned=true;
            return false;
        }
    }
    if(!turn && !witch && !held && brake_frames<10 && since<6){
        tap(113,10-brake_frames,0);
        if(held==113){brake_frames=10;brake_count++;}
    }
    // Roll briefly then pitch for the rest of the 0.6 s manoeuvre.
    if(since%3==0)hw->mouse(since<6?(rear_count&1?36:-36):0,60);
    return true;
}
