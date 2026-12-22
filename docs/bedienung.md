# openNoxon bedienen

## Radio und Fernbedienung

Beim Start erscheint das openNoxon-Logo drei Sekunden lang.

Unter **Internetradio** wählst du einen Sender mit ↑ oder ↓. **Play** oder **OK** startet die Wiedergabe. Im Menü bestätigt **Play** die Auswahl. **Stations** öffnet die Senderliste, **Setup** die Einstellungen.

- **Favoriten** · In der Senderliste markiert oder entfernt der lachende Smiley einen Favoriten. Ein Herz erscheint vor dem Namen. **FAV** öffnet die Favoritenliste.
- **Senderspeicher** · Am Gerät sind 1 bis 5 erreichbar, mit der Fernbedienung und der Webseite 1 bis 9. Ein kurzer Druck ruft den Platz auch aus einem anderen Menü auf. In Text- und Zahlenfeldern dienen die Ziffern zur Eingabe. Zum Belegen auf der Fernbedienung **Store 0–9** und dann die gewünschte Ziffer drücken.
- **Uhr** · **i** zeigt die große Uhr. Oben erscheinen Nummern und Uhrzeiten der aktiven Alarme. Unten stehen das Wiedergabe- oder Stoppsymbol, bei laufender Wiedergabe der Sender und rechts die Lautstärke in Prozent. Ein laufender Stream spielt weiter. Nach **Stop** startet **Play** in dieser Ansicht den letzten Sender erneut. Unter **Einstellungen → Bildschirmschoner** lässt sich der automatische Wechsel zur Uhr als Wartezeit von 1 bis 3600 Sekunden einstellen. Mit 0 ist die Funktion aus.
- **Status** · Im Hauptmenü steht links neben LAN oder WiFi die Pufferanzeige während der Wiedergabe. Die IP-Adresse steht unter **Einstellungen → Netzwerk**. Autor, Version, Build-Datum und GitHub-Adresse stehen unter **Einstellungen → About**.

## Netzwerk und Webseite

Per LAN bekommt das Radio in der Grundeinstellung seine Adresse über DHCP. Unter **Einstellungen → Netzwerk** sind DHCP und eine manuelle IPv4-Konfiguration verfügbar. Öffne die dort angezeigte IP-Adresse im Browser. Die Weboberfläche passt sich an schmale Handy-Displays an und bietet neben der Geräteanzeige Navigationstasten, Wiedergabe, Lautstärke und Speicherplätze.

Für **WiFi** braucht das Radio ein kompatibles 2,4-GHz-Netz mit WPA2-Personal (PSK, AES/CCMP). WPA3-only und Netze mit verpflichtendem Management Frame Protection sind ungeeignet. Stelle **Modus** auf WiFi und öffne **WiFi suchen**. Wähle das Netz, gib den Schlüssel ein und bestätige **Verbinden**. Für eine neue Suche bei bestehender WiFi-Verbindung verbinde das Netzwerkkabel und wechsle zuerst auf LAN. Du kannst im LAN-Modus das WiFi-Profil auch im Browser vorbereiten und den Schlüssel beim Eingeben anzeigen lassen.

Die Vorschau bevorzugt Kanal 1 bei der Anmeldung. Auf diesem Kanal wurde WiFi am Projektgerät erprobt.

Auf der Fernbedienung trägt **2** die Buchstaben `abc`, **3** `def` bis **9** `wxyz`. Drücke dieselbe Ziffer wiederholt, um die Zeichen dieser Taste zu wechseln. Die **1** enthält Satzzeichen, die **0** auch ein Leerzeichen. **+** wechselt zwischen Groß- und Kleinbuchstaben, **⏮** löscht ein Zeichen und **Play** übernimmt das Feld.

## Sender und Einstellungen sichern

Unter **Sender** auf der Webseite kannst du Sender hinzufügen, sortieren, umbenennen, löschen und ihre Adresse ändern. Der Player erwartet einen MP3-Stream über HTTP. Die Liste fasst bis zu 14 Sender einschließlich der sechs Werkssender.

**CSV exportieren** sichert Namen und URLs in der angezeigten Reihenfolge. **CSV importieren** zeigt eine Vorschau. Die Bestätigung ersetzt die ganze Senderliste. **Geräteinfo → Einstellungen exportieren** lädt eine separate JSON-Datei zur Dokumentation der übrigen Einstellungen. Eine spätere Übernahme der Sender erfolgt über den CSV-Import. WiFi- und MQTT-Kennwörter separat bereithalten. Senderdateien können durch eigene Stream-URLs persönliche Zugangsdaten enthalten.

Die Sprache des Radios und der Webseite lässt sich unter **Einstellungen → Sprache** oder oben im Browser umstellen. Unter **Uhrzeit** kannst du Ortszeit und Zeitzone einstellen oder einen NTP-Server zur Synchronisierung angeben. Stoppe nach Änderungen kurz die Wiedergabe, damit ausstehende Einstellungen dauerhaft gespeichert werden können.

## Alarme

Im Hauptmenü unter **Alarme** und im gleichnamigen Webabschnitt stehen fünf tägliche Alarme bereit. Jeder hat eine Uhrzeit, einen Sender, eine Lautstärke und eine Helligkeit. Ein langer Druck auf 1 bis 5 in der Alarmliste schaltet den jeweiligen Alarm ein oder aus. Das Radio braucht zur Weckzeit Strom, eine gültige Ortszeit und eine erreichbare Stream-Adresse.

## MQTT und Home Assistant

Aktiviere **MQTT** im Webinterface und trage die IP-Adresse oder den Hostnamen eines vorhandenen Brokers ein. Port, Benutzername und Kennwort sind einstellbar. Der Standardport ist 1883. Unter **Topic-Pfad** kannst du einen eigenen Basispfad wie `haus/kueche/radio` wählen. **Home Assistant Discovery** meldet das Radio mit seinen Bedienelementen automatisch am Broker an.

Ein Weckbefehl an `haus/kueche/radio/set` kann einen Speicherplatz mit gewünschter Lautstärke und Helligkeit starten. Sende den Befehl mit QoS 1 und deaktivierter Retain-Option.

```json
{"id":"wecker-0715","action":"play","preset":1,"volume":40,"brightness":20,"muted":false}
```

`state` meldet die Wiedergabe und die aktuellen Einstellungen. `availability` zeigt die Erreichbarkeit und `result` bestätigt die Annahme und meldet den Audiostart oder einen Fehler. Konfigurationsseite und MQTT verwenden unverschlüsselte Verbindungen. Verwende sie in deinem vertrauenswürdigen Heimnetz.

[Update und Wiederherstellung](update.md)
