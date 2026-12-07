;==============================================================================
; speed.asm - SPEED.COM: the network's speed as an MSX program gets it, through
; the TCP/IP UNAPI (the WiFi test of PicoTube, for any UNAPI network).
;
;   SPEED                        from the internet (Cloudflare's speed test, https)
;   SPEED 192.168.2.73           from PicoAmp for Windows on that PC (port 8765)
;   SPEED 192.168.137.1:8765     ... the same, with a port
;   SPEED http://host/file       any URL
;
; First the answer time, five times: from the request to the first byte back
; (the connection, TLS and all). Then 20 seconds of download, read in 1 KB
; pieces as fast as the MSX can, one bar a second, with the average, lowest
; and highest. The MSX moves every byte itself, so this is the speed MSX
; programs get; the cartridge's own link can be faster.
;
;   sjasmplus --raw=SPEED.COM speed.asm
;
; by JZZY & CLAUDE 2026
;
; This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International
; License". https://creativecommons.org/licenses/by-nc-sa/4.0/
;==============================================================================

        DEFINE NET_RX_1K
        DEFINE NET_NO_DATE
VARS    equ #8000
vp = VARS
        macro VAR _vn, _vs
_vn equ vp
vp = vp + _vs
        endm

NSEC    equ 20                  ; seconds of download
NPING   equ 5
CH_TOP  equ 6                   ; the chart's rows
CH_H    equ 12
CH_X    equ 5                   ; its first bar's column

        org #100
        ld hl,(6)
        ld de,VARS_END+400
        or a
        sbc hl,de
        jr c,.small
        ld hl,VARS
        ld de,VARS+1
        ld bc,VARS_END-VARS-1
        ld (hl),0
        ldir
        call main
        ret
.small: ld de,txt_small
        ld c,9
        jp 5
txt_small: db "Not enough memory",13,10,"$"

        VAR quit, 1
        VAR cmdl, 130
        VAR sp_url, 256         ; the download
        VAR pg_url, 256         ; the answer time
        VAR sp_from, 82         ; shown
        VAR line, 100
        VAR pings, 2*NPING
        VAR kbs, 2*NSEC
        VAR hts, NSEC
        VAR nsec, 1
        VAR sec_b, 3            ; bytes this second
        VAR t_sec, 2
        VAR started, 1
        VAR p_first, 1
        VAR p_t1, 2
        VAR p_t0, 2
        VAR p_td, 2             ; the name found (jiffies)
        VAR p_tc, 2             ; connected (TLS and all)
        VAR p_fl, 1             ; bit 0: p_td set, bit 1: p_tc set
        VAR s_dns, 2            ; the five pings' sums, in jiffies
        VAR s_conn, 2
        VAR s_reply, 2
        VAR r_done, 1           ; the request ended: 1 ok, 2 failed
        VAR st_avg, 2
        VAR st_lo, 2
        VAR st_hi, 2
        VAR top, 2
        VAR ip, 4

main:   call sys_init
        call args
        call scr_open
        call net_init
        jp c,no_unapi
.again: call screen
        call run
        ld a,(quit)
        or a
        jr nz,.end
.key:   call getkey
        cp 27
        jr z,.end
        cp 13
        jr z,.again
        ei
        halt
        jr .key
.end:   call http_stop
        jp scr_close

no_unapi:
        ld d,3
        ld e,0
        ld hl,txt_nonet
        call row
.k:     call getkey
        or a
        jr z,.k
        jp scr_close

;------------------------------------------------------------------------------
; the command line -> sp_url, pg_url, sp_from
args:   ld a,(#80)              ; (a copy: the command line, to its end)
        ld c,a
        ld b,0
        ld hl,#81
        ld de,cmdl
        or a
        jr z,.z
        ldir
.z:     xor a
        ld (de),a
        ld hl,cmdl
        call skipsp
        ld a,(hl)
        or a
        jr nz,.a
        ld hl,url_cf            ; nothing: the internet
        ld de,sp_url
        call strcpy
        ld hl,url_cf_p
        ld de,pg_url
        call strcpy
        ld hl,txt_cf
        ld de,sp_from
        jp strcpy
.a:     push hl                 ; all in capitals (MSX-DOS 1): in lower case
        ld c,0
.u:     ld a,(hl)
        or a
        jr z,.ue
        cp 'a'
        jr c,.un
        cp 'z'+1
        jr nc,.un
        inc c
.un:    inc hl
        jr .u
.ue:    pop hl
        ld a,c
        or a
        jr nz,.lcd
        push hl
.lc:    ld a,(hl)
        or a
        jr z,.lce
        call lc
        ld (hl),a
        inc hl
        jr .lc
.lce:   pop hl
.lcd:   push hl                 ; a URL?
        ld de,txt_http
        call url_parse.pre
        pop hl
        jr nc,.url
        push hl
        ld de,txt_https
        call url_parse.pre
        pop hl
        jr nc,.url
        ; host[:port]: PicoAmp for Windows' speed test
        push hl
        ld de,sp_from
        ld b,60
        call strncpy
        ld hl,sp_url
        ld de,sp_url            ; "http://" host [":8765"]
        ld hl,txt_http
        call strcpy
        pop hl
        push de
        ld b,60
        call strncpy            ; (DE at the end)
        pop hl
        ld c,0                  ; a port given?
.p:     ld a,(hl)
        or a
        jr z,.pe
        cp ':'
        jr nz,.pn
        inc c
.pn:    inc hl
        jr .p
.pe:    ld a,c
        or a
        jr nz,.hp
        ld hl,txt_port
        call strcpy
        ld hl,txt_port
        push de
        ld de,sp_from
        call .end
        call strcpy
        pop de
.hp:    ld hl,sp_url
        ld de,pg_url
        call strcpy
        ld de,sp_url
        call .end
        ld hl,txt_pa_dl
        call strcpy
        ld de,pg_url
        call .end
        ld hl,txt_pa_pg
        call strcpy
        ld hl,txt_pa
        ld de,sp_from
        call .end
        jp strcpy
.url:   push hl
        ld de,sp_url
        call strcpy
        pop hl
        push hl
        ld de,pg_url
        call strcpy
        pop hl
        ld de,sp_from
        ld b,80
        jp strncpy
; .end: DE = the 0 at the end of the text at DE
.end:   ld a,(de)
        or a
        ret z
        inc de
        jr .end

url_cf:    db "https://speed.cloudflare.com/__down?bytes=10000000",0
url_cf_p:  db "https://speed.cloudflare.com/__down?bytes=1",0
txt_cf:    db "the internet (speed.cloudflare.com, https)",0
txt_port:  db ":8765",0
txt_pa_dl: db "/speed?kb=16000",0
txt_pa_pg: db "/speed?kb=0",0
txt_pa:    db " (PicoAmp for Windows)",0

;------------------------------------------------------------------------------
; the screen

; row: HL = text at D, E, to the end of the row
row:    ld a,(sw)
        sub e
        ld b,a
        jp tx_text

; tx: the text at HL to line+ (DE after it)
lput:   ld a,(hl)
        or a
        ret z
        ld (de),a
        inc hl
        inc de
        jr lput

; lnum: HL in decimal to DE
lnum:   jp fmt_u16

screen: call tx_cls
        ld d,0
        ld e,0
        ld hl,txt_title
        ld a,(sw)
        cp 80
        jr z,.t80
        ld hl,txt_title40
.t80:   call row
        ld a,(sw)               ; the credits, at the right
        sub 21
        ld e,a
        ld d,0
        ld hl,txt_credits
        call row
        ld d,1
        call tx_hline
        ld de,line              ; From: ...
        ld hl,txt_from
        call lput
        ld hl,sp_from
        call lput
        xor a
        ld (de),a
        ld d,2
        ld e,0
        ld hl,line
        call row
        ; the implementation and our address
        ld de,line
        ld hl,txt_via
        call lput
        ld hl,un_name
        call lput
        xor a
        ld (de),a
        ld d,3
        ld e,0
        ld hl,line
        call row
        ld a,2                  ; TCPIP_GET_IPINFO: the local address
        ld b,1
        call unapi
        or a
        jr nz,.ni
        ld (ip),hl
        ld (ip+2),de
        ld de,line
        ld hl,txt_addr
        call lput
        ld hl,ip
        ld b,4
.ip:    push bc
        push hl
        ld l,(hl)
        ld h,0
        call lnum
        pop hl
        pop bc
        inc hl
        ld a,'.'
        dec b
        jr z,.ipe
        ld (de),a
        inc de
        jr .ip
.ipe:   ld a,(ip)               ; 192.168.137.x: Windows' connection sharing, the cable
        cp 192
        jr nz,.nu
        ld a,(ip+1)
        cp 168
        jr nz,.nu
        ld a,(ip+2)
        cp 137
        jr nz,.nu
        ld hl,txt_usb
        call lput
.nu:    xor a
        ld (de),a
        ld d,4
        ld e,0
        ld hl,line
        call row
.ni:    ld d,CH_TOP+CH_H        ; the axis and the seconds
        ld e,CH_X-1
        ld a,(sw)
        sub CH_X-1
        ld b,a
        ld a,TX_HL
        call tx_fill
        ld d,CH_TOP+CH_H+1
        ld e,CH_X
        ld hl,txt_secs
        ld a,(sw)
        cp 80
        jr z,.s80
        ld hl,txt_secs40
.s80:   call row
        ld d,23
        ld e,0
        ld hl,txt_keys
        jp row

txt_title: db "MSX SPEED TEST - the network as MSX programs get it",0
txt_title40: db "MSX SPEED TEST",0
txt_credits: db "by JZZY & CLAUDE 2026",0
txt_from:  db "From: ",0
txt_via:   db "TCP/IP UNAPI: ",0
txt_addr:  db "Address: ",0
txt_usb:   db " (Windows' connection sharing: the USB cable)",0
txt_secs:  db "1s      5s        10s       15s       20s",0
txt_secs40: db "1   5    10   15   20s",0
txt_keys:  db "Enter: again   ESC: quit",0
txt_nonet: db "No TCP/IP UNAPI network was found. A key: back.",0

;------------------------------------------------------------------------------
; the test
run:    xor a
        ld (nsec),a
        ld hl,0
        ld (s_dns),hl
        ld (s_conn),hl
        ld (s_reply),hl
        ld hl,0
        ld (st_avg),hl
        ld (st_hi),hl
        dec hl
        ld (st_lo),hl
        ld hl,10
        ld (top),hl
        call chart
        call stats
        ld d,5                  ; the answer times
        ld e,0
        ld hl,txt_pinging
        call row
        ld b,0
.pg:    push bc
        call ping
        pop bc
        jp c,fail
        ld a,(quit)
        or a
        ret nz
        ld l,b                  ; pings[b] = ms
        ld h,0
        add hl,hl
        ld de,pings
        add hl,de
        ld de,(p_t0)
        ld (hl),e
        inc hl
        ld (hl),d
        inc b
        push bc
        call show_pings
        pop bc
        ld a,b
        cp NPING
        jr c,.pg
        ; the download
        ld d,22
        ld e,0
        ld hl,txt_loading
        call row
        xor a
        ld (started),a
        ld (sec_b),a
        ld (sec_b+1),a
        ld (sec_b+2),a
.req:   xor a
        ld (r_done),a
        ld hl,sp_url
        ld de,dl_body
        ld bc,r_end
        call http_get
        jp c,fail
.l:     call http_poll
        push af
        call tick
        pop af
        ld a,(nsec)
        cp NSEC
        jr nc,.fin
        call getkey
        cp 27
        jr z,.esc
        ld a,(r_done)
        cp 2
        jp z,fail
        dec a
        jr z,.req               ; (the file ended: again, the clock goes on)
        call http_busy
        jr z,.l
        call net_wait
        jr .l
.esc:   ld a,1
        ld (quit),a
        jp http_stop
.fin:   call http_stop
        jp verdict

; tick: a second gone by since t_sec: close it
tick:   ld a,(started)
        or a
        ret z
        ld hl,(JIFFY)
        ld de,(t_sec)
        or a
        sbc hl,de
        ld a,(hz)
        ld e,a
        ld d,0
        or a
        sbc hl,de
        ret c
        ld hl,(t_sec)
        add hl,de
        ld (t_sec),hl
        ; KB/s = bytes / 1024
        ld a,(sec_b+1)
        ld l,a
        ld a,(sec_b+2)
        ld h,a
        srl h
        rr l
        srl h
        rr l
        xor a
        ld (sec_b),a
        ld (sec_b+1),a
        ld (sec_b+2),a
        ld a,(nsec)
        push hl
        ld e,a
        ld d,0
        ld hl,kbs
        add hl,de
        add hl,de
        pop de
        ld (hl),e
        inc hl
        ld (hl),d
        ld hl,nsec
        inc (hl)
        ex de,hl                ; the statistics
        ld de,(st_hi)
        push hl
        or a
        sbc hl,de
        pop hl
        jr c,.nh
        ld (st_hi),hl
.nh:    ld de,(st_lo)
        push hl
        or a
        sbc hl,de
        pop hl
        jr nc,.nl
        ld (st_lo),hl
.nl:    call average
        ; the scale: 10, 20, 50, 100 ... above the highest
        ld hl,scales
.sc:    ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ld hl,(st_hi)
        ex de,hl
        or a
        sbc hl,de
        pop hl
        jr c,.sc
        dec hl                  ; (HL was moved on: the one just read)
        dec hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld (top),de
        call chart
        jp stats
scales: dw 10,20,50,100,200,500,1000,2000,5000,65535

; st_avg = the sum of kbs / nsec
average:
        ld a,(nsec)
        ld b,a
        ld hl,kbs
        ld de,0
        ld c,0                  ; (C:DE: the sum)
.s:     push bc
        ld a,(hl)
        inc hl
        ld b,(hl)
        inc hl
        add a,e
        ld e,a
        ld a,b
        adc a,d
        ld d,a
        pop bc
        jr nc,.n
        inc c
.n:     djnz .s
        ld a,c                  ; (sums over 64 MB/s: not here)
        or a
        jr nz,.big
        ex de,hl
        ld a,(nsec)
        ld e,a
        ld d,0
        call div16
        ld (st_avg),hl
        ret
.big:   ld hl,65535
        ld (st_avg),hl
        ret

; the bars and the scale's numbers
chart:  ld a,(nsec)             ; each bar's height first
        or a
        jr z,.h0
        ld b,a
        ld hl,kbs
        ld de,hts
.hh:    push bc
        push de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ex de,hl
        call height
        pop hl
        pop de
        ld (de),a
        inc de
        pop bc
        djnz .hh
.h0:    ld b,CH_H
        ld d,CH_TOP
.r:     push bc
        push de
        ld e,0                  ; the scale at the top, the middle and the bottom
        ld hl,line
        ld (hl),0
        ld a,d
        cp CH_TOP
        jr nz,.r2
        ld hl,(top)
        jr .rn
.r2:    cp CH_TOP+CH_H/2
        jr nz,.r3
        ld hl,(top)
        srl h
        rr l
        jr .rn
.r3:    cp CH_TOP+CH_H-1
        jr nz,.rt
        ld hl,0
.rn:    ld de,line
        call lnum
        xor a
        ld (de),a
.rt:    pop de
        push de
        ld e,0
        ld b,CH_X-1
        ld hl,line
        call tx_text
        ld a,TX_VL
        out (VDP_D),a
        ; this row's cells: a block where the bar reaches
        ld a,CH_TOP+CH_H
        sub d                   ; 12 at the top .. 1 at the bottom
        ld c,a
        ld b,0
.c:     ld a,(nsec)
        cp b
        ld a,' '
        jr z,.e
        jr c,.e
        ld hl,hts
        ld a,b
        call add_hla
        ld a,(hl)               ; this bar's rows
        cp c
        ld a,' '
        jr c,.e
        ld a,TX_BLK
.e:     out (VDP_D),a
        ld a,(sw)               ; (80 columns: a space between the bars)
        cp 80
        jr nz,.n1
        ld a,' '
        out (VDP_D),a
.n1:    inc b
        ld a,b
        cp NSEC
        jr c,.c
        ei
        pop de
        pop bc
        inc d
        djnz .r
        ret
; height: HL KB/s -> A rows (0..12; at least 1 when not 0)
height: ld a,h
        or l
        ret z
        ld de,CH_H
        call mul16
        ld de,(top)
        call div16
        ld a,h
        or a
        jr nz,.f
        ld a,l
        cp CH_H
        jr nc,.f
        or a
        ret nz
        inc a
        ret
.f:     ld a,CH_H
        ret

stats:  ld de,line
        ld hl,txt_now
        call lput
        ld a,(nsec)
        or a
        ld hl,0
        jr z,.z
        dec a
        ld l,a
        ld h,0
        add hl,hl
        ld bc,kbs
        add hl,bc
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
.z:     call lnum
        ld hl,txt_avg
        call lput
        ld hl,(st_avg)
        call lnum
        ld hl,txt_kbs
        call lput
        xor a
        ld (de),a
        ld d,CH_TOP+CH_H+2
        ld e,0
        ld hl,line
        call row
        ld de,line
        ld hl,txt_lo
        call lput
        ld hl,(st_lo)
        ld a,(nsec)
        or a
        jr nz,.l
        ld hl,0
.l:     call lnum
        ld hl,txt_hi
        call lput
        ld hl,(st_hi)
        call lnum
        ld hl,txt_kbs
        call lput
        xor a
        ld (de),a
        ld d,CH_TOP+CH_H+3
        ld e,0
        ld hl,line
        jp row
txt_now: db "Now ",0
txt_avg: db "   Average ",0
txt_kbs: db " KB/s",0
txt_lo:  db "Lowest ",0
txt_hi:  db "   Highest ",0

show_pings:
        ld de,line
        ld hl,txt_answer
        call lput
        ld hl,pings
        ld a,b
        ld c,b
        push bc
.p:     push af
        push hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call lnum
        ld a,' '
        ld (de),a
        inc de
        pop hl
        inc hl
        inc hl
        pop af
        dec a
        jr nz,.p
        ld hl,txt_ms
        call lput
        pop bc
        ld a,c
        cp NPING
        jr nz,.o
        push de                 ; the average
        ld hl,pings
        ld de,0
        ld b,NPING
.s:     ld a,(hl)
        inc hl
        add a,e
        ld e,a
        ld a,(hl)
        inc hl
        adc a,d
        ld d,a
        djnz .s
        ex de,hl
        ld de,NPING
        call div16
        pop de
        push hl
        ld hl,txt_pavg
        call lput
        pop hl
        call lnum
        ld hl,txt_ph1           ; = name + connection + reply
        call lput
        ld hl,(s_dns)
        call .avg
        ld hl,txt_ph2
        call lput
        ld hl,(s_conn)
        call .avg
        ld hl,txt_ph3
        call lput
        ld hl,(s_reply)
        call .avg
        ld hl,txt_ms2
        call lput
.o:     xor a
        ld (de),a
        ld d,5
        ld e,0
        ld hl,line
        jp row
.avg:   push de                 ; HL jiffies (five) -> one's ms, to DE
        call j2ms
        ld de,NPING
        call div16
        pop de
        jp lnum
txt_pinging: db "Answer time: ...",0
txt_answer:  db "Answer: ",0
txt_ms:      db "ms",0
txt_pavg:    db ", avg ",0
txt_ph1:     db " = name ",0
txt_ph2:     db " + connect ",0
txt_ph3:     db " + reply ",0
txt_ms2:     db " ms",0
txt_loading: db "Downloading for 20 seconds ...",0

; ping: one request, the time to its first byte -> p_t0 (ms); CF: failed
ping:   xor a
        ld (p_first),a
        ld (r_done),a
        ld hl,pg_url
        ld de,pg_body
        ld bc,r_end
        call http_get
        ret c
        ld hl,(JIFFY)
        ld (p_t0),hl
        ld (p_td),hl
        ld (p_tc),hl
        xor a
        ld (p_fl),a
.l:     call http_poll
        call phases
        ld a,(p_first)
        or a
        jr nz,.got
        ld a,(r_done)
        or a
        jr nz,.nof
        call getkey
        cp 27
        jr z,.esc
        call http_busy
        jr z,.nof
        call net_wait
        jr .l
.nof:   ld a,(r_done)           ; ended without a byte (an empty answer: fine)
        cp 2
        scf
        ret z
        ld hl,(JIFFY)
        ld (p_t1),hl
.got:   call http_stop
        ld hl,(p_td)            ; the phases' sums
        ld de,(p_t0)
        ld bc,s_dns
        call addsum
        ld hl,(p_tc)
        ld de,(p_td)
        ld bc,s_conn
        call addsum
        ld hl,(p_t1)
        ld de,(p_tc)
        ld bc,s_reply
        call addsum
        ld hl,(p_t1)            ; jiffies -> ms
        ld de,(p_t0)
        or a
        sbc hl,de
        call j2ms
        ld (p_t0),hl
        or a
        ret
.esc:   ld a,1
        ld (quit),a
        call http_stop
        or a
        ret

; phases: note when the name was found and when the connection stood
phases: ld a,(h_st)
        or a
        ret z
        ld b,a
        ld a,(p_fl)
        bit 0,a
        jr nz,.c
        ld a,b
        cp HS_OPEN
        ret c
        ld hl,(JIFFY)
        ld (p_td),hl
        ld (p_tc),hl
        ld hl,p_fl
        set 0,(hl)
.c:     ld a,(p_fl)
        bit 1,a
        ret nz
        ld a,b
        cp HS_SEND
        ret c
        ld hl,(JIFFY)
        ld (p_tc),hl
        ld hl,p_fl
        set 1,(hl)
        ret

; addsum: (BC) += HL - DE
addsum: or a
        sbc hl,de
        ld a,(bc)
        add a,l
        ld (bc),a
        inc bc
        ld a,(bc)
        adc a,h
        ld (bc),a
        ret

; j2ms: HL jiffies -> HL ms
j2ms:   ld a,(hz)
        cp 50
        ld de,20
        jp z,mul16
        ld de,50                ; 60 Hz: * 50 / 3
        call mul16
        ld de,3
        jp div16

pg_body:
        ld a,(p_first)
        or a
        scf
        ret nz
        ld a,1
        ld (p_first),a
        push hl
        ld hl,(JIFFY)
        ld (p_t1),hl
        pop hl
        scf                     ; (enough)
        ret

dl_body:
        ld a,(started)
        or a
        jr nz,.c
        inc a
        ld (started),a
        push hl
        ld hl,(JIFFY)
        ld (t_sec),hl
        pop hl
.c:     ld hl,sec_b             ; sec_b += BC
        ld a,(hl)
        add a,c
        ld (hl),a
        inc hl
        ld a,(hl)
        adc a,b
        ld (hl),a
        inc hl
        ld a,(hl)
        adc a,0
        ld (hl),a
        or a                    ; (more)
        ret

; the request's done routine: CF failed
r_end:  ld a,1
        jr nc,.s
        inc a
.s:     ld (r_done),a
        ret

fail:   ld de,line
        ld hl,txt_fail
        call lput
        ld a,(net_err)
        dec a
        cp 8
        jr c,.k
        ld a,2
.k:     ld hl,net_errs
        call nth
        call lput
        ld a,(net_err)
        cp NE_HTTP
        jr nz,.e
        ld hl,(h_status)
        call lnum
.e:     xor a
        ld (de),a
        ld d,22
        ld e,0
        ld hl,line
        jp row
txt_fail: db "Failed: ",0
net_errs: db "no TCP/IP UNAPI",0,"the name was not found",0,"no connection",0
          db "no answer in time",0,"the server said ",0,"not a URL",0
          db "https, and the network has no TLS",0,"closed before the answer",0

verdict:
        ld hl,(st_avg)
        ld a,h
        or l
        ld hl,txt_v0
        jr z,.s
        ld hl,(st_lo)           ; lowest under half the average: bursts
        add hl,hl
        ld de,(st_avg)
        or a
        sbc hl,de
        ld hl,txt_v1
        jr c,.s
        ld hl,txt_v2
.s:     ld d,22
        ld e,0
        jp row
txt_v0: db "No data came.",0
txt_v1: db "Done. Uneven: the data comes in bursts (a weak or busy link).",0
txt_v2: db "Done. Steady.",0

        include "sys.asm"
        include "net.asm"
code_end:
VARS_END equ vp
        ASSERT code_end <= VARS
        display "code ends at ",/H,code_end,", variables end at ",/H,vp
