# Third-party notices

The PicoVerse USB network adapter (by JZZY & CLAUDE 2026, CC BY-NC-SA 4.0, see LICENSE) is
built on the work below. Their licences stay with their parts. A firmware that uses this work
has to keep these notices with its binaries and documentation.

## lib_pico_usb (USB device stack, CDC-NCM network adapter and its lwIP glue)

https://github.com/Serialcomms/lib_pico_usb_Preview, by serialcomms. Fetched by build.sh, not
copied here; it is linked into the firmware.

```
BSD 3-Clause License

Copyright (c) 2026, serialcomms

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## lwIP (TCP/IP: TCP, UDP, DNS, DHCP; altcp_tls)

From the Raspberry Pi Pico SDK (lib/lwip). BSD licence:

```
Copyright (c) 2001, 2002 Swedish Institute of Computer Science.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. The name of the author may not be used to endorse or promote products
   derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
OF SUCH DAMAGE.

```

## Mbed TLS (TLS 1.2 client)

From the Raspberry Pi Pico SDK (lib/mbedtls). Copyright The Mbed TLS Contributors. Used under
the Apache License 2.0: http://www.apache.org/licenses/LICENSE-2.0

## Raspberry Pi Pico SDK

Copyright (c) 2020 Raspberry Pi (Trading) Ltd. BSD-3-Clause.

## PicoVerse LoadROM firmware and tool

https://github.com/cristianoag/msx-picoverse-public by Cristiano Goncalves. CC BY-NC-SA 4.0.
firmware/loadrom-ncm.patch changes it; the firmware built from it stays under that licence,
non-commercial; commercial use needs the author's permission (see that project's README).

The PicoVerse 2040 firmware (firmware2040/) uses the PicoVerse 2040's bus programs
(msx_bus.pio, copied unchanged), its pin layout and its pico_sdk_import.cmake, by the same
author, under the same licence.

## ESP8266 UNAPI WiFi BIOS and firmware protocol

The WiFi BIOS (ESP8266P.ROM, in msx-picoverse-public) and the ESP-01 firmware whose request
protocol firmware/ncm/ncm_esp.c answers (https://github.com/ducasp/ESP8266-UNAPI-Firmware) are by
Oduvaldo Pavan Junior: "Usage is free as long as you publish your code changes". The changes to
the BIOS are published here (wifi-bios/).

## no-OS-FatFS-SD-SDIO-SPI-RPi-Pico

https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico by Carl J Kugler III (Apache-2.0),
used by LoadROM for the SD card. Fetched by build.sh.
