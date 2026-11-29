#include "pm2/fm98.h"
#include "fmdriver/fmdriver_pmd.h"
#include "fmdriver/ppz8.h"
#include "libopna/opna.h"
#include "libopna/opnatimer.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

enum { CHIP_RATE = 55467, BLOCK = 128 };
struct pm2_fm98 {
    struct fmdriver_work work;
    struct driver_pmd driver;
    struct ppz8 ppz;
    struct opna chip;
    struct opna_timer timer;
    uint8_t adpcm[256*1024];
    uint8_t *song;
    unsigned rate, phase, cursor, count, tail;
    int16_t block[BLOCK*2], a[2], b[2];
    int primed, ended, effect;
};
static void write_reg(struct fmdriver_work *w, unsigned a, unsigned d) { opna_timer_writereg(w->opna,a,d); }
static unsigned read_reg(struct fmdriver_work *w, unsigned a) { return opna_readreg(((struct opna_timer*)w->opna)->opna,a); }
static uint8_t status(struct fmdriver_work *w, bool a1) { uint8_t s=opna_timer_status(w->opna); return a1?s:s&0x83; }
static void irq(void *ctx) { struct fmdriver_work *w=ctx; if(w->driver_opna_interrupt) w->driver_opna_interrupt(w); }
static void mix_ppz(void *ctx, int16_t *buf, unsigned n) { ppz8_mix(ctx,buf,n); }
static void load_drum(struct opna *chip) {
    const char *name=getenv("PM2X_OPNA_DRUM_ROM");
    if (!name || !*name) return;
    FILE *f=fopen(name,"rb"); if(!f) return;
    uint8_t data[OPNA_ROM_SIZE];
    if(fread(data,1,sizeof data,f)==sizeof data && fgetc(f)==EOF) opna_drum_set_rom(&chip->drum,data);
    fclose(f);
}
pm2_fm98 *pm2_fm98_open(const uint8_t *data, size_t size, unsigned rate, int effect) {
    if(!data || size<27 || size>65535 || rate<8000 || rate>192000) return NULL;
    pm2_fm98 *p=calloc(1,sizeof *p); if(!p) return NULL;
    p->song=malloc(size); if(!p->song){free(p);return NULL;}
    memcpy(p->song,data,size); p->rate=rate; p->effect=effect;
    if(!pmd_load(&p->driver,p->song,(uint16_t)size)){pm2_fm98_close(p);return NULL;}
    opna_reset(&p->chip); if(!effect) load_drum(&p->chip);
    opna_adpcm_set_ram_256k(&p->chip.adpcm,p->adpcm);
    opna_timer_reset(&p->timer,&p->chip);
    ppz8_init(&p->ppz,CHIP_RATE,0xa000);
    p->work.opna_writereg=write_reg; p->work.opna_readreg=read_reg; p->work.opna_status=status;
    p->work.opna=&p->timer; p->work.ppz8=&p->ppz; p->work.ppz8_functbl=&ppz8_functbl;
    opna_timer_set_int_callback(&p->timer,irq,&p->work);
    opna_timer_set_mix_callback(&p->timer,mix_ppz,&p->ppz);
    pmd_init(&p->work,&p->driver);
    if(effect){
        /* Timer B at 224 approximates original effect timer A (~9.216 ms). */
        p->driver.timerb=p->driver.timerb_bak=p->work.timerb=224;
        opna_timer_writereg(&p->timer,0x26,224);
    }
    return p;
}
void pm2_fm98_close(pm2_fm98 *p) { if(p){free(p->song);free(p);} }
int pm2_fm98_active(const pm2_fm98 *p) { return p && !p->ended; }
int pm2_fm98_effect_busy(const pm2_fm98 *p) {
    return pm2_fm98_active(p) && p->effect && p->driver.parts[PMD_PART_FM_6].ptr != 0;
}
void pm2_fm98_mask_fm6(pm2_fm98 *p,int mask) { if(p) opna_set_mask(&p->chip,mask?LIBOPNA_CHAN_FM_6:0); }
static void next_sample(pm2_fm98 *p,int16_t *out) {
    if(p->cursor==p->count){
        if(p->ended){out[0]=out[1]=0;return;}
        p->cursor=0; p->count=BLOCK;
        memset(p->block,0,sizeof p->block);
        opna_timer_mix(&p->timer,p->block,BLOCK);
        if(p->effect ? !p->driver.parts[PMD_PART_FM_6].ptr : !p->work.playing) {
            p->tail += BLOCK;
            if(p->tail >= CHIP_RATE/5) p->ended=1;
        }
    }
    out[0]=p->block[p->cursor*2];out[1]=p->block[p->cursor*2+1];++p->cursor;
}
void pm2_fm98_render(pm2_fm98 *p,int16_t *out,size_t frames){
    if(!p){memset(out,0,frames*2*sizeof *out);return;}
    if(!p->primed){next_sample(p,p->a);next_sample(p,p->b);p->primed=1;}
    for(size_t i=0;i<frames;++i){
        for(unsigned c=0;c<2;++c)out[i*2+c]=(int16_t)(((int64_t)p->a[c]*(p->rate-p->phase)+(int64_t)p->b[c]*p->phase)/p->rate);
        p->phase+=CHIP_RATE;
        while(p->phase>=p->rate){p->phase-=p->rate;memcpy(p->a,p->b,sizeof p->a);next_sample(p,p->b);}
    }
}
static unsigned le16(const uint8_t *p){return (unsigned)p[0]|((unsigned)p[1]<<8);}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
pm2_fm98 *pm2_fm98_effect(const uint8_t *data,size_t size,unsigned number,unsigned rate){
    if(!data || size<28 || size>65534) return NULL;
    const unsigned first=le16(data);
    if(first<28 || first%2 || first>size || number>=first/2-1) return NULL;
    const unsigned voices=le16(data+first-2);
    if(voices<first || voices>size || (size-voices)%26) return NULL;
    for(unsigned i=0;i<first/2-1;++i){
        unsigned start=le16(data+i*2),end=le16(data+i*2+2);
        if(start<first || end<=start || end>voices || data[end-1]!=0x80) return NULL;
    }
    unsigned start=le16(data+number*2);
    /* Preserve EFC data-relative addresses for repeat/reset/exit operands. */
    uint8_t *song=malloc(size+1);if(!song)return NULL;
    song[0]=0;memcpy(song+1,data,size);
    uint8_t *base=song+1;
    const unsigned empty=first-1; base[empty]=0x80;
    for(unsigned i=0;i<12;++i)put16(base+2*i,empty);
    put16(base+2*5,start); put16(base+24,voices);
    pm2_fm98 *p=pm2_fm98_open(song,size+1,rate,1);
    free(song);
    if (p && data[start] == 0x80) p->ended=1;
    return p;
}
