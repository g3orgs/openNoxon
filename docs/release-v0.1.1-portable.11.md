# openNoxon v0.1.1-portable.11

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **openNoxon-v0.1.1-portable.11**. Das Build-Datum im Bootloader lautet **2026-12-24 15:18:00**.

Die Firmware-Pakete enthalten die Klangprofile **Normal**, **Techno**, **Rock** und **Klassik** sowie die Live-Diagnose unter **Einstellungen → Debug** im Browser. Das Quellpaket enthält zusätzlich die UART-Messung der IR-Abfragepausen und die zusätzlichen SILK-Abfragen als Build-Optionen `BOARD_IR_DIAG=1` und `--silk-service`. In den regulären Installationspaketen sind diese beiden Optionen aus. [Debug-Ansicht im Handbuch](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.11/docs/bedienung.md#wiedergabe-und-wlan-diagnostizieren) · [Opus-Diagnose bauen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.11/firmware/open/codec/README.md#zusätzliche-abfragen-in-silk-und-hybrid-messen)

## WLAN-Teststand am Radio

Auf **portable.10** liefen die offiziellen Deutschlandfunk-Streams **AAC 48 kbit/s** und **Ogg Opus 24 kbit/s** jeweils fünf Minuten über HTTPS im WPA2-WLAN. Das LAN-Kabel blieb gesteckt. Die 61 AAC- und 58 Opus-Debug-Abfragen zeigten null PCM-Aussetzer und null DMA-Unterläufe. Bei Opus reagierte die Fernbedienung zeitweise nicht. AAC 48 bleibt die erste manuelle Wahl für WLAN. [Gerätetests und Messwerte](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.11/docs/wlan-audio.md#https-live-streams-auf-portable10)

Im separaten Diagnosebuild verkürzten die zusätzlichen SILK-Abfragen die längste Opus-Pause im A/B-Test von 3,45 auf 0,61 ms. Im 45-Sekunden-Nachtest mit aktiver Korrektur öffnete **Setup** das Menü und **i** zeigte die Uhr. Dabei entfielen 1.725 der 1.728 WLAN-Pausen über 0,5 ms auf die Frame-Verarbeitung. **Issue #1 bleibt vorerst offen.** [A/B-Vergleich](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8033358407) · [Nachtest am Radio](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8035404592) · [Issue #1](https://github.com/g3orgs/openNoxon/issues/1)

## Installation

Exportiere vor einem Update deine Einstellungen und Sender. Entpacke das passende Installationspaket und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. Unter Windows erzeugt **BCD erstellen** die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.11/openNoxon-v0.1.1-portable.11-windows.zip) · [Installationspaket für macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.11/openNoxon-v0.1.1-portable.11-install.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.11/docs/update.md)

Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.11/openNoxon-v0.1.1-portable.11-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.11/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.11/docs/lizenzen.md)
