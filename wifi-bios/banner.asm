; PicoVerse USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
; A patch to ESP8266P.ROM, the PicoVerse WiFi BIOS by Oduvaldo Pavan Junior.
; banner.asm - ESP8266P.ROM patch for the PicoVerse NCM firmware: the boot screen says whose
; the USB network is. Two lines more after "Quick Receive supported.", and the redraw
; (WELCOME_NEXT: HOME and line feeds) goes two lines further down to match.
CR equ 13
LF equ 10
HOME equ 11

        org #6C80
welcome_sf:
        db "Quick Receive supported.",CR,LF
        db "USB network adapter solution",CR,LF
        db "by JZZY & CLAUDE 2026",CR,LF,LF,0
welcome_next:
        db HOME,LF,LF,LF,LF,LF,LF,LF,0
