# Firmware und Wiederherstellung

Diese Anleitung gilt für das TerraTec **NOXON 90elf V1.4**, Hardware-ID **13063.2**, mit Bootloader **2.6856**.

## BCD aus dem Installationspaket erzeugen

1. Entpacke `openNoxon-v0.1.1-portable.1-install.zip`. Die fertige openNoxon-Anwendung ist im Archiv enthalten. [openNoxon-Releases](https://github.com/g3orgs/openNoxon/releases)
2. Lade das Originalpaket **6921** für das NOXON 90elf herunter. Das Skript kann dessen ZIP oder die entpackte BCD lesen. [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip)
3. Führe im entpackten openNoxon-Ordner mit Python 3 den folgenden Befehl aus. Gib den Pfad zu deinem Originalpaket an. Unter Windows kannst du `py -3` anstelle von `python3` verwenden.

```sh
python3 tools/prepare-bcd.py /pfad/zur/TerraTec_NOXON_90elf_Firmware_6921.zip
```

Das Ergebnis ist `openNoxon-90elf-v1.4.bcd`. Das Skript verifiziert das Herstellerpaket und die erzeugte BCD. openNoxon übernimmt die LAN-MAC beim Start aus den dauerhaften Geräteparametern. Die BCD enthält die TerraTec-Konfiguration und Ressourcen aus dem lokalen Originalpaket.

Für einen vollständigen Neubau stehen Quellcode, Abhängigkeiten und Buildskripte zur Verfügung. [Anleitung für den ARM926-Build](../firmware/open/standalone/README.md#release-für-ein-noxon-90elf-v14-bauen)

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
