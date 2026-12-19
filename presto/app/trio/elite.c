// SPDX-License-Identifier: GPL-3.0-only
// Logical addresses for the single ADF fingerprint in elite.sh.
#include "a3000_plugin.h"
typedef struct a3000_io Arc;
static char json[320];
static const char *result;
static const char waiting[]="{\"title\":\"Elite monitor\",\"fields\":[[\"Status\",\"Waiting for verified Elite session\"]]}";
static bool compatible(const struct machine_hook_io *io){
    if(!io || io->model!=MACHINE_MODEL_A3000 || io->version!=MACHINE_HOOK_VERSION ||
       io->ram_size!=2097152)return false;
    const Arc *a=(const Arc*)io;
    return a->size>=A3000_IO_BEFORE_AUDIO && a->read_byte;
}
static bool init_monitor(const struct app_api *api){
    result=waiting;
    return api && api->version==APP_API_VERSION && api->size>=sizeof *api && compatible(api->io);
}
static bool word(const Arc *a,unsigned addr,unsigned *v){
    *v=0;
    for(unsigned i=0;i<4;i++){
        uint8_t b;
        if(!a->read_byte(addr+i,&b))return false;
        *v|=(unsigned)b<<(8*i);
    }
    return true;
}
static bool label(const Arc *a,unsigned addr,char *s,unsigned n){
    for(unsigned i=0;i<n;i++){
        uint8_t b;
        if(!a->read_byte(addr+i,&b))return false;
        s[i]=b;
        if(!b)return i!=0;
        if(!((b>='A'&&b<='Z')||(b>='a'&&b<='z')||(b>='0'&&b<='9')||b==' '||b=='-'))return false;
    }
    return false;
}
static char *append(char *p,const char *s){
    while(*s)*p++=*s++;
    return p;
}
static char *decimal(char *p,unsigned n){
    unsigned div=1000000000;
    while(div>10 && n<div)div/=10;
    do{
        if(div==1)*p++='.';
        *p++='0'+n/div;
        n%=div;
        div/=10;
    }while(div);
    return p;
}
static bool recognised(const Arc *a){
    if(a->disc_crc!=0x156d7bd6&&a->elite_build!=0x156d7bd6)return false;
    unsigned hash=2166136261u;
    for(unsigned i=0;i<32;i++){
        uint8_t b;
        if(!a->read_byte(0x1202c+i,&b))return false;
        hash=(hash^b)*16777619u;
    }
    return hash==0x4f1a1293;
}
static void monitor(const struct machine_hook_io *io){
    result=waiting;
    if(!compatible(io))return;
    const Arc *a=(const Arc*)io;
    if(!recognised(a)||!a->mode13)return;
    unsigned session,flight,cash,fuel;
    char name[20],here[12],target[12];
    if(!word(a,0x654b8,&session)||session!=21||!word(a,0x65910,&flight)||
       (flight && flight!=10)||!word(a,0x6534c,&cash)||!word(a,0x65394,&fuel)||fuel>70||
       !label(a,0x5a698,name,sizeof name)||!label(a,0x65258,here,sizeof here)||
       !label(a,0x6524c,target,sizeof target))return;
    // Fixed labels, at most 41 name characters and 14 numeric characters.
    char *p=append(json,"{\"title\":\"Elite monitor\",\"fields\":[[\"Commander\",\"");
    p=append(append(p,name),"\"],[\"System\",\"");
    p=append(append(p,here),"\"],[\"Destination\",\"");
    p=append(append(p,target),"\"],[\"Cash\",\"");
    p=append(decimal(p,cash)," CR\"],[\"Fuel\",\"");
    p=append(decimal(p,fuel)," LY\"],[\"State\",\"");
    p=append(p,flight?"In flight":"Docked");
    *append(p,"\"]]}")=0;
    result=json;
}
static const char *elite_panel(void){return result?result:waiting;}
#ifndef PILOT
APP_HEADER(.machine=MACHINE_MODEL_A3000,.name="Elite monitor",.version="0.2",
           .stack_size=512,.init=init_monitor,.frame=monitor,.program_json=elite_panel);
#endif
