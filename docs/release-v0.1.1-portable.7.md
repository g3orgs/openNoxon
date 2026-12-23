# openNoxon v0.1.1-portable.7

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **openNoxon-v0.1.1-preview.aac4**. Das Build-Datum im Bootloader lautet **2026-12-23 16:57:14**.

## AAC-Streams und Fernbedienung

- **AAC über HTTP und HTTPS.** Die Firmware spielt AAC-LC und HE-AAC v1 im ADTS-Format mit 44,1 kHz Ausgabe ab. Du kannst einen direkten Stream oder eine M3U-Playlist als eigenen Sender speichern. Das Feld für die Stream-Adresse ist in allen vier Sprachen entsprechend beschriftet. [Sunshine Live mit AAC hinzufügen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.7/docs/bedienung.md#sunshine-live-mit-aac-hinzufügen)
- **AAC-Ausgabe auf dem NOXON.** Für AAC plant die Firmware die Audioausgabe mit 4 ms Vorlauf. Überschreitet die SBR-Berechnung ihr Zeitbudget, spielt das Radio den AAC-LC-Kern desselben Streams mit 44,1 kHz und reduzierter Höhenbandbreite weiter.
- **Absolut Relax.** Enthält die gespeicherte M3U dieser Station nur AAC, verwendet das Radio weiterhin die offizielle MP3-Adresse.
- **Fernbedienung.** Die IR-Abtastung wurde überarbeitet, damit die Fernbedienung auch während der AAC-Wiedergabe reagiert.

## Am NOXON getestet

- **LAN.** Die gespeicherte M3U-Adresse `https://stream.sunshine-live.de/live/aac-64/&utm_source=radio.menu/play.m3u` startete Sunshine Live mit 64 kbit/s über HTTPS als HE-AAC v1. Die Wiedergabe lief 60 Sekunden ohne Aussetzer. UART meldete in der Messminute keine neuen Audiolücken, Unterläufe oder verspäteten Pakete. Anschließend lief der MP3-Vergleich zehn Sekunden. Die Bedienung mit der echten IR-Fernbedienung wurde am Radio bestätigt.
- **WiFi.** Bei abgezogenem LAN-Kabel meldete der NOXON die WPA2-Verbindung auf Kanal 1 und erhielt per DHCP eine IP-Adresse. Sunshine Live AAC lief 60 Sekunden über die gespeicherte HTTPS-M3U. UART meldete keine Audiolücken, Unterläufe oder verspäteten Pakete. Während der Wiedergabe dekodierte UART zwei unterschiedliche NEC-Befehle. Im Hörtest reagierten die Tasten sofort und der Klang blieb sauber.

## Installation

Exportiere vor einem Update die Einstellungen und gespeicherten Sender. Entpacke das Windows-Paket vollständig und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. **BCD erstellen** erzeugt die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.7/openNoxon-v0.1.1-portable.7-windows.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.7/docs/update.md)

Für macOS und Linux gibt es ein separates Installationspaket. Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Installationspaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.7/openNoxon-v0.1.1-portable.7-install.zip) · [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.7/openNoxon-v0.1.1-portable.7-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.7/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.7/docs/lizenzen.md)
