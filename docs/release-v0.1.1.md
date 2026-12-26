# openNoxon v0.1.1

Für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **`openNoxon-test-auto-eq`**. Das Build-Datum im Bootloader lautet **2026-12-26 17:15:01**. Die Gerätekennung und das Datum entsprechen dem geprüften Image.

## Änderungen

- Das Radio spielt WLAN-Streams mit neutralem Klang, um den Audiopfad zu entlasten. Es speichert das gewählte Klangprofil und verwendet es bei LAN-Wiedergabe. Die WLAN-Empfangstaktung berücksichtigt bei knappem PCM auch MP3. [Klang einstellen](bedienung.md#klang-einstellen) · [WLAN-Audio](wlan-audio.md)
- Die Alarmliste zeigt nach dem Neustart alle aktiven Alarmzeiten. Im Detailfenster nennt die Überschrift den Alarmplatz und bleibt beim Scrollen frei. [Alarme](bedienung.md#alarme)
- Bei erstmaliger Eingabe eines WiFi-Schlüssels bleibt der Text bis zur Übernahme sichtbar. Das Radio speichert die Zugangsdaten bei der Übernahme. Beim erneuten Öffnen ist der gespeicherte Schlüssel maskiert. [WiFi einrichten](bedienung.md#wifi-schlüssel-mit-der-fernbedienung-eingeben)

## Installation und Rückkehr

Exportiere vor dem Update die Sender und Einstellungen. Entpacke das Installationspaket und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP dazu. Die Installationsanleitung beschreibt den geprüften Upload und die Schritte zur Rückkehr auf die Original-Firmware. [Windows](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1/openNoxon-v0.1.1-windows.zip) · [macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1/openNoxon-v0.1.1-install.zip) · [Installation und Rückkehr](update.md)

| Datei | SHA-256 |
| --- | --- |
| `openNoxon.bin` | `f3184366641ad893725a5c6b16dbbc4e02c3f51128f5ef3cabf561c7097b118e` |
| `openNoxon-90elf-v1.4.bcd` | `251269e7afd3fbdf215cae1a7449ce76152a927c4c7342739b790daa2d605812` |
| `TerraTec_NOXON_90elf_Firmware_6921.zip` | `16072d8dfc2fbc542f8fc419e85c274e1aa87136d0d0c8a9a37cb39dd6a8db81` |

## Aus dem Quellpaket bauen

Das Quellpaket enthält die geprüften Abhängigkeitsarchive unter `release-deps`. Das Buildskript prüft sie gegen `release-deps/SHA256SUMS.txt`. Für den Referenzbuild kamen Clang und LLD 21.1.8 sowie ARM `libgcc` 14.2.1 zum Einsatz. Gib die Pfade zum Originalpaket und zu den ARM-EABI-newlib-Headern an. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1/openNoxon-v0.1.1-source.zip) · [ZIP-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1/SHA256SUMS.txt)

```sh
RELEASE_VERSION=v0.1.1 \
  BOARD_WEB_VERSION=openNoxon-test-auto-eq \
  BCD_TIMESTAMP=2026-12-26T17:15:01 \
  BCD_STOCK=/absoluter/pfad/TerraTec_NOXON_90elf_Firmware_6921.zip \
  ARM_C_HEADERS=/absoluter/pfad/newlib/include \
  sh tools/build-portable-release.sh release-deps ./release-output
```

Der Quellbuild benennt die BCD `openNoxon-90elf-v1.4-v0.1.1.bcd`. Sie hat denselben SHA-256-Wert wie die BCD aus den Installationspaketen. [Lizenzen](lizenzen.md)
