# Von der TerraTec-Firmware zu openNoxon

Diese Anleitung gilt für das **TerraTec NOXON 90elf V1.4** mit Hardware-ID **13063.2** und Bootloader **2.6856**. Du brauchst einen Computer im Heimnetz, ein LAN-Kabel für das Radio und Python **3.10 oder neuer**. [Python herunterladen](https://www.python.org/downloads/)

Notiere vor dem Wechsel deine Sender und Netzwerkeinstellungen. Wenn auf dem Radio bereits openNoxon läuft, stoppe die Wiedergabe, warte kurz und [exportiere deine Einstellungen und Sender](#vor-einem-update-von-opennoxon).

## 1. Zwei Dateien herunterladen

1. [openNoxon-Installationspaket herunterladen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.1/openNoxon-v0.1.1-portable.1-install.zip). Entpacke die Datei und öffne den Ordner `openNoxon-v0.1.1-portable.1-install`.
2. [TerraTec-Originalpaket 6921 herunterladen](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip). Lege die ZIP-Datei **ungeöffnet** in diesen Ordner. Dort solltest du jetzt `openNoxon.bin`, den Unterordner `tools` und `TerraTec_NOXON_90elf_Firmware_6921.zip` sehen.

## 2. Die Datei für das Radio erstellen

**Windows** · Öffne den Ordner im Explorer. Klicke oben auf die Adressleiste mit dem Ordnerpfad, tippe `cmd` und drücke die Eingabetaste. Kopiere diese Zeile in das schwarze Fenster und drücke erneut die Eingabetaste.

```bat
py -3 tools\prepare-bcd.py "TerraTec_NOXON_90elf_Firmware_6921.zip"
```

**macOS und Linux** · Öffne das Terminal. Tippe `cd` gefolgt von einem Leerzeichen. Ziehe den entpackten openNoxon-Ordner aus der Dateiverwaltung ins Terminal und drücke die Eingabetaste. Unter Linux kannst du den Ordner auch mit **Im Terminal öffnen** öffnen, sofern deine Dateiverwaltung das anbietet. Füge dann diese Zeile ein und drücke die Eingabetaste.

```sh
python3 tools/prepare-bcd.py "TerraTec_NOXON_90elf_Firmware_6921.zip"
```

**Ergebnis** · Im selben Ordner liegt jetzt **`openNoxon-90elf-v1.4.bcd`**. Das Skript prüft beide Pakete beim Erstellen. Wenn eine Fehlermeldung erscheint, prüfe zuerst, ob du das Terminal im richtigen Ordner geöffnet hast, der Name der TerraTec-ZIP genau stimmt und Python installiert ist. Falls du die BCD erneut erstellen willst, verschiebe die vorhandene BCD vorher aus dem Ordner.

## 3. Die Update-Seite des Radios öffnen

1. Verbinde das Radio per **LAN-Kabel** mit dem Router. Dein Computer kann per WLAN oder LAN mit demselben Heimnetz verbunden sein.
2. Schalte das Radio hinten am Netzschalter aus. Halte die **Reset-Taste** gedrückt und schalte das Radio wieder ein. **Lass Reset etwa eine Sekunde nach dem Einschalten los.** Längeres Drücken kann Einstellungen löschen.
3. Warte ungefähr 30 Sekunden. Suche das Radio in der Geräteliste deines Routers und notiere seine **IP-Adresse am LAN-Kabel**. Sie kann von der bisherigen WLAN-Adresse abweichen.
4. Öffne im Browser `http://<LAN-IP>/1000/bl_firmware_update.asp` mit der Adresse aus der Routerliste. Hat dein Radio zum Beispiel die Adresse `192.168.1.23`, gibst du `http://192.168.1.23/1000/bl_firmware_update.asp` ein. Die Seite heißt **Firmware Update**. Sie gehört zum Bootloader, dem eingebauten Update-Modus des Radios.

## 4. openNoxon installieren

1. Wähle auf der Seite **Firmware Update** die erzeugte Datei **`openNoxon-90elf-v1.4.bcd`** aus und klicke **Upload**.
2. Prüfe, ob unter **New Firmware** der Name `openNoxon-90elf-v1.4.bcd` steht und unter **New Firmware Date** für dieses Paket `2026-12-22 18:35:00` angezeigt wird. Die Versionsnummer `36.6921` ist im Update-Modus normal. Klicke dann **Ok**.
3. **Lass das Radio eingeschaltet und das LAN-Kabel stecken, bis das Radio von selbst neu startet.**
4. Unter **Einstellungen → About** steht anschließend **openNoxon-18:35**. Unter **Einstellungen → Netzwerk** findest du die IP-Adresse für die openNoxon-Weboberfläche. Die LAN-MAC übernimmt openNoxon automatisch vom Radio.

[Handbuch für die Bedienung](bedienung.md)

## Vor einem Update von openNoxon

Öffne in der openNoxon-Weboberfläche **Geräteinfo → Einstellungen exportieren** und **Sender → CSV exportieren**. Die JSON-Datei dient als Nachschlagehilfe für die Einstellungen. Die Senderliste kannst du per CSV wieder importieren. Halte WiFi- und MQTT-Kennwörter separat bereit.

## Wenn die Update-Seite fehlt

Prüfe, ob das LAN-Kabel steckt und der Router das Radio in seiner Geräteliste zeigt. Verwende die dort angezeigte IP-Adresse und beginne die Browseradresse mit `http://`. Wenn kein Update läuft, kannst du den kurzen Reset aus Schritt 3 wiederholen.

## Zurück zur Original-Firmware

Entpacke für die Rückkehr das TerraTec-Originalpaket. Öffne die Update-Seite wie in Schritt 3. Wähle beim Upload **`TerraTec_NOXON_90elf_Firmware_6921.bcd`** aus dem entpackten Originalpaket. Prüfe den Dateinamen unter **New Firmware**, klicke **Ok** und warte auf den automatischen Neustart. Richte Netzwerk und Sender danach bei Bedarf wieder ein.

[Anleitung für den Bau aus dem Quellcode](../firmware/open/standalone/README.md#release-für-ein-noxon-90elf-v14-bauen)
