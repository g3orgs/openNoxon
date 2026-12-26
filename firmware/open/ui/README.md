# Bedienkern für openNoxon

Der C-Kern läuft ohne Betriebssystembibliothek. Er zeichnet acht Zeilen mit
je 21 sichtbaren Zeichen. Bei einer 6 × 8 Pixel großen Schriftzelle belegen
die Zeilen 126 × 64 Pixel des Displays.

- **Internetradio** öffnet die Senderliste, deren Auswahl mit dem Cursor
  durchblättert. OK und PLAY starten den markierten Sender. Sunshine Live
  steht ab Werk auf Platz 6. Die Webseite ändert die gemeinsame Senderliste.
- **Wiedergabe** zeigt Sender, Playerzustand, Pegelwert und Pegelbalken. STOP
  beendet den Auftrag. Rückwärts und Vorwärts starten den benachbarten Sender.
  Home auf der Fernbedienung öffnet die Wiedergabeansicht.
  Zurück wechselt von dort zur Senderliste und dann zum Hauptmenü.
- **Einstellungen** führt zu Netzwerk, Helligkeit, Tastentest, Firmware und Sprache.
  Das Netzwerkmenü bearbeitet LAN oder WLAN sowie DHCP oder feste IPv4-Daten.
  Der Firmwarepunkt zeigt bei bestehender Verbindung die Adresse für die Wartung.
- **Einstellungen → Sprache** bietet Deutsch, Englisch, Spanisch und Französisch.
  Deutsch ist voreingestellt. Mit ↑ oder ↓ eine Sprache auswählen und mit
  OK oder → bestätigen. ← verwirft die Auswahl. Der Haken zeigt die aktive
  Sprache. Radio und Weboberfläche teilen sich die gespeicherte Auswahl.
  Die LCD-Schrift verwendet ASCII, daher erscheinen „Espanol“ und „Francais“
  auf dem Display ohne Sonderzeichen.
- **Netzwerk → Modus WLAN** zeigt „WLAN suchen“, „WLAN-Name“ und
  „WLAN-Schluessel“ vor den IP-Einstellungen. Die Suche übernimmt
  die SSID in den Entwurf und öffnet bei Bedarf die Schlüsseleingabe.
  Zurück führt zur Suchzeile. Versteckte Netze lassen sich über
  „WLAN-Name“ eingeben. „Verbinden“ übernimmt das WLAN-Profil.
  „Uebernehmen“ im LAN-Modus behält die gespeicherten WLAN-Daten.
- **Speichertasten** starten den Sender mit Kurzdruck. Am Gerät stehen 1–5,
  auf der Fernbedienung 1–9 zur Wahl. Die Speichern-Taste gefolgt von einer
  Ziffer weist den Platz zu. In der Alarmliste schaltet Halten auf 1–5 den
  Alarm um. Im Tastentest erscheinen Drücken, Halten und Loslassen separat.

## Einbindung

Der Treiber für die physischen Tasten liefert Drücken, Halten und
Loslassen. Auf der Alarmliste entscheidet der Bedienkern erst mit Halten
oder Loslassen, welche Aktion die Speichertaste auslöst.

Die Ereignisschleife bearbeitet Eingaben und `nx_poll` nacheinander. Beim
Start liefert sie den gewählten Pegel, die Helligkeit und die Netzwerkart
an die Treiber. Aufträge tragen IDs. Bei einem neuen `NX_OPEN_STREAM`
ersetzt der Audiotreiber den vorherigen Auftrag. Ein später Rückruf mit
dessen ID wird verworfen. `NX_STOP_STREAM` bricht auch einen laufenden
Verbindungsaufbau ab. `NX_OPEN_UPDATE` ruft die Wartung auf. Das Prüfen und
Schreiben eines Updates gehören zum Updateverfahren. `NX_SCAN_WLAN`
startet eine Treibersuche. Das Ergebnis kommt per `nx_wlan_scan_result`
mit derselben Auftrags-ID zurück. Bei belegtem Funkchip signalisiert
der Board-Treiber über `nx_wlan_scan_busy`, ob die Wiedergabe gestoppt
oder vor der Suche LAN aktiviert werden muss.

`nx_config_export` liefert einen versionierten Datensatz mit CRC32,
einschließlich WLAN-Schlüssel. Das Speicherverfahren übernimmt den
Datenschutz und kann wiederholte `NX_SAVE`-Ereignisse beim Regeln von
Pegel und Helligkeit zusammenfassen. Die CRC schützt vor versehentlich
beschädigten Daten. Für den Browser sind `nx_line` und `nx_config_text`
vorgesehen. Eingetippte Schlüssel bleiben darin maskiert. Allein
`nx_local_line` zeigt die Eingabe auf dem lokalen Display, wenn das
Schlüsselfeld beim Öffnen leer war. Die Felder verwenden druckbare ASCII-Zeichen.
Beim Wechsel des WLAN-Namens gilt der bisherige Schlüssel als verworfen,
außer die Eingabe liefert ausdrücklich einen neuen.

### Senderliste und Speicherformat

`nx_config_snapshot` schreibt NXCF V3 und liefert die tatsächliche Länge.
Bis acht Sender belegen 2.048 Byte. Neun bis vierzehn Sender belegen 4.096
Byte in zwei benachbarten Plätzen des NOR-Journals mit gemeinsamer Prüfsumme
und einer abschließenden Schreibbestätigung. V1 und V2 bleiben lesbar.
Beim Einlesen von V2 kommen die sechs bisherigen Werkssender vor die
eigenen Einträge. Die Zuordnung der Speichertasten bleibt dadurch erhalten.
Ein Downgrade auf ältere Firmware kann V3-Einstellungen nicht übernehmen.

Die Browser-API liefert die gespeicherte URL. Die abweichende 128-kbit/s-URL
von Sunshine Live kommt nur beim Abspielen des Werkssenders über WLAN zum
Einsatz. `station_revision` schützt Aktionen in älteren Browseransichten vor
verschobenen Listenpositionen. Für Prüfungen mit dem Speicher- und
Wiedergabemodell gibt es `python3 -m unittest -v sim.test_stations` aus
`firmware/open` nach `make all`.

## Prüfung am Rechner

Im Verzeichnis `firmware/open/ui` ausführen.

```sh
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -fsanitize=undefined \
  noxon_ui.c test_noxon_ui.c -o /tmp/openNoxon-ui-test
/tmp/openNoxon-ui-test
```

Diese Prüfung testet den C-Kern, die Verarbeitung von Treiberrückmeldungen
und das Wiederherstellen der Einstellungen. Die echten Hardwareanschlüsse
werden über das Plattformmodul eingebunden.
