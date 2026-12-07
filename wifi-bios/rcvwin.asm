; PicoVerse USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
; A patch to ESP8266P.ROM, the PicoVerse WiFi BIOS by Oduvaldo Pavan Junior.
; rcvwin.asm - ESP8266P.ROM patch for the PicoVerse NCM firmware: TCP_RCV's data with
; LDIR from a read window (7000h-77FFh: every read there gives the next received byte),
; when the status port says the window is there (bit 5, with quick receive, bit 3).
; Entered from 5855h (in place of "ld b,e / dec de / inc d"): DE = count, HL = destination.
MEM_IN_STS_PORT  equ #7F07
WINDOW           equ #7000
OLD_LOOP         equ #5858
RETRY_QRCV       equ #577C
BCRESTORE        equ #5A9E

        org #6C00
rcv:    ld a,(MEM_IN_STS_PORT)
        and #28
        cp #28
        jr nz,.old
.next:  ld a,d
        or e
        jr z,.end
        push de
        ld b,d
        ld c,e
        ld a,b
        cp 8                    ; no more than 2 KB at a time (the window)
        jr c,.n
        ld bc,2048
.n:     push bc
        ex de,hl                ; DE = destination
        ld hl,WINDOW
        ldir
        ex de,hl                ; HL = destination, moved on
        pop bc
        ex (sp),hl              ; HL = count left
        or a
        sbc hl,bc
        ex de,hl                ; DE = count left
        pop hl
        jr .next
.end:   ld a,(MEM_IN_STS_PORT)
        bit 4,a                 ; underrun: ask again, as the old loop
        jp nz,RETRY_QRCV
        call BCRESTORE
        ld hl,0
        xor a
        ret
.old:   ld b,e
        dec de
        inc d
        jp OLD_LOOP
