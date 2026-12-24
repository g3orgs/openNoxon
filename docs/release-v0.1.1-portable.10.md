# openNoxon v0.1.1-portable.10

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **openNoxon-v0.1.1-portable.10**. Das Build-Datum im Bootloader lautet **2026-12-24 10:22:00**.

## Live-Diagnose im Browser

Unter **Einstellungen → Debug** zeigt die Weboberfläche während der Wiedergabe den Codec, die Abtastraten, die Empfangsrate, die Füllstände der Audio- und TCP-Puffer sowie Zähler für Aussetzer und DMA-Unterläufe. Die Ansicht zeigt außerdem die Dekodierzeit pro Frame und den Anteil der verstrichenen Zeit, den die Firmware in Audioverarbeitung, Netzwerk und WLAN verbringt. Die Werte werden aktualisiert, solange der aufgeklappte Bereich im sichtbaren Browserfenster liegt. [Debug-Ansicht im Handbuch](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/bedienung.md#wiedergabe-und-wlan-diagnostizieren)

Am NOXON wurde die Weboberfläche über WPA2-WLAN bei gestecktem LAN-Kabel abgerufen. Bei einem lokalen AAC-Teststream lieferte die Debug-API live Empfangsrate, Pufferstände, CPU-Zeit und die Umrechnung von 48 kHz auf 44,1 kHz.

## Deutschlandfunk über WLAN

Der NOXON spielte mit **portable.9** beide lokalen 48-kHz-Stereo-Teststreams je fünf Minuten über WPA2-WLAN und HTTP ab.

| Teststream | PCM-Aussetzer | DMA-Neustarts |
| --- | ---: | ---: |
| AAC-LC mit 48 kbit/s | 0 | 0 |
| Ogg Opus mit 24 kbit/s | 0 | 26 |

Beim AAC-Test leerte sich der komprimierte Empfangspuffer gegen Ende. AAC mit 48 kbit/s ist damit ein vorläufiger Kandidat zum manuellen Ausprobieren. [Gerätetests und Messwerte](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/wlan-audio.md#dauertest-mit-niedrigen-bitraten-auf-portable9)

**Issue #1 bleibt offen.** Für Deutschlandfunk-Livestreams über HTTPS stehen der WLAN-Dauertest am Radio und der Test der Fernbedienung bei Opus weiterhin aus. Für die Varianten mit höherer Bitrate bleibt LAN der am Gerät geprüfte Wiedergabeweg. [Issue #1](https://github.com/g3orgs/openNoxon/issues/1)

## Installation

Exportiere vor einem Update deine Einstellungen und Sender. Entpacke das passende Installationspaket vollständig und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. Unter Windows erzeugt **BCD erstellen** die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/openNoxon-v0.1.1-portable.10-windows.zip) · [Installationspaket für macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/openNoxon-v0.1.1-portable.10-install.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/update.md)

Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/openNoxon-v0.1.1-portable.10-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/lizenzen.md)
