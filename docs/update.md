# Von der TerraTec-Firmware zu openNoxon

Diese Anleitung installiert die empfohlene stabile Firmware **v0.1.2** auf dem **TerraTec NOXON 90elf V1.4** mit Hardware-ID **13063.2** und Bootloader **2.6856**. Du brauchst einen Computer im Heimnetz und ein LAN-Kabel für das Radio.

Notiere vor dem Wechsel deine Sender und Netzwerkeinstellungen. Wenn auf dem Radio bereits openNoxon läuft, stoppe die Wiedergabe, warte kurz und [exportiere deine Einstellungen und Sender](#vor-einem-update-von-opennoxon).

## 1. Zwei Dateien herunterladen

1. Lade das passende openNoxon-Paket herunter und entpacke es vollständig.
   - **Windows 10 oder 11** · Im Explorer mit der rechten Maustaste auf die ZIP-Datei klicken und **Alle extrahieren** wählen. Dann den Ordner mit **BCD erstellen** öffnen. [Windows-Paket herunterladen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.2/openNoxon-v0.1.2-windows.zip)
   - **macOS oder Linux** · Das ZIP entpacken und den Ordner `openNoxon-v0.1.2-install` öffnen. [Installationspaket herunterladen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.2/openNoxon-v0.1.2-install.zip)
2. Lade die Datei `TerraTec_NOXON_90elf_Firmware_6921.zip` herunter. Lege sie **als ZIP-Datei** in den entpackten openNoxon-Ordner. Dort liegt auch `openNoxon.bin`. [TerraTec-Originalpaket 6921 herunterladen](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip)

## 2. Die Datei für das Radio erstellen

**Windows** · Doppelklicke im entpackten Ordner auf **BCD erstellen** (`BCD erstellen.cmd`). Warte, bis im Fenster **Fertig** steht. Alles Nötige ist im Windows-Paket enthalten. Du kannst direkt mit Schritt 3 weitermachen.

**macOS und Linux** · Für diesen Weg brauchst du Python **3.10 oder neuer**. Öffne das Terminal. Tippe `cd` mit einem Leerzeichen dahinter, ziehe den entpackten openNoxon-Ordner aus der Dateiverwaltung ins Terminal und drücke die Eingabetaste. Unter Linux kannst du den Ordner auch mit **Im Terminal öffnen** öffnen. Füge dann die folgende Zeile ein und drücke die Eingabetaste. [Python herunterladen](https://www.python.org/downloads/)

```sh
python3 tools/prepare-bcd.py "TerraTec_NOXON_90elf_Firmware_6921.zip"
```

**Ergebnis** · Im selben Ordner liegt jetzt **`openNoxon-90elf-v1.4.bcd`**. Falls das Originalpaket fehlt, prüfe den Ordner und den genauen Namen der TerraTec-ZIP. Falls du die BCD erneut erstellen willst, verschiebe die vorhandene BCD vorher aus dem Ordner.

Die lokal erstellte BCD verwendet den **Dateikopf (Header)** der TerraTec-Firmware 6921 als Vorlage. Sie übernimmt deren **Werkskonfiguration** und **Ressourcenblock** unverändert und ersetzt die ursprüngliche Anwendung durch openNoxon. Die GPL von openNoxon räumt keine Nutzungs- oder Weitergaberechte an den übernommenen TerraTec-Bestandteilen ein. [Lizenzen und Quellcode](lizenzen.md)

## 3. Die Update-Seite des Radios öffnen

1. Verbinde das Radio per **LAN-Kabel** mit dem Router. Dein Computer kann per WLAN oder LAN mit demselben Heimnetz verbunden sein.
2. Schalte das Radio hinten am Netzschalter aus. Halte die **Reset-Taste** gedrückt und schalte das Radio wieder ein. **Lass Reset etwa eine Sekunde nach dem Einschalten los.** Längeres Drücken kann Einstellungen löschen.
3. Warte ungefähr 30 Sekunden. Suche das Radio in der Geräteliste deines Routers und notiere seine **IP-Adresse am LAN-Kabel**. Sie kann von der bisherigen WLAN-Adresse abweichen.
4. Öffne im Browser `http://<LAN-IP>/1000/bl_firmware_update.asp` mit der Adresse aus der Routerliste. Hat dein Radio zum Beispiel die Adresse `192.168.1.23`, gibst du `http://192.168.1.23/1000/bl_firmware_update.asp` ein. Die Seite heißt **Firmware Update**. Sie gehört zum Bootloader, dem eingebauten Update-Modus des Radios.

## 4. openNoxon installieren

1. Wähle auf der Seite **Firmware Update** die erzeugte Datei **`openNoxon-90elf-v1.4.bcd`** aus und klicke **Upload**.
2. Prüfe vor **Ok** den Dateinamen `openNoxon-90elf-v1.4.bcd` unter **New Firmware** und das Build-Datum aus den [Release-Notes](release-v0.1.2.md) unter **New Firmware Date**. Die Versionsnummer `36.6921` ist im Update-Modus normal. Wenn die Bestätigungsseite unvollständig lädt oder abweichende Daten zeigt, lade die Seite erneut und prüfe sie vor dem Schreiben.
3. **Lass das Radio eingeschaltet und das LAN-Kabel stecken, bis das Radio von selbst neu startet.**
4. Unter **Einstellungen → About** steht anschließend der openNoxon-Build aus den Release-Notes. Unter **Einstellungen → Netzwerk** findest du die IP-Adresse für die openNoxon-Weboberfläche. Die LAN-MAC übernimmt openNoxon automatisch vom Radio.

[Handbuch für die Bedienung](bedienung.md)

## Vor einem Update von openNoxon

Öffne in der openNoxon-Weboberfläche **Geräteinfo → Einstellungen exportieren** und **Sender → CSV exportieren**. Die JSON-Datei dient als Nachschlagehilfe für die Einstellungen. Die Senderliste kannst du per CSV wieder importieren. Halte WiFi- und MQTT-Kennwörter separat bereit.

## Von der WLAN-Vorabversion zu v0.1.2 zurückkehren

Stoppe die Wiedergabe und exportiere die Einstellungen und Sender wie oben beschrieben. Erstelle mit den v0.1.2-Downloads aus Schritt 1 die BCD und installiere sie über LAN nach den Schritten 2 bis 4. Prüfe vor **Ok** im Bootloader **New Firmware Date** auf **2026-12-27 16:51:10**. Unter **Einstellungen → About** steht nach dem Neustart `openNoxon-test-alarm-autosave`.

Dieser Rückwechsel von **v0.1.3-manual-ap.1** wurde am NOXON 90elf geprüft. Sender, Alarme und Netzwerkprofile waren nach dem Neustart vorhanden. [Release-Notes und Prüfsummen](release-v0.1.2.md)

## Wenn die Update-Seite fehlt

Prüfe, ob das LAN-Kabel steckt und der Router das Radio in seiner Geräteliste zeigt. Verwende die dort angezeigte IP-Adresse und beginne die Browseradresse mit `http://`. Wenn kein Update läuft, kannst du den kurzen Reset aus Schritt 3 wiederholen.

## Zurück zur Original-Firmware

Entpacke für die Rückkehr das TerraTec-Originalpaket. Öffne die Update-Seite wie in Schritt 3. Wähle beim Upload **`TerraTec_NOXON_90elf_Firmware_6921.bcd`** aus dem entpackten Originalpaket. Prüfe den Dateinamen unter **New Firmware**, klicke **Ok** und warte auf den automatischen Neustart. Richte Netzwerk und Sender danach bei Bedarf wieder ein.

[Anleitung für den Bau aus dem Quellcode](../firmware/open/standalone/README.md#release-für-ein-noxon-90elf-v14-bauen)
