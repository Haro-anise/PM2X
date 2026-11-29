#include "pm2/fm98.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void le16(uint8_t *p, unsigned v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
/* Synthetic data, not extracted from a game. One FM instrument (algorithm 7)
 * and a short note. The same payload is wrapped as a PMD song and EFC table. */
static void tone(uint8_t *p) {
    memset(p,0,26);
    for(unsigned i=0;i<4;++i) { p[1+i]=1; p[5+i]=16; p[9+i]=31; p[13+i]=4; p[17+i]=0; p[21+i]=0x0f; }
    p[25]=7;
}
static const uint8_t notes[]={0xff,0,0xfd,110,0x40,24,0x80};
static int audible(pm2_fm98 *p) {
    if(!p) return 0;
    int nonzero=0;
    int16_t pcm[512*2];
    for(unsigned i=0;i<800 && pm2_fm98_active(p);++i){
        pm2_fm98_render(p,pcm,512);
        for(unsigned j=0;j<1024;++j) if(pcm[j]) nonzero=1;
    }
    int ended=!pm2_fm98_active(p);
    pm2_fm98_close(p);
    printf("nonzero=%d ended=%d\n",nonzero,ended); return nonzero&&ended;
}
int main(void) {
    uint8_t song[1+26+sizeof notes+1+26]={0};
    uint8_t *base=song+1;
    unsigned empty=26+sizeof notes;
    for(unsigned i=0;i<12;++i) le16(base+i*2,empty);
    le16(base,26); le16(base+24,empty+1);
    memcpy(base+26,notes,sizeof notes); base[empty]=0x80; tone(base+empty+1);
    if(!audible(pm2_fm98_open(song,sizeof song,44100,0))) { puts("synthetic PMD did not render and end"); return 1; }
    /* 14 entries: one short note stream, the rest empty. 30-byte offset table. */
    uint8_t efc[30+sizeof notes+13+26]={0};
    unsigned off=30; le16(efc,off); memcpy(efc+off,notes,sizeof notes); off+=sizeof notes;
    for(unsigned i=1;i<14;++i){le16(efc+2*i,off);efc[off++]=0x80;}
    le16(efc+28,off);tone(efc+off);
    if(!audible(pm2_fm98_effect(efc,sizeof efc,0,44100))) { puts("synthetic EFC did not render and end"); return 2; }
    pm2_fm98 *blank=pm2_fm98_effect(efc,sizeof efc,1,48000);
    if(!blank||pm2_fm98_active(blank)) { pm2_fm98_close(blank); return 3; }
    pm2_fm98_close(blank);
    if(pm2_fm98_effect(efc,sizeof efc,14,44100)) return 4;
    efc[30+sizeof notes-1]=0;
    if(pm2_fm98_effect(efc,sizeof efc,0,44100)) return 5;
    puts("98fmplayer PMD and EFC PCM checks passed");
    return 0;
}
