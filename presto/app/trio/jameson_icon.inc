// SPDX-License-Identifier: GPL-3.0-only
// RISC OS 3.11, 640 x 256 packed desktop at physical zero. Match the
// unselected filename and its icon's bottom rule before moving the mouse.
static unsigned desk_pixel(const uint8_t *p,unsigned x,unsigned y){
    return (p[y*320+x/2]>>((x&1)*4))&15;
}
static bool jameson_at(const uint8_t *p,unsigned x,unsigned y){
    static const uint8_t label[7][7]={
        {0x7c,0,0,0,0,0,0},
        {0x30,0,0,0,0,0,0},
        {0x30,0x3c,0x6c,0x3c,0x7c,0x3c,0x3e},
        {0x30,0x60,0xfe,0x66,0x06,0x66,0x66},
        {0x30,0x7c,0xd6,0x7e,0x3c,0x66,0x66},
        {0x36,0x66,0xd6,0x06,0x60,0x66,0x66},
        {0x1c,0x7c,0xc6,0x3c,0x3e,0x3c,0x66}
    };
    if(!p || x<28 || x>612 || y<16 || y>239)return false;
    if(desk_pixel(p,x-26,y+10)!=7)return false;
    for(unsigned i=0;i<32;i++)if(desk_pixel(p,x-16+i,y+7)!=7)return false;
    for(unsigned j=0;j<7;j++)for(unsigned i=0;i<56;i++){
        unsigned colour=(label[j][i/8]>>(i%8))&1?7:1;
        if(desk_pixel(p,x-28+i,y+10+j)!=colour)return false;
    }
    return true;
}
static bool find_jameson(const uint8_t *p,unsigned *cx,unsigned *cy){
    if(!p)return false;
    bool found=false;
    for(unsigned y=16;y<=239;y++)for(unsigned i=6;i<=298;i++){
        // First full black byte of the 32-pixel rule, either nibble alignment.
        const uint8_t *b=p+(y+7)*320+i;
        if(*b!=0x77 || b[-1]==0x77)continue;
        unsigned x=i*2+16-((b[-1]>>4)==7);
        if(!jameson_at(p,x,y))continue;
        if(found)return false;
        found=true;*cx=x;*cy=y;
    }
    return found;
}
