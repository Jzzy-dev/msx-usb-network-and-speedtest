# MSX USB network and speed test

The PicoVerse 2350's USB network adapter, and SPEED.COM.

**USB network adapter solution by JZZY & CLAUDE 2026**

The MSX's TCP/IP network over the USB cable of the PicoVerse 2350 cartridge, with nothing to
install on the PC. The cartridge shows up in Windows as a network adapter; the PC shares its
internet connection with it. MSX programs see the same TCP/IP UNAPI as with the cartridge's
ESP-01 WiFi, so RSS.COM, SPEED.COM and other UNAPI programs run unchanged. When the cable is
out, the cartridge switches to its ESP-01 (WiFi) by itself.

Measured with SPEED.COM on a Philips NMS 8245, from the internet (https):

| | Download | Answer time (request to first byte) |
|---|---|---|
| ESP-01 WiFi, standard firmware | 30 KB/s | ~920 ms |
| ESP-01 WiFi, this firmware | 37 KB/s | ~880 ms |
| The USB cable, this firmware | 77 KB/s, steady | 860 ms the first time, then 240 ms (the https session is reused) |

| --- | --- |
|---|---|
| <img width="1600" height="900" alt="1  PicoVerse USB" src="https://github.com/user-attachments/assets/96b0a109-3e11-4b64-9964-5115d46c5cc6" /> | <img width="1600" height="900" alt="2  PicoVerse Wifi" src="https://github.com/user-attachments/assets/20c2fee7-d524-4129-8201-c8628926549a" /> |

| --- | --- |
|---|---|
| <img width="1600" height="900" alt="3  MSXPico+ Wifi" src="https://github.com/user-attachments/assets/399f8089-61ad-40cf-9df5-8ad188089665" /> | <img width="1600" height="900" alt="4 RSS" src="https://github.com/user-attachments/assets/54d622e8-1f85-40b7-8a6e-7dfa810829e0" /> |


## How it works

* **The cartridge is the network card.** The RP2350 is a USB CDC-NCM device
  ([lib_pico_usb](https://github.com/Serialcomms/lib_pico_usb_Preview) by serialcomms), and
  runs the network itself: lwIP for TCP, UDP, DNS and DHCP, mbedTLS for https.
* **The MSX side stays the same.** The PicoVerse's WiFi BIOS (TCP/IP UNAPI by Oduvaldo Pavan
  Junior) talks to an ESP-01 running the UNAPI ESP8266 firmware. In this firmware nothing
  needs that ESP-01: core 1 answers the same requests (`firmware/ncm/ncm_esp.c`).
* **Cable out, WiFi in.** Without the USB network (no cable, the PC asleep, no address within
  15 s) the requests go to the ESP-01 unchanged; with the cable back, to USB again. The switch
  is made between two requests.
* **Faster for every UNAPI program.** Each byte the MSX reads from the cartridge makes it wait
  for the RP2350, and the BIOS's receive loop read the cartridge 8 times a byte. The patched
  BIOS copies received data with LDIR from a read window (7000h-77FFh) the firmware serves: 3
  accesses a byte, 21 Z80 cycles instead of 39. The BIOS runs from the RP2350's RAM.
* **https.** TLS 1.2 with a session kept per host (4 hosts), so a second connection to a host
  skips the key exchange. Certificates are not checked (as with the ESP-01). One TLS
  connection at a time, four connections in all, as on the ESP-01.
* **Memory.** lwIP and mbedTLS live in the 128 KB that MSX-MUSIC's table uses; that RAM is free
  in the Nextor + WiFi modes. Up to 24 KB is taken in ahead of the MSX, so the next 16 KB TLS
  record is already coming while the MSX reads the last one.
* **Boot screen.** The WiFi BIOS says "USB network adapter solution by JZZY & CLAUDE 2026".
* **Status page.** From the PC: `http://<the cartridge's address>/` (192.168.137.x) shows the
  way in use, TLS connections (and how many were resumed), the last handshake's time and
  the memory in use.

## Use

1. Flash `bin/PICOVERSE-NCM-NEXTOR.UF2` (Nextor 2.1.4 + WiFi BIOS) or
   `bin/PICOVERSE-NCM-NEXTOR-MAPPER.UF2` (the same with the 1 MB mapper). Other combinations:
   `bin/loadrom-ncm.exe` (LoadROM 2.80 with this firmware and BIOS inside), e.g. `-s3 -w`.
2. Plug the cartridge's USB into the PC and switch the MSX on. Windows 10/11 have the driver
   (UsbNcm); a new "Ethernet N" appears in `ncpa.cpl`.
3. Once: right-click the adapter that has internet > Properties > Sharing: allow other network
   users to connect through it, and choose the new Ethernet N. The cartridge gets 192.168.137.x.
4. Boot into Nextor and run your UNAPI programs. `SPEED` measures the network as MSX programs
   get it (`SPEED`, `SPEED <PC address>` for PicoAmp for Windows, `SPEED <URL>`).

No USB storage in this firmware: the port is the network. Settings from the WiFi BIOS's F1
menu (auto clock, time zone) are kept until power-off.

## PicoVerse 2040 (RP2040): network only — not tested on hardware yet

`bin/PICOVERSE2040-NCM-NETWORK.UF2` turns a PicoVerse 2040 into a network cartridge: the same
WiFi BIOS (TCP/IP UNAPI, with the receive window and the boot line) and the same network code
over the USB cable. What is different from the 2350:

* **No disk on this cartridge.** The 2040's USB port is its only one, and its Nextor uses it
  for a USB stick. Here the port is the network, so Nextor, MSX-DOS and your programs come from
  another cartridge or drive. (RSS.ROM also runs without a disk, but then has no RSS.INI.)
* **No WiFi.** The 2040 has no ESP-01: without the cable there is no network.
* **https is slower to set up.** The RP2040 (Cortex-M0+) has no fast multiply instruction, so
  the first connection to a site may take a few seconds; reused sessions stay quick.
* Download speed should be close to the 2350's: the MSX is the limit.

Flash the UF2, put the cartridge in a free slot, set up Windows' connection sharing as below,
and boot from your usual disk. One firmware, no LoadROM tool needed. Source: `firmware2040/`
(the bus programs are the PicoVerse 2040's).

## SPEED.COM

The network's speed as MSX programs get it, through the TCP/IP UNAPI (any UNAPI network:
this one, the ESP-01, others). After PicoTube's WiFi test.

    SPEED                       from the internet (speed.cloudflare.com, https)
    SPEED 192.168.2.73          from PicoAmp for Windows on that PC (port 8765)
    SPEED 192.168.137.1         the same PC over the USB cable
    SPEED http://host/file      any URL

It shows the network, the MSX's address ("the USB cable" for 192.168.137.x), the answer time
five times and where it goes (name + connect + reply), then 20 seconds of download, a bar a
second, with the average, lowest and highest, and "steady" or "in bursts". The MSX moves every
byte itself (1 KB pieces), so the cartridge's own link can be faster than this. MSX1 (40
columns) works too. Source: `speed/speed.asm`, built with the MSX RSS reader's screen and
network code (`speed/build.sh`).

## Build

`./build.sh` (see its top for what it needs) fetches the PicoVerse sources at the commit the
patch is for, lib_pico_usb and FatFS, builds the firmware, patches the BIOS, builds the
LoadROM tool with both inside and makes the UF2s. `./build.sh test` also runs the host test:
`firmware/ncm/test` speaks the ESP request protocol like the BIOS to the network code built
for the PC, against http and https servers on the same lwIP (664 checks).
`wifi-bios/test_rcvwin.c` runs the BIOS's receive code on a Z80 emulator, old and patched.

| | |
|---|---|
| `firmware/loadrom-ncm.patch` | the changes to LoadROM: the WiFi bridge to core 1, the read window, the BIOS in RAM, no TinyUSB |
| `firmware/ncm/` | the ESP-01's requests answered with lwIP/mbedTLS over USB, the switch to the ESP-01, the status page |
| `wifi-bios/` | the two BIOS patches and the script that applies them |
| `firmware2040/` | the PicoVerse 2040's network-only firmware (the BIOS from RAM, the ports, the read window; core 1 runs `firmware/ncm`) |
| `speed/` | SPEED.COM's source and build |
| `bin/` | UF2s (2350 and 2040), the LoadROM tool, the patched BIOS, SPEED.COM |

## Credits and licence

USB network adapter solution by **JZZY & CLAUDE 2026**.

This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
International License" (LICENSE), as the PicoVerse firmware it builds on. Using it, in whole or
in part, in another firmware means keeping the credit "USB network adapter solution by
JZZY & CLAUDE 2026" with the firmware, and the notices of the work it uses:

* [lib_pico_usb](https://github.com/Serialcomms/lib_pico_usb_Preview) by serialcomms (BSD-3-Clause)
* lwIP (BSD), Mbed TLS (Apache-2.0), the Raspberry Pi Pico SDK (BSD-3-Clause)
* [PicoVerse](https://github.com/cristianoag/msx-picoverse-public) LoadROM by Cristiano Goncalves (CC BY-NC-SA 4.0)
* the ESP8266 UNAPI WiFi BIOS and firmware by Oduvaldo Pavan Junior

See THIRD_PARTY_NOTICES.md.
