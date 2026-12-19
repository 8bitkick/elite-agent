// SPDX-License-Identifier: GPL-3.0-only
// Inputs and hidden activations in Q5. Rows are weights followed by bias.
// Hidden features shared by pitch gain, roll gain, lead and burst heads.
static bool neural,gunner,classic=true;
static int weights[]={
#include "weights.inc"
};
// Gunner uses the same hidden features as Neural. Only the burst
// head is active. The lead bias cancels the two-frame prediction.
static const int gun_heads[]={
    0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,
    0,0,0,0,0,0,-16,
    0,0,0,0,-15,10,0
};
static int clip(int n,int lo,int hi){return n<lo?lo:n>hi?hi:n;}
static void network(const int *v,int *out){
    int h[6];const int *w=weights;
    for(int i=0;i<10;i++){
        if(i==6&&gunner)w=gun_heads;
        int sum=0;
        for(int j=0;j<6;j++)sum+=(*w++)*(i<6?v[j]:h[j]);
        int a=sum/32+*w++;
        if(i<6)h[i]=clip(a,0,64);
        else out[i-6]=clip(a,-32,32);
    }
}
static unsigned tracking,previous_frame,low_frames;
static int previous_view[3];
static bool conserving;
static void predict(int *v,bool locked,int *pitch,int *roll,unsigned *burst){
    unsigned dt=elapsed-previous_frame;
    int dx=0,dy=0,dz=0;
    if(tracking==contact&&dt&&dt<=6){
        dx=(v[0]-previous_view[0])/(int)dt;
        dy=(v[1]-previous_view[1])/(int)dt;
        dz=(v[2]-previous_view[2])/(int)dt;
    }
    for(int i=0;i<3;i++)previous_view[i]=v[i];
    tracking=contact;previous_frame=elapsed;
    int lead=2;
    if(neural){
        int in[]={clip(mag(v[0])/16,0,32),clip(mag(v[1])/16,0,32),
            clip(v[2]/64,-32,32),clip(-dz,-32,32),clip((104-(int)bank)/3,0,32),locked?32:0};
        int out[4];network(in,out);
        *pitch+=out[0];*roll+=out[1];lead=clip(2+out[2]/8,0,5);
        *burst=clip((int)*burst+out[3]/5,3,14);
    }
    // Bound apparent motion during own rolls and close passes.
    if(!locked&&v[2]>60){
        int cap=8+v[2]/50;
        v[0]+=clip(dx*lead,-cap,cap);v[1]+=clip(dy*lead,-cap,cap);
    }
    if(bank<54||fore+aft<14)*burst=3;
}
