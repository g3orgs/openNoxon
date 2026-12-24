# openNoxon v0.1.1-portable.10

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **openNoxon-v0.1.1-portable.10**. Das Build-Datum im Bootloader lautet **2026-12-24 10:22:00**.

## Live-Diagnose im Browser

Unter **Einstellungen → Debug** zeigt die Weboberfläche während der Wiedergabe den Codec, die Abtastraten, die Empfangsrate, die Füllstände der Audio- und TCP-Puffer sowie Zähler für Aussetzer und DMA-Unterläufe. Die Ansicht zeigt außerdem die Dekodierzeit pro Frame und den Anteil der verstrichenen Zeit, den die Firmware in Audioverarbeitung, Netzwerk und WLAN verbringt. Die Werte werden aktualisiert, solange der aufgeklappte Bereich im sichtbaren Browserfenster liegt. [Debug-Ansicht im Handbuch](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/bedienung.md#wiedergabe-und-wlan-diagnostizieren)

Am NOXON wurde die Weboberfläche über WPA2-WLAN bei gestecktem LAN-Kabel abgerufen. Bei einem lokalen AAC-Teststream lieferte die Debug-API live Empfangsrate, Pufferstände, CPU-Zeit und die Umrechnung von 48 kHz auf 44,1 kHz.

## Klangprofile

Die aus portable.9 übernommenen Profile **Normal**, **Techno**, **Rock** und **Klassik** stehen am Radio unter **Einstellungen → Klang** und im Browser unter **Wiedergabe → Klang** zur Verfügung. [Klang einstellen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/bedienung.md#klang-einstellen)

## Nachgetestet am Radio

Die offiziellen Deutschlandfunk-Streams **AAC 48 kbit/s** und **Ogg Opus 24 kbit/s** liefen mit portable.10 jeweils fünf Minuten über HTTPS im WPA2-WLAN. Die erhaltenen Debug-Messungen zeigten für beide Streams null PCM-Aussetzer und null DMA-Unterläufe. Bei Opus reagierte die Fernbedienung zeitweise nicht. AAC 48 bleibt die erste manuelle Wahl für WLAN. [Gerätetests und Messwerte](https://github.com/g3orgs/openNoxon/blob/main/docs/wlan-audio.md#https-live-streams-auf-portable10)

Ein späterer Diagnosebuild prüfte zusätzliche IR-Abfragen im Opus-Decoder. **Setup** und **i** funktionierten in einem gezielten Nachtest mit aktiver Korrektur. Die meisten längeren WLAN-Abfragepausen entfielen auf die Frame-Verarbeitung. Die Diagnose und die optionale Korrektur liegen im aktuellen Quellstand auf `main`. Die unten verlinkten Installationspakete entsprechen dem ursprünglichen Build von portable.10. Die Untersuchung von Issue #1 pausiert. [Diagnosetest im Detail](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8035404592) · [Issue #1](https://github.com/g3orgs/openNoxon/issues/1)

## Installation

Exportiere vor einem Update deine Einstellungen und Sender. Entpacke das passende Installationspaket vollständig und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. Unter Windows erzeugt **BCD erstellen** die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/openNoxon-v0.1.1-portable.10-windows.zip) · [Installationspaket für macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/openNoxon-v0.1.1-portable.10-install.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/update.md)

Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/openNoxon-v0.1.1-portable.10-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.10/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.10/docs/lizenzen.md)
