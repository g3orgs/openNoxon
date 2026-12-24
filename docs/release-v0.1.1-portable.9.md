# openNoxon v0.1.1-portable.9

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **openNoxon-v0.1.1-portable.9**. Das Build-Datum im Bootloader lautet **2026-12-24 08:17:00**.

## Klangprofile

Die vier Profile stehen am Radio unter **Einstellungen → Klang** und im Browser unter **Wiedergabe → Klang**. Bass und Höhen lassen sich danach weiterhin einzeln einstellen. [Klang einstellen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.9/docs/bedienung.md#klang-einstellen) · [Issue #2](https://github.com/g3orgs/openNoxon/issues/2)

| Profil | Bass | Höhen |
| --- | ---: | ---: |
| Normal | 0 dB | 0 dB |
| Techno | +4 dB | +2 dB |
| Rock | +2 dB | +3 dB |
| Klassik | 0 dB | +1 dB |

## Deutschlandfunk über WLAN

Bei 48-kHz-Wiedergabe füllt die Firmware den PCM-Puffer bei knapper Reserve früher nach. Bereits erkannte Fernbedienungsbefehle verarbeitet sie zwischen den Netzwerkschritten.

In der Offline-Simulation liefen die AAC- und Opus-Teststreams bei gebündeltem Empfang im Sekundentakt ohne gezählte Aussetzer. Eine erzwungene Dekodierpause verursachte trotz gefülltem Empfangspuffer bei beiden Formaten einen Aussetzer. Ein separater Test bestätigte, dass die Firmware die simulierten Befehle **Setup** und **i** bei Abschluss des jeweiligen Netzwerkaufrufs verarbeitet. [Messwerte und Simulation](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.9/docs/wlan-audio.md)

**Issue #1 bleibt offen.** Ob portable.9 die Deutschlandfunk-Aussetzer und die verzögerte Fernbedienung bei Opus im echten WLAN behebt, ist am Gerät noch zu prüfen. Für beide Deutschlandfunk-Streams bleibt LAN der am Gerät geprüfte Wiedergabeweg. [Issue #1](https://github.com/g3orgs/openNoxon/issues/1)

## Installation

Exportiere vor einem Update deine Einstellungen und Sender. Entpacke das passende Installationspaket vollständig und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. Unter Windows erzeugt **BCD erstellen** die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.9/openNoxon-v0.1.1-portable.9-windows.zip) · [Installationspaket für macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.9/openNoxon-v0.1.1-portable.9-install.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.9/docs/update.md)

Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.9/openNoxon-v0.1.1-portable.9-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.9/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.9/docs/lizenzen.md)
