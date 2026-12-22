# Firmware und Wiederherstellung

Diese Anleitung gilt für das TerraTec **NOXON 90elf V1.4**, Hardware-ID **13063.2**, mit Bootloader **2.6856**.

## Firmware für dein Radio bauen

Das Build-Archiv unter Releases enthält den Quellstand und die Build-Skripte. Mit `sha256sum -c SHA256SUMS.txt` kannst du die heruntergeladenen Dateien prüfen. Die installierbare BCD erzeugst du lokal. Der Bootloader erwartet einen Container mit Konfiguration und Ressourcen aus dem TerraTec-Paket 6921, und openNoxon verwendet die LAN-MAC-Adresse deines Radios. [openNoxon-Releases](https://github.com/g3orgs/openNoxon/releases)

Die ZIP-Datei des Herstellerpakets 6921 hat die erwartete SHA-256-Prüfsumme `16072d8dfc2fbc542f8fc419e85c274e1aa87136d0d0c8a9a37cb39dd6a8db81`. [TerraTec-Originalpaket 6921 herunterladen](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip)

Bereite Clang und LLVM für ARM926, die ARM-C-Header samt Softfloat-`libgcc.a`, lwIP, einen ARM-Build von libmad, BearSSL und die OpenFWWF-Dateien vor. Die Pfade und Schritte stehen in der [Build-Anleitung](../firmware/open/standalone/README.md#release-für-ein-noxon-90elf-v14-bauen).

Rufe aus dem entpackten Quellbaum das Release-Ziel auf. Die LAN-MAC findest du in der Geräteliste des Routers, während das Radio per Netzwerkkabel verbunden ist. Setze `RADIO_LAN_MAC` auf die zwölf Hexziffern dieser Adresse ohne Trennzeichen. Der absolute Pfad für `BCD_STOCK` zeigt auf dein lokales TerraTec-Paket 6921 als ZIP oder BCD. Verwende absolute Pfade zu den zuvor vorbereiteten Build-Abhängigkeiten.

```sh
make -C firmware/open/standalone release \
  RELEASE_VERSION=v0.1.1-preview.1810 \
  BOARD_WEB_VERSION=openNoxon-v0.1.1p1 BCD_TIMESTAMP=2026-12-22T18:20:00 \
  BOARD_MAC="$RADIO_LAN_MAC" \
  BCD_STOCK=/pfad/zur/TerraTec_NOXON_90elf_Firmware_6921.zip \
  ARM_C_HEADERS="$ARM_C_HEADERS" LIBMAD_DIR="$LIBMAD_DIR" \
  BEARSSL_DIR="$BEARSSL_DIR" BOARD_WLAN_FW_DIR="$BOARD_WLAN_FW_DIR"
```

Für dieses Beispiel liegt die Upload-Datei danach unter `firmware/open/standalone/build/openNoxon-90elf-v1.4-v0.1.1-preview.1810.bcd`. Die Build-Ausgabe nennt die SHA-256-Prüfsumme dieser gerätespezifischen Datei.

## Vor dem Update

1. Stoppe die Wiedergabe und warte kurz, damit das Radio ausstehende Einstellungen speichern kann.
2. Sichere auf der openNoxon-Webseite **Geräteinfo → Einstellungen exportieren** als JSON und **Sender → CSV exportieren**. Halte deine WiFi- und MQTT-Kennwörter separat bereit. Die JSON-Datei hilft dir, Einstellungen bei Bedarf von Hand einzutragen. Die Senderliste lässt sich per CSV wieder importieren.
3. Halte für die Wiederherstellung das passende TerraTec-Originalpaket **6921** für dein NOXON 90elf bereit. Wenn du bereits auf der Hersteller-Firmware bist, notiere dort deine Geräteeinstellungen und Sender.

## Über den Bootloader installieren

1. Verbinde das Radio per **LAN-Kabel** mit dem Router. Öffne die Update-Seite später von einem Rechner im selben Heimnetz aus.
2. Schalte das Radio am rückseitigen Netzschalter aus. Halte **Reset** am ausgeschalteten Gerät gedrückt und schalte es mit gedrückter Taste ein.
3. **Lass Reset etwa eine Sekunde nach dem Einschalten los.** Längeres Drücken kann Einstellungen löschen.
4. Warte auf die DHCP-Zuweisung. Prüfe die aktuelle LAN-IP des Radios in der Geräteliste des Routers und öffne `http://<LAN-IP>/1000/bl_firmware_update.asp` mit der ermittelten Adresse.
5. Lade unter **Firmware Update** die erzeugte `.bcd`-Datei hoch. Prüfe Modell und Build-Datum im Bestätigungsdialog gegen den vorgesehenen Build. Der Paketheader verwendet weiterhin die TerraTec-Buildnummer 6921. Bestätige erst nach der Prüfung.
6. **Lass das Radio bis zum automatischen Neustart eingeschaltet.** Öffne danach **Einstellungen → About**, um den Firmwarestand zu prüfen. Die aktuelle IP-Adresse findest du unter **Einstellungen → Netzwerk**.

## Zurück zur Original-Firmware

Ist der Bootloader erreichbar, kannst du denselben LAN- und Kurzreset-Ablauf mit der originalen, entpackten TerraTec-`.bcd` für das NOXON 90elf wiederholen. Die Wiederherstellung auf Version 6921 wurde auf dem Projektgerät erprobt. Richte danach dein Netzwerk und deine Sender bei Bedarf erneut ein.

Wenn die Bootloader-Seite nach dem Kurzreset fehlt, prüfe das LAN-Kabel, die DHCP-Geräteliste und die aktuelle LAN-IP. Wiederhole den Kurzreset erst, wenn kein Schreibvorgang läuft. Die Wiederherstellung per Webseite setzt einen funktionsfähigen Bootloader voraus.

[Bedienung von openNoxon](bedienung.md)
