# openNoxon v0.1.2

Die empfohlene stabile Firmware für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht **`openNoxon-test-alarm-autosave`**. Das Build-Datum im Bootloader lautet **2026-12-27 16:51:10**.

## Alarme automatisch speichern

Am Radio entfällt die Zeile **Übernehmen**. Ein und Aus wirken sofort. Geänderte Feldwerte übernimmt das Radio beim Verlassen des Felds oder Profils oder nach zwei Sekunden Eingabepause. Stunde und Minute lassen sich mit je zwei Ziffern eingeben. Während der Wiedergabe schreibt das Radio die Einstellungen nach **Stop** in den Flash-Speicher. Im Webformular speicherst du mit **Alarm übernehmen**. [Alarme einstellen](bedienung.md#alarme)

Bei der Geräteabnahme wurde die Firmware über LAN installiert. Alle sieben Alarmwerte wurden über Serial im Alarmmenü geändert. Nach einem Neustart standen die Werte im Display und in der Geräte-API. Die anderen Alarmplätze blieben erhalten. Ein zweiter Neustart bestätigte das wiederhergestellte Originalprofil und die Anmeldung im ursprünglichen WLAN.

## WLAN-Wiedergabe

Der Release enthält die geprüften Änderungen an der WLAN-Empfangstaktung sowie die Optimierungen für AAC und die Umrechnung von 48 kHz. Der Vorläufer mit demselben Audiopfad spielte das lokale Opus-64-Testsignal 187 Sekunden ohne PCM-Lücke oder DMA-Unterlauf. Bei AAC-LC mit 192 kbit/s über WLAN treten weiterhin Aussetzer auf. [Issue #1](https://github.com/g3orgs/openNoxon/issues/1)

## Installation und Rückkehr

Exportiere vor dem Update die Sender und Einstellungen. Entpacke das Installationspaket und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP dazu. Die Installationsanleitung beschreibt den Upload über LAN und die Rückkehr zur TerraTec-Firmware. [Windows](https://github.com/g3orgs/openNoxon/releases/download/v0.1.2/openNoxon-v0.1.2-windows.zip) · [macOS und Linux](https://github.com/g3orgs/openNoxon/releases/download/v0.1.2/openNoxon-v0.1.2-install.zip) · [Installation und Rückkehr](update.md)

Der Rückwechsel von **v0.1.3-manual-ap.1** über LAN wurde am Radio bestätigt. Sender, Alarme und Netzwerkprofile blieben erhalten. Im LAN-Test lief eine lokale MP3-Datei mit 128 kbit/s bei aktivem Datencache 134 Sekunden durchgehend ohne PCM-Lücken. Nach einem Neustart der Wiedergabe per Fernbedienung folgten weitere rund 60 Sekunden ohne PCM-Lücken. [Von der WLAN-Vorabversion zurückkehren](update.md#von-der-wlan-vorabversion-zu-v012-zurückkehren)

| Datei | SHA-256 |
| --- | --- |
| `openNoxon.bin` | `fce3e7b88744975ec3b9c7e6357a59b5f4dd6eb8d1bb6f14264fe0e23ca8e996` |
| `openNoxon-90elf-v1.4.bcd` | `e3c60e3f909e3d00d011f1fcf5d30d6ca55fae979500100175b754b3729cf210` |
| `TerraTec_NOXON_90elf_Firmware_6921.zip` | `16072d8dfc2fbc542f8fc419e85c274e1aa87136d0d0c8a9a37cb39dd6a8db81` |

## Aus dem Quellpaket bauen

Das Quellpaket enthält die geprüften Abhängigkeitsarchive unter `release-deps`. Das Buildskript prüft sie gegen `release-deps/SHA256SUMS.txt`. Für den Referenzbuild kamen Clang und LLD 21.1.8 sowie ARM `libgcc` 14.2.1 zum Einsatz. Gib die Pfade zum Originalpaket und zu den ARM-EABI-newlib-Headern an. [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.2/openNoxon-v0.1.2-source.zip) · [ZIP-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.2/SHA256SUMS.txt)

```sh
RELEASE_VERSION=v0.1.2 \
  BOARD_WEB_VERSION=openNoxon-test-alarm-autosave \
  BCD_TIMESTAMP=2026-12-27T16:51:10 \
  BCD_STOCK=/absoluter/pfad/TerraTec_NOXON_90elf_Firmware_6921.zip \
  ARM_C_HEADERS=/absoluter/pfad/newlib/include \
  sh tools/build-portable-release.sh release-deps ./release-output
```

Der Quellbuild benennt die BCD `openNoxon-90elf-v1.4-v0.1.2.bcd`. Sie hat denselben SHA-256-Wert wie die BCD aus den Installationspaketen. [Lizenzen](lizenzen.md)
