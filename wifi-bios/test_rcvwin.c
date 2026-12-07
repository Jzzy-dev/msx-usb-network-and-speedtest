// PicoVerse USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
// test_rcvwin <ESP8266P.rom> <ESP8266P-NCM.ROM>   (Z80 core: github.com/superzazu/z80)
// runs the BIOS's TCP_RCV copy (old loop and the patched window) on a Z80 with a model of
// the cartridge: counts T-states and cartridge accesses for one 1024-byte receive
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "z80.h"
static uint8_t mem[65536];
static uint8_t q[4096]; static int qh, qt; static long cart; static int window;
static uint8_t pop(void){ return qt<qh ? q[qt++] : 0xff; }
static uint8_t rd(void *u, uint16_t a){
    if (a>=0x4000 && a<0x8000) { cart++;
        if (a==0x7F06) return pop();
        if (a==0x7F07) return (qt<qh?1:0)|0x08|(window?0x20:0);
        if (window && a>=0x7000 && a<0x7800) return pop(); }
    return mem[a]; }
static void wr(void *u, uint16_t a, uint8_t v){ if (a<0x4000||a>=0x8000) mem[a]=v; else cart++; }
static uint8_t in(z80*z,uint8_t p){return 0xff;} static void out(z80*z,uint8_t p,uint8_t v){}
static long run(const char *rom, int win, int n){
    FILE*f=fopen(rom,"rb"); fread(mem+0x4000,1,16384,f); fclose(f);
    mem[0x5A9E]=0xC9;                           // BCRESTORE: (its work area is not here)
    for(int i=0;i<n;i++) q[i]=(uint8_t)(i*7+1); qh=n; qt=0; window=win; cart=0;
    memset(mem+0x9000,0,4096);
    z80 z; z80_init(&z); z.userdata=0; z.read_byte=rd; z.write_byte=wr; z.port_in=in; z.port_out=out;
    z.sp=0xF000; mem[0xEFFE]=0x00; mem[0xEFFF]=0x00;   // return to 0000 (halt there)
    z.sp=0xEFFE; mem[0]=0x76;
    z.pc=0x5855; z.d=n>>8; z.e=n&255; z.h=0x90; z.l=0;
    z.cyc=0; while(z.pc!=0 && z.cyc<10000000){ z80_step(&z); } unsigned long c=z.cyc;
    for(int i=0;i<n;i++) if(mem[0x9000+i]!=(uint8_t)(i*7+1)){ printf("  wrong at %d\n",i); break; }
    if (mem[0x9000+n]!=0) printf("  past the end\n");
    printf("%s window=%d: %lu T-states, %ld cartridge accesses, %.1f T and %.2f accesses a byte\n", rom, win, c, cart, (double)c/n, (double)cart/n);
    return c; }
int main(int argc, char **argv){ if (argc < 3) return 2;
            run(argv[1],0,1024); run(argv[2],0,1024); run(argv[2],1,1024); run(argv[2],1,2048); run(argv[2],1,1); return 0; }
