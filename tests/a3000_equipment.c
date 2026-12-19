// SPDX-License-Identifier: GPL-3.0-only
// Small host test for the pilot's F4 transaction. No ROM or ADF required.
#include <assert.h>
#include <stdio.h>
#include "../presto/app/trio/pilot.c"

static unsigned words[0x70000/4], confirmations;
static bool refused;
static bool read_byte(uint32_t addr, uint8_t *out){
    assert(addr < sizeof words);
    *out = words[addr/4] >> (8*(addr%4));
    return true;
}
static bool button(unsigned code, bool down){
    if(down && refused)return false;
    if(down && code==114)confirmations++;
    return true;
}
static void key(int row,int col,bool down){(void)row;(void)col;(void)down;}
static Arc test_io={.read_byte=read_byte,.button=button,.base.key=key};
static void leesti(void){
    hw=&test_io;
    refused=invalid=manual=false;
    confirmations=0;
    reason=NULL;
    words[0x65310/4]=5; // Beam
    words[(0x65310+13*4)/4]=0; // No ECM
    words[0x6b070/4]=words[0x6b074/4]=3;
    words[0x6b020/4]=12;
    words[0x6b018/4]=words[0x6b02c/4]=0; // Fuel
    assert(plan_upgrade(10495,2) && order==1 && held==4);
    assert(release());
}
// Advance directly to the next decision after a tap and its delay.
static void click(int x,int y){
    test_io.x=x;
    test_io.y=y;
    delay_frames=0;
    buy_upgrade(10495);
    assert(release());
}
int main(void){
    leesti();
    refused=true;
    click(70,52);
    assert(state==UPGRADE && !selected);
    refused=false;
    click(70,52);
    assert(selected==1);
    click(70,52); // game ignored the click, still on Fuel
    assert(state==UPGRADE && !selected && !confirmations);
    click(70,52);
    words[0x6b018/4]=words[0x6b02c/4]=3;
    click(65,164);
    assert(selected==2 && confirmations==1);
    words[(0x65310+13*4)/4]=1;
    buy_upgrade(4495);
    assert(state==BUY && confirmations==1 && held==3);
    assert(release());

    leesti();
    click(70,52);
    words[0x6b018/4]=3; // highlight updated, item still stale
    for(int i=0;i<3;i++)click(65,164);
    assert(state==HALT && !confirmations);

    leesti();
    words[0x6b074/4]=2; // F4 missed, market visible
    click(70,52);
    assert(state==HALT && !confirmations);

    leesti();
    click(70,52);
    words[0x6b018/4]=words[0x6b02c/4]=3;
    refused=true;
    click(65,164);
    assert(selected==1 && !confirmations);
    refused=false;
    click(65,164);
    assert(selected==2 && confirmations==1);
    click(65,164); // accepted, no evidence of purchase, never resend
    assert(state==HALT && confirmations==1);
    puts("A3000 equipment selection and confirmation passed");
}
