// Ship list coordinates are one quarter of the cockpit world coordinates.
// The station is at (0,0,65536). Track the nearest candidate twice so
// a stationary entrance never triggers a turn. In Master flight also
// track the closing distance of an overtaking ship independently.
static unsigned lane_ship,lane_kind,lane_z,lane_tick,lane_until,yields;
static int lane_side;
static unsigned dodge_start,dodge_hold;
static bool head_on,dodging,dodge_fast,rejoining;
static int dodge_pitch;
static unsigned rear_ship,rear_kind,rear_gap,rear_tick;
static void rear_sample(unsigned ship,unsigned kind,unsigned gap,int x,int px,unsigned now){
    if(ship && rear_ship==ship && rear_kind==kind && now-rear_tick<=10 &&
       gap<rear_gap && rear_gap-gap<=512){
        if(!lane_side){lane_side=px<x?-1:1;yields++;}
        lane_until=now+50;
    }
    rear_ship=ship;rear_kind=kind;rear_gap=gap;rear_tick=now;
}
static void traffic_reset(void){
    head_on=dodging=dodge_fast=false;
    rear_ship=lane_ship=lane_until=lane_tick=0;lane_side=0;
}
static void traffic_sample(unsigned ship,unsigned kind,unsigned z,int x,int px,unsigned now){
    if(ship && ship==lane_ship && kind==lane_kind && now-lane_tick<=10 &&
       z<lane_z && lane_z-z<=512){
        if(!lane_side){
            lane_side=px<x?-1:1;
            yields++;
        }
        lane_until=now+18;head_on=true;
    }
    lane_ship=ship;lane_kind=kind;lane_z=z;lane_tick=now;
}
static void traffic(void){
    if(dodging)return;
    if(lane_side && (int)(elapsed-lane_until)>=0){lane_side=0;head_on=false;}
    if(elapsed%5)return;
    int px=(int)get(0x646f4)/4,py=(int)get(0x646f8)/4,pz=(int)get(0x646fc)/4;
    if(invalid||pz<54000||pz>=64400||mag(px)>1600||mag(py)>1600){
        traffic_reset();return;
    }
    unsigned node=get(0x5adcc),nearest=0,kind=0;
    unsigned rear=0,gap=2200,rear_type=0;
    int rear_x=0;
    int near_z=65536,near_x=0;
    for(unsigned i=0;i<32&&node;i++){
        if(node<0x6a000||node>0x7fff4||(node&3)||invalid)break;
        unsigned p=get(node+8);
        node=get(node);
        if(p<0x6a000||p>0x7ff00||(p&3))continue;
        unsigned type=get(p+108);
        if(!type||type>=54)continue;
        int z=(int)get(p+104);
        if(z>=near_z || z>pz+5000 || z<pz-2200)continue;
        if(z<=pz && (!master_flight || type>=49))continue;
        int x=(int)get(p+72),y=(int)get(p+88);
        if(x< -400||x>400||y< -400||y>400||mag(x-px)>500||mag(y-py)>500)continue;
        if(z<=pz){
            if((unsigned)(pz-z)<gap){rear=p;gap=pz-z;rear_x=x;rear_type=type;}
            continue;
        }
        nearest=p;near_z=z;near_x=x;kind=type;
    }
    if(invalid)return;
    // Give a head-on approach priority. Do not reverse an established yield.
    if(master_flight)rear_sample(nearest?0:rear,rear_type,gap,rear_x,px,elapsed);
    traffic_sample(nearest,kind,near_z,near_x,px,elapsed);
}
