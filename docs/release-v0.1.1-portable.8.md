# openNoxon v0.1.1-portable.8

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **openNoxon-v0.1.1-preview.dlf4**. Das Build-Datum im Bootloader lautet **2026-12-23 17:57:55**.

## Änderungen

- **Klangregler.** Bass und Höhen lassen sich am Radio und im Webinterface getrennt von −6 bis +6 dB einstellen. Änderungen werden während der Wiedergabe sanft eingeblendet. [Klang einstellen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.8/docs/bedienung.md#klang-einstellen)
- **AAC mit 48 kHz und Ogg Opus.** Die Firmware rechnet beide auf die 44,1 kHz des Audioausgangs um. Ogg Opus funktioniert als direkte HTTP(S)-Adresse und als M3U-Eintrag, einschließlich Weiterleitungen. [Deutschlandfunk hinzufügen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.8/docs/bedienung.md#deutschlandfunk-mit-aac-oder-opus-hinzufügen)
- **Einstellungen speichern.** Der Firmware-Treiber misst Zeitlimits für den Flash-Speicher mit einem fortlaufenden Hardwarezähler.

## Tests am NOXON

- **LAN.** Deutschlandfunk AAC mit 192 kbit/s und Opus mit 64 kbit/s liefen jeweils mindestens eine Minute ohne gezählte Aussetzer. Bei Opus reagierten **Setup** und **i** auf der Originalfernbedienung sofort.
- **WiFi.** Sunshine Live AAC lief 40 Sekunden ohne gezählte Aussetzer. **Setup** und **i** reagierten sofort.
- **Bekannte Einschränkung.** Bei den beiden Deutschlandfunk-Streams traten über WiFi auch mit größerem Empfangspuffer noch Audioaussetzer auf. Beim Opus-Test reagierte mindestens eine Taste verzögert. Für die beiden Deutschlandfunk-Varianten ist LAN der geprüfte Wiedergabeweg.

## Installation

Exportiere vor einem Update deine Einstellungen und Sender. Entpacke das passende Installationspaket vollständig und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. Unter Windows erzeugt **BCD erstellen** die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.8/openNoxon-v0.1.1-portable.8-windows.zip) · [Installationspaket für macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.8/openNoxon-v0.1.1-portable.8-install.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.8/docs/update.md)

Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.8/openNoxon-v0.1.1-portable.8-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.8/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.8/docs/lizenzen.md)
