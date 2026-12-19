// SPDX-License-Identifier: GPL-3.0-only
// Docking score. The sequencer runs on host time, independent of game speed.
static unsigned music_volume=50,beat,beat_time,cadence_time;
static bool scoring,cadence;
static enum { CAUTION, DANUBE, LIGHTS } dock_tune;
static uint32_t (*music_clock)(void);
static void silence_score(void){
    if((scoring||cadence) && a3000_has_notes(hw))
        for(unsigned v=0;v<3;v++)hw->note(v,0,0,0);
    scoring=cadence=false;
}
static void pipe_note(unsigned v,unsigned hz,unsigned ms,unsigned gain){
    hw->note(v,hz,ms,gain*music_volume/100);
}
// Strauss II, Op. 314. Short D-major waltz for three independent pipes.
// The sustained rising arpeggios alternate with short high answers.
static void danube(unsigned tick,bool aligned){
    static const unsigned short phrase[8][4]={
        {294,370,440,880},{294,370,440,740},
        {294,370,440,880},{294,370,440,740},
        {277,330,494,988},{277,330,494,784},
        {277,330,494,988},{277,330,440,880}
    };
    unsigned n=(tick/12)%8,t=tick%12;
    const unsigned short *melody=phrase[n];
    unsigned root=n<4?147:110,third=n<4?370:277,fifth=n<4?440:330;
    if(t%3==0)pipe_note(0,t==6?fifth/2:root,275,aligned?70:52);
    else pipe_note(1,t%3==1?third:fifth,144,aligned?49:34);
    if(t<3)pipe_note(2,melody[t],t==2?1250:300,86);
    else if(t==7 || t==8 || t==10 || t==11)
        pipe_note(2,melody[3],155,t<9?69:57);
}
static void caution(unsigned k){
    // Three pipes, E pedal, changing bass and upper suspensions.
    static const unsigned root[]={175,196,220,196};
    static const unsigned third[]={440,494,523,494};
    static const unsigned fifth[]={523,587,659,587};
    static const unsigned figures[][8]={
       {659,698,659,523,659,698,880,698},
       {659,784,659,587,659,784,988,784},
       {659,880,659,523,659,880,1047,880},
       {659,784,659,494,587,659,784,659}};
    unsigned bar=k/16,p=k%16,b=bar%4,part=bar/4;
    if(k==256){
        pipe_note(0,220,1940,88);pipe_note(1,523,1830,72);pipe_note(2,659,2010,86);return;
    }
    if(k>256)return;
    if(!p)pipe_note(0,root[b],1920,65+part*10);
    if(p==8 && part>=2)pipe_note(0,root[b],945,94);
    if(part==0){
        if(!(p%4))pipe_note(1,(p%8?fifth[b]:third[b])/2,370,65);
        if(!p)pipe_note(2,659,1420,63);
        if(p==12)pipe_note(2,figures[b][1],425,67);
    }else if(part==1){
        if(!(p%8))pipe_note(1,p?fifth[b]:third[b],916,71);
        if(!(p%2))pipe_note(2,figures[b][p/2],183,76);
    }else{
        if(!(p%4))pipe_note(2,figures[b][(p/4)*2+1],447,part==2?81:96);
        unsigned run[]={330,third[b],fifth[b],659,third[b],fifth[b],659,figures[b][1]};
        pipe_note(1,run[p%8],p%4?78:97,part==2?64:78);
        if(part==3 && p==12)pipe_note(2,b==3?784:third[b]*2,419,100);
    }
}
static void score_tick(bool approach,bool aligned,bool docked,unsigned now){
    static const unsigned short bass[]={147,175,131,165,147,196,175,165};
    static const unsigned short inner[]={220,262,196,247,220,294,262,247};
    static const unsigned short tune[]={
        440,0,523,587, 659,587,523,440, 392,0,523,659, 494,392,330,0,
        440,587,659,698, 784,698,587,494, 523,659,698,880, 784,659,494,554};
    if(!music_volume){silence_score();return;}
    if(docked && scoring){
        scoring=false;cadence=true;cadence_time=now;
        if(dock_tune==CAUTION){caution(256);return;}
        pipe_note(0,147,1150,70);pipe_note(1,370,1120,62);pipe_note(2,587,1030,76);
        return;
    }
    if(cadence && now-cadence_time>=(dock_tune==CAUTION?2100000u:1250000u))cadence=false;
    if(!approach){if(scoring)silence_score();return;}
    if(!scoring){scoring=true;cadence=false;beat=0;beat_time=now;}
    if(dock_tune==CAUTION){
        // Keep the pulse on wall time and repeat the crescendo until docking.
        if(beat && now-beat_time<125000u)return;
        if(beat)beat_time+=125000u;
        if(now-beat_time>=125000u)beat_time=now;
        if(beat==256)beat=128;
        caution(beat++);return;
    }
    if(dock_tune==DANUBE){
        if(beat && now-beat_time<340000u)return;
        if(beat)beat_time+=340000u;
        if(now-beat_time>=340000u)beat_time=now;
        danube(beat++,aligned);return;
    }
    unsigned step=aligned?240000:360000;
    if(beat && now-beat_time<step)return;
    beat_time=now;
    unsigned i=beat++%32;
    if(!(i%4))pipe_note(0,bass[i/4],step*4/1000-65,aligned?76:56);
    if(aligned && !(i%2))pipe_note(1,inner[i/4]*(i%4?2:1),400,56);
    if(tune[i])pipe_note(2,tune[i],step/1000-58,aligned?78:60);
}
static void pilot_frame(const struct machine_hook_io *io){
    unsigned previous=legs;
    fly(io);
    if(!a3000_has_notes(hw))return;
    if(manual || invalid || saving_step || witch || contact || retreat || lane_side ||
       dodging || rejoining || lane_ship || rear_ship || (boosting && boosting()) ||
       (state==APPROACH && elapsed-last_damage<150)){
        silence_score();return;
    }
    bool final=state==APPROACH && turn==2;
    if(!final && !scoring && !cadence)return;
    int z=final?(int)get(0x646fc):0;
    score_tick(!invalid && z>=250000 && z<=262144,z>=252000,legs!=previous,
               music_clock?music_clock():elapsed*20000u);
}
