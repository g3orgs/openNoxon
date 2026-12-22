# openNoxon v0.1.1-portable.3

Vorschau für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**. Der Build heißt **openNoxon-22:53**. Das Datum im Bootloader ist **2026-12-22 22:53:00**.

- **Setup** öffnet das Hauptmenü mit vorausgewähltem Menüpunkt **Alarme**. **Home** öffnet die Wiedergabe.
- **Bildschirmschoner** hat eine eigene Helligkeit in Prozent und eine Wartezeit. Die Werte stehen am Radio unter **Einstellungen → Bildschirmschoner** und im Web unter **Uhrzeit**. Der erste Tastendruck stellt die normale Helligkeit wieder her.
- **Menüs in Bildern** zeigt die blau-weißen LCD-Ansichten und den Weg zu den wichtigsten Einstellungen. [Bebilderte Menüführung](menue-bilder.md)

## Gerätetest

Build 22:53 wurde über den Bootloader installiert. Das Radio erhielt per LAN eine DHCP-Adresse und übernahm die vorhandenen Einstellungen.

Bei laufendem MP3 dimmte das Display mit sechs Sekunden Wartezeit von 60 auf 20 Prozent und zeigte die Uhr. Der erste per UART ausgelöste Menü-Tastendruck öffnete das Hauptmenü und stellte 60 Prozent wieder her. Die MP3- und PCM-Zähler liefen über den Test hinweg weiter. Die Diagnosezähler meldeten dabei keine zusätzlichen Aussetzer oder Pufferunterläufe.

## Installation

Unter Windows 10 und 11 erstellt **BCD erstellen** die Installationsdatei per Doppelklick. Für beide Installationspakete wird das passende TerraTec-Originalpaket 6921 benötigt. Sichere bei einem Update deine Einstellungen und Sender vor dem Hochladen. [Schritt-für-Schritt-Anleitung](update.md) · [Lizenzen und Quellcode](lizenzen.md)
