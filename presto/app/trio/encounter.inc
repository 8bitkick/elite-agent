// SPDX-License-Identifier: GPL-3.0-only
// Replay the earlier wide-cone controls until the first loss. This
// reproduces the timing of a natural diversion from the four-point save.
static bool legacy(void){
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
    if(c>0 && mag(a)+mag(b)<c/(sustained?4:12)+15 && !held){
        tap(112,sustained?14:10,0);shots++;
    }
    if(c>0&&mag(a)+mag(b)<c/95+4){
        delay_frames=1;return true;
    }
    if(mag(a)>mag(b)/5 && mag(a)>c/110){
        x=(a>0?-1:1)*(b<0?-1:1)*(mag(a)>mag(b)/2?60:mag(a)*120/(mag(b)+1));
    }else if(c<1||mag(b)>c/150){
        int d=c<1||mag(b)>c/3?62:mag(b)*(sustained?78:95)/(c+1)+1;
        y=b>0?d:-d;
    }
    if(x||y)hw->mouse(x,y);
    delay_frames=sustained?1:2;
    return true;
}
