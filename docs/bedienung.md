# openNoxon-Handbuch

Für das TerraTec **NOXON 90elf V1.4** mit openNoxon und Bootloader **2.6856**. Die Menünamen in diesem Handbuch folgen der deutschen Oberfläche.

[Menüs in Bildern](menue-bilder.md) · [Menüstruktur als PDF](menuestruktur.pdf) · [Menüstruktur als Bild](screenshots/menuestruktur.png) · [Installation, Update und Wiederherstellung](update.md) · [Releases](https://github.com/g3orgs/openNoxon/releases)

[Erste Schritte](#schnellstart) · [Tasten](#tasten-und-menüs) · [Netzwerk](#lan-und-wifi) · [Weboberfläche](#weboberfläche) · [Uhr und Anzeige](#uhr-helligkeit-und-bildschirmschoner) · [Alarme](#alarme) · [MQTT](#mqtt-und-home-assistant) · [Simulator](#simulator-ausprobieren)

## Schnellstart

1. Verbinde das Radio per Netzwerkkabel mit dem Router und schalte es am rückseitigen Netzschalter ein. Das openNoxon-Logo erscheint für etwa drei Sekunden. Anschließend öffnet sich das Hauptmenü.
2. Wähle **Internetradio**, markiere mit ↑ oder ↓ einen Sender und starte ihn mit **Play** oder **→ (OK)**. Die Wiedergabeansicht zeigt Sender, Status, Lautstärke in Prozent und rechts unten die Uhrzeit.
3. Drücke auf der Fernbedienung **Setup** für das Hauptmenü und öffne **Einstellungen → Netzwerk**, um die IP-Adresse abzulesen. Im Auslieferungszustand wird sie per DHCP vergeben. Gib die Adresse mit `http://` im Browser ein, etwa `http://192.0.2.42/`.
4. Stoppe vor dem Ausschalten kurz die Wiedergabe und warte nach Änderungen, bis das Radio die Einstellungen gespeichert hat. Das Gerät schreibt die Daten bei gestoppter Wiedergabe und nach abgeschlossenem Netzwerkaufbau.

## Tasten und Menüs

### Gerät und Fernbedienung

| Taste | Funktion |
| --- | --- |
| **↑ / ↓** am Gerät oder Handsender | Im Menü blättern. In einem geöffneten Einstellfeld den Wert ändern. |
| **→ (OK)** oder **Play** am Gerät oder Handsender | Menüpunkt öffnen oder Auswahl bestätigen. In der Senderliste den gewählten Stream starten. |
| **← (Back)** am Gerät oder Handsender | Eine Ebene zurück. Von der Wiedergabe führt der erste Druck zur Senderliste und der zweite ins Hauptmenü. |
| **Power** ganz rechts unter dem Display oder oben am Handsender | Standby ein- und ausschalten oder einen laufenden Alarm beenden. Im Standby ruhen Wiedergabe, Display und Beleuchtung. Die Uhr und die Alarme bleiben aktiv. |
| **Stop** am Gerät oder Handsender | Wiedergabe oder laufenden Verbindungsaufbau beenden. Im Texteditor das offene Feld verwerfen. |
| **⏮ / ⏭** am Gerät oder Handsender | In der Wiedergabe zum vorherigen oder nächsten Sender wechseln. Im Texteditor löscht ⏮ ein Zeichen. |
| **1–5 am Gerät**, **1–9 am Handsender** | Kurzes Drücken und Loslassen ruft den belegten Senderspeicher auf. Langes Halten speichert den aktuellen Sender. In Text- und Zahlenfeldern dienen die Ziffern des Handsenders zur Eingabe. In der Alarmliste schaltet langes Halten von 1–5 den zugehörigen Alarm um. |
| **Home (Haussymbol)** am Handsender | Aus jeder Ansicht direkt zur Wiedergabe springen. Der aktuelle Stream läuft weiter. Bei gestoppter Wiedergabe bleibt das Radio still. |
| **Stations (Globus)** am Handsender | Die Senderliste öffnen. |
| **Setup (Zahnräder)** am Handsender | Das Hauptmenü öffnen. **Alarme** ist vorausgewählt. |
| **Lachender Smiley**, **trauriger Smiley**, **FAV** | Den ausgewählten Favoriten umschalten, die Markierung entfernen beziehungsweise die Favoritenliste öffnen. |
| **Store 0–9**, dann **1–9** | Den aktuellen oder in der Senderliste ausgewählten Sender auf dem gewählten Platz speichern. |
| **+ / −**, **Stumm** am Handsender | Lautstärke einstellen oder Ton stumm schalten. Während einer Texteingabe wechselt **+** zwischen Groß- und Kleinbuchstaben. |
| **i (Display)** am Handsender | Die große Uhr öffnen. Erneutes Drücken führt zur vorherigen Ansicht zurück. |

### Hauptmenü

| Menüpunkt | Inhalt |
| --- | --- |
| **Alarme** | Fünf tägliche Alarme einrichten, prüfen und umschalten. |
| **Internetradio** | Durch die Senderliste blättern, Streams starten und Favoriten markieren. |
| **Wiedergabe** | Sender, Wiedergabestatus, Lautstärke und Ortszeit sehen. |
| **Einstellungen** | Netzwerk, Beleuchtung, Uhr und weitere Geräteoptionen öffnen. |

Oben im Hauptmenü steht der aktive Netzwerkmodus **LAN** oder **WiFi**. Das kleine Symbol links daneben zeigt während der Wiedergabe den Audiopuffer an. Die IP-Adresse steht unter **Einstellungen → Netzwerk**.

![Hauptmenü in der blau-weißen LCD-Vorschau](screenshots/display-hauptmenue.png)

### Einstellungen am Gerät

| Menüpunkt | Inhalt |
| --- | --- |
| **Netzwerk** | LAN oder WiFi wählen, Netze suchen, WiFi-Name und Schlüssel eingeben sowie DHCP oder manuelle IPv4-Daten einstellen. |
| **Helligkeit** | Beleuchtung in elf Stufen von 0 bis 100 % einstellen. |
| **Tastentest** | Erfasste Tastenereignisse prüfen. **← (Back)** führt zu den Einstellungen, **Setup** ins Hauptmenü und **Home** zur Wiedergabe. |
| **Firmware** | IP-Adresse für die Wartung ablesen. Der Installationsablauf steht in der Update-Anleitung. [Firmware und Wiederherstellung](update.md) |
| **Uhrzeit** | Ortszeit manuell stellen oder NTP-Server, Zeitzone und EU-Sommerzeit wählen. |
| **Sprache** | Deutsch, Englisch, Spanisch oder Französisch einstellen. Die Auswahl gilt auch im Browser. |
| **Bildschirmschoner** | Wartezeit für die automatische Uhransicht und ihre Helligkeit in Prozent einstellen. |
| **About** | Autor DM1OK, Firmware-Version, Build-Datum und Projektadresse ablesen. Im Browser ist der Link unter **Geräteinfo → About** anklickbar. [Projekt auf GitHub](https://github.com/g3orgs/openNoxon) |

## Sender, Favoriten und Kurzwahl

Die Senderliste fasst **14 Einträge** einschließlich der sechs Werkssender. Du kannst direkte MP3-Streams und M3U-Playlists hinterlegen. Je nach Firmware-Build stehen auch AAC-LC und HE-AAC v1 im ADTS-Format sowie Ogg Opus in Mono und Stereo zur Verfügung. 48-kHz-Streams werden für den Audioausgang auf 44,1 kHz umgerechnet. Die Adressen können mit `http://` oder `https://` beginnen. Namen können bis zu 32 druckbare ASCII-Zeichen und Adressen bis zu 191 Zeichen lang sein.

Die vier Segmente rechts neben dem Wiedergabestatus zeigen, wie voll der Empfangspuffer ist. Beim Start und nach einem Senderwechsel füllt sich die Anzeige neu.

In der Liste **Internetradio** markiert der lachende Smiley den ausgewählten Sender mit einem Herz. Ein weiterer Druck entfernt die Markierung. Unter **FAV** kannst du die markierten Sender durchblättern und genauso starten wie in der Hauptliste.

Starte den gewünschten Sender und halte die Speichertaste gedrückt, um den laufenden Sender auf diesem Platz zu speichern. Am Handsender kannst du auch **Store 0–9** und dann **1–9** drücken. Zum Abrufen drückst du die Speichertaste kurz und lässt sie los. Am Gerät stehen die Plätze 1–5 zur Verfügung, am Handsender und im Web die Plätze 1–9. Die Kurzwahl funktioniert auch in anderen Menüs außerhalb der Text- und Zahleneingabe. In der Alarmliste schaltet langes Halten von **1–5** die Alarme.

## LAN und WiFi

### LAN und IPv4

Wähle unter **Einstellungen → Netzwerk** den Modus **LAN**. Für die meisten Heimnetze ist **IP: DHCP** passend. Bei manueller Konfiguration trägst du IPv4-Adresse, Netzmaske, Gateway und DNS-Server ein. Bestätige mit **Übernehmen**. Bei einer geänderten Adresse öffnest du die Webseite des Radios erneut unter der im Menü angezeigten IP.

### WiFi am Radio einrichten

Das Radio unterstützt **2,4 GHz mit WPA2-Personal (PSK, AES/CCMP)**. Der geprüfte Firmwarestand bevorzugt bei der Anmeldung **Kanal 1**. Offene Netze, WEP, TKIP, WPA2-Enterprise, reine WPA3-Netze und Netze mit verpflichtender Management Frame Protection (PMF) werden nicht unterstützt. Ein WPA2/WPA3-Übergangsnetz ist geeignet, wenn es dem NOXON WPA2-PSK und CCMP ohne verpflichtendes PMF anbietet.

1. Stoppe die Wiedergabe. Lasse für die Einrichtung das LAN-Kabel angeschlossen. Wenn das Radio bereits über WiFi verbunden ist, wähle zuerst **LAN** und bestätige mit **Übernehmen**.
2. Öffne **Einstellungen → Netzwerk**, wechsle im Feld **Modus** auf **WiFi** und öffne **WiFi suchen**. Wähle dein Netz aus der Liste. Für ein verborgenes Netz gibst du die SSID direkt unter **WiFi-Name** ein.
3. Gib den WiFi-Schlüssel ein und übernimm das Feld mit **Play**. Bei der Ersteinrichtung speichert das Radio damit WiFi-Name und Schlüssel, während die Verbindung über LAN laufen kann. Prüfe anschließend **IP: DHCP** oder deine manuellen IPv4-Werte.
4. Wähle **Verbinden**. Warte, bis die neue IP-Adresse unter **Netzwerk** erscheint. Bei fehlgeschlagener Anmeldung oder IP-Zuteilung kehrt das Radio zum LAN-Profil zurück. Prüfe in diesem Fall das LAN-Kabel, die SSID, das Kennwort und die WiFi-Einstellungen des Routers.

### Im selben WLAN den Zugangspunkt wechseln

Der Menüpunkt **Zugangspunkte** ist in der Vorabversion **v0.1.3-manual-ap.1** enthalten. Deren Installationspaket erzeugt mit deinem TerraTec-Originalpaket 6921 lokal die bytegleiche BCD des geprüften Builds `openNoxon-test-manual-ap`. Der stabile Release ist **v0.1.2**. [Vorabversion](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.3-manual-ap.1) · [Stabiler Release v0.1.2](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.2)

1. Stoppe die Wiedergabe und öffne bei bestehender WLAN-Verbindung **Einstellungen → Netzwerk → Zugangspunkte**. Mit **Zurück** kannst du das Menü vor der Suche verlassen, während das Radio verbunden bleibt.
2. Bestätige **Suche starten** mit **OK**. Das Radio trennt die Verbindung für die Suche nach passenden 2,4-GHz-Zugangspunkten mit demselben WLAN-Namen. Danach meldet es sich wieder an und zeigt Kanal und BSSID an. Die BSSID ist die Funkadresse des Zugangspunkts. `*` kennzeichnet die aktive Verbindung. Steht der Auswahlpfeil auf dieser Zeile, steht im Statusfeld **Aktuell verbunden**. Mit **Zurück** verlässt du die Suche. Das Radio setzt die Wiederanmeldung fort.
3. Wähle mit **↑ / ↓** einen anderen Eintrag und bestätige mit **OK**. Das Radio verwendet den gespeicherten Schlüssel. **Wechsel erfolgreich** erscheint, sobald das Radio über den gewählten Zugangspunkt eine IPv4-Adresse hat. Beim nächsten Start wählt das Radio den Zugangspunkt wieder automatisch.

Scheitert der Wechsel oder brichst du ihn während des Verbindens mit **Zurück** ab, versucht das Radio zuerst den bisherigen Zugangspunkt. Kann es diesen nicht erreichen, sucht es im selben WLAN erneut. Scheitert auch das, verwendet es wieder das LAN-Profil. Bleibst du nach einem gescheiterten Wechsel im Menü, meldet **Altes WLAN wieder da** die erfolgreiche Rückkehr ins gespeicherte WLAN.

Die Suche und der Rückfall wurden auf dem Gerät geprüft. Am zweiten gefundenen Zugangspunkt scheiterte die Anmeldung vor der IP-Zuweisung. [Geräteabnahme](wlan-zugangspunkte-test.md)

### WiFi-Schlüssel mit der Fernbedienung eingeben

Drücke eine Ziffer mehrfach, um durch ihre Zeichen zu wechseln. Die nächste Ziffer oder eine kurze Pause startet das nächste Zeichen. Für **bad** drückst du **2**, **2**, wartest etwa eine Sekunde, drückst **2** für `a` und **3** für `d`.

| Taste | Zeichen oder Funktion |
| --- | --- |
| **1** | `1`, dann `.` und weitere Satzzeichen. Zweimal drücken ergibt den Punkt. |
| **2–9** | `abc2`, `def3`, `ghi4`, `jkl5`, `mno6`, `pqrs7`, `tuv8`, `wxyz9`. |
| **0** | Erst `0`, dann Leerzeichen. |
| **+** | Zwischen Groß- und Kleinbuchstaben wechseln. |
| **← / →**, **↑ / ↓** | Cursor bewegen oder am Cursor weitere druckbare Zeichen durchgehen. |
| **⏮** | Zeichen am Cursor löschen. Am Ende des Texts wird das letzte Zeichen gelöscht. Die Taste sitzt unten rechts über **Display**. |
| **Play / OK** | Feld übernehmen. Rechts am Textende übernimmt das Feld ebenfalls. |
| **Stop** | Das offene Feld verwerfen. **Home** verwirft den Netzwerkentwurf und zeigt die Wiedergabe. |

Die erste neu eingegebene Ziffer ersetzt einen gespeicherten Schlüssel im Entwurf. Wenn du nur ein Zeichen korrigieren möchtest, bewege zuerst den Cursor. Die Fernbedienung unterstützt druckbare ASCII-Zeichen. Beginnt das Feld leer, bleibt die Eingabe am Geräte-LCD bis zur Übernahme sichtbar. Beim erneuten Öffnen eines ausgefüllten Felds und in der Webvorschau erscheint der Schlüssel maskiert.

## Weboberfläche

Öffne die IP-Adresse des Radios im Browser auf einem Rechner oder Handy im selben Netz. Die Seite passt sich schmalen Displays an. Unter **Anzeige → Geräteanzeige** findest du die aktuelle Anzeige und die Fernbedienung. **⏻ Standby** funktioniert wie **Power** am Gerät. Die Webseite bleibt im Standby erreichbar. **Menü** öffnet das Hauptmenü. Die Sprache stellst du oben auf der Seite um. Deutsch ist voreingestellt.

### WiFi und Netzwerkeinstellungen im Browser

Bleibe für die Einrichtung über LAN verbunden. Öffne **Netzwerk** und wähle unter **Verbindung** entweder **WiFi-Profil vorbereiten** oder **WiFi**. Stoppe vor der Suche die Wiedergabe. Wähle dein Netz aus **WiFi suchen** oder trage die SSID von Hand ein. Im Eingabefeld für den Schlüssel wechseln **Anzeigen** und **Ausblenden** die Darstellung deiner aktuellen Eingabe. Nach dem Speichern ist das Feld leer. Ein leer gelassenes Feld behält den hinterlegten Schlüssel für dieselbe SSID.

**WiFi-Profil speichern** übernimmt die Daten und lässt die LAN-Verbindung aktiv. **Mit WiFi verbinden** startet den Wechsel. Nach erfolgreicher Anmeldung und IP-Zuteilung öffnest du die Seite unter der neuen WiFi-IP. Beim Fehlschlag ist das Radio über das bisherige LAN-Profil wieder erreichbar. Eine erneute WiFi-Suche beginnt bei aktiver LAN-Verbindung.

### Sender und Speicherplätze verwalten

- **Sender hinzufügen** öffnet das Formular für Name und Stream-Adresse. Über das Stiftsymbol bearbeitest oder löschst du einen Eintrag. Mit ↑ und ↓ änderst du die Reihenfolge. Speicherplätze, Favoriten und Alarmzuordnungen folgen einem verschobenen Sender.
- Bei jedem Wiedergabestart lädt das Radio die gespeicherte M3U-Playlist erneut. So übernimmt es aktualisierte Stream-Adressen des Senders. Für HTTPS braucht das Radio eine per NTP synchronisierte Uhr und ein gültiges Zertifikat einer der mitgelieferten öffentlichen Zertifizierungsstellen. Die automatische Uhr findest du unter **Einstellungen → Uhrzeit**.
- Für **ENERGY Sachsen** trägst du als Stream-Adresse `https://streams-sachsen.energy.de/nrj-sachsen-live/mp3-192/homepage/` ein. Nach dem Speichern findest du den Sender auch am Radio unter **Internetradio** oder über **Stations** auf der Fernbedienung. [ENERGY Sachsen](https://www.energy.de/streams/sachsen)
- Für **Absolut Relax** kannst du `https://absolutradio.de/api/m3u/relax.m3u` speichern. Bietet diese Playlist nur AAC an, verwendet das Radio auch in Builds mit AAC-Unterstützung die offizielle MP3-Adresse für diesen Sender. Du kannst `https://absolut-relax.live-sm.absolutradio.de/absolut-relax/stream/mp3` auch direkt eintragen. [Streamadressen von Absolut Radio](https://prod.absolutradio.de/empfang)
- Unter **Speicherplätze** wählst du einen Sender und speicherst ihn auf einem der neun Plätze. **Abrufen** startet den dort hinterlegten Stream. Mit **×** leerst du die Belegung.
- Wenn du die URL eines laufenden Senders änderst oder den Eintrag löschst, endet die Wiedergabe. Löschen gibt seine Speicherplätze frei, entfernt die Favoritenmarkierung und deaktiviert die zugehörigen Alarme.

#### Sunshine Live mit AAC hinzufügen

Der 64-kbit/s-Stream verwendet HE-AAC v1, also AAC-LC mit SBR-Erweiterung. Die Ausgaberate beträgt 44,1 kHz. Wenn die SBR-Berechnung auf dem NOXON zu lange dauert, spielt die Firmware den AAC-Kern desselben Streams mit geringerer Höhenbandbreite weiter.

1. Öffne die IP-Adresse des Radios im Browser und wähle **Sender → Sender hinzufügen**.
2. Gib als **Anzeigename** `Sunshine Live AAC` ein. Füge bei **Adresse des Streams oder der M3U-Playlist** die vollständige Adresse `https://stream.sunshine-live.de/live/aac-64/&utm_source=radio.menu/play.m3u` ein und klicke **Speichern**.
3. Klicke in der Senderliste auf **Sunshine Live AAC**. Am Radio findest du ihn unter **Internetradio** und kannst ihn mit **Play** starten.

#### Deutschlandfunk mit AAC oder Opus hinzufügen

Wähle im Webinterface **Sender → Sender hinzufügen** und speichere die Adresse der gewünschten Variante. AAC und Opus benötigen einen Build mit dem jeweiligen Decoder. Die Firmware folgt beim Start der Weiterleitung zum aktuellen Streamingserver. [Offizielle Livestream-Adressen](https://www.deutschlandfunk.de/livestream-100.html)

| Anzeigename | Stream-Adresse |
| --- | --- |
| Deutschlandfunk AAC · 192 kbit/s | `https://st01.sslstream.dlf.de/dlf/01/high/aac/stream.aac?aggregator=web` |
| Deutschlandfunk Opus · 64 kbit/s | `https://st01.sslstream.dlf.de/dlf/01/high/opus/stream.opus?aggregator=web` |
| Deutschlandfunk AAC · 48 kbit/s | `https://st01.sslstream.dlf.de/dlf/01/low/aac/stream.aac?aggregator=web` |
| Deutschlandfunk Opus · 24 kbit/s | `https://st01.sslstream.dlf.de/dlf/01/low/opus/stream.opus?aggregator=web` |

Die Varianten mit 192 und 64 kbit/s liefen im Gerätetest über LAN mindestens eine Minute ohne gezählte Aussetzer. Über WLAN gab es bei beiden Aussetzer. Bei Opus reagierte außerdem die Fernbedienung vereinzelt verzögert.

**Für WLAN ist AAC mit 48 kbit/s die erste Wahl zum Ausprobieren.** Der Deutschlandfunk-Livestream lief mit portable.10 fünf Minuten ohne gezählte PCM-Aussetzer oder DMA-Unterläufe. Bei Opus mit 24 kbit/s zeigten die erhaltenen Debug-Messungen über fünf Minuten ebenfalls keine Audiofehler. Die Fernbedienung reagierte bei Opus auf portable.10 zeitweise nicht. In einem gesonderten Diagnosebuild funktionierten **Setup** und **i** bei aktiver Opus-Korrektur in einem gezielten Nachtest. Beide niedrigen Bitraten lassen sich manuell als Sender speichern. Für die höheren Varianten empfiehlt sich LAN. [Gerätetests und Messwerte](wlan-audio.md#https-live-streams-auf-portable10)

### CSV und JSON sichern

**Sender → CSV exportieren** speichert Namen und Stream-Adressen in Listenreihenfolge. **CSV importieren** liest UTF-8 mit Semikolon oder Komma. Die Kopfzeile `name;url` ist optional. Prüfe die Vorschau und bestätige **Liste ersetzen**. Dadurch wird die ganze Liste übernommen. Bei einer fehlerhaften Zeile bleibt die bestehende Liste erhalten. Vorhandene Zuordnungen folgen beim Import den wiedererkannten Sendern. [Werkssender als CSV](../firmware/open/web/sender-werkseinstellung.csv)

**Geräteinfo → Einstellungen exportieren** lädt die Einstellungsübersicht als JSON-Datei. Dazu gehören unter anderem Sprache, Netzprofile, Sender, Senderspeicher, Favoriten, Alarme, Uhr, Bildschirmschoner und Brokerprofil. Die JSON-Datei dient als Nachschlagehilfe bei der manuellen Wiederherstellung. Zum Wiederherstellen der Senderliste verwende die CSV-Datei. WiFi- und MQTT-Kennwörter separat bereithalten. Eigene Stream-Adressen können Zugangsdaten enthalten. Bewahre die Exporte entsprechend auf.

Stoppe nach Änderungen kurz die Wiedergabe, damit das Radio sie dauerhaft speichert. Vor einem Update erst stoppen, kurz warten und beide Dateien exportieren.

## Wiedergabe und WLAN diagnostizieren

In Builds mit Debug-Ansicht öffnest du am Computer oder Handy die Weboberfläche des Radios und klappst **Einstellungen → Debug** auf. Die Werte aktualisieren sich, solange der Bereich sichtbar ist. Die Seite eignet sich zum Vergleichen desselben Senders über LAN und WLAN.

| Anzeige | Was du daran erkennst |
| --- | --- |
| Codec, HTTP oder HTTPS und Abtastraten | Welcher Streamtyp aktiv ist und ob die Firmware für den Audioausgang umrechnet. |
| Empfangsrate und komprimierter Puffer | Die Rate misst, wie viele Streamdaten die Firmware annimmt. Sie zeigt die laufende Wiedergabe, bei vollem Puffer kann der Empfang pausieren. Sinkt der Puffer gegen null und steigt der Aussetzerzähler, fehlt Datennachschub. |
| PCM-Puffer und Dekodierzeit | Unterbrechungen bei noch gut gefülltem komprimiertem Puffer können auf zu wenig Zeit für Decodierung und Ausgabe hinweisen. |
| CPU-Zeit für Audio, TCP und WLAN | Die Werte zeigen den Anteil der verstrichenen Zeit, den die Firmware in den gemessenen Arbeitsschritten verbringt. Bedienelemente, andere Arbeit und Leerlauf sind darin nur teilweise oder gar nicht erfasst. |
| TCP-Puffer, Empfangspause und Fenster-ACKs | Lange Pausen und wiederholte Fenster-ACKs helfen, Probleme im Datentransport einzugrenzen. Sie zählen keine WLAN-Paketverluste. |

Ein PCM-Aussetzer kann auch bei **0 DMA-Unterläufen** auftreten. Bei fehlenden Audiodaten kann die Firmware Stille ausgeben und den DMA damit weiter versorgen. Der Simulator hat keine Messwerte des Geräts. [Gerätetests und Beispiele](wlan-audio.md)

## Klang einstellen

Über WLAN spielt das Radio automatisch neutral, um die Audioverarbeitung zu entlasten. Das Radio speichert deine Klangwerte und verwendet sie bei der nächsten Wiedergabe über LAN.

### Am Radio oder mit der Fernbedienung

1. Drücke **Setup** und öffne **Einstellungen → Klang**.
2. Wähle mit ↑/↓ **Profil**, **Bass** oder **Höhen** und drücke **OK**.
3. Wechsle das Profil oder ändere den Pegel mit ↑/↓. Drücke erneut **OK**, um die Bearbeitung zu beenden.

### In der Weboberfläche

Öffne **Wiedergabe** und scrolle zum Abschnitt **Klang**. Wähle ein Klangprofil oder stelle **Bass** und **Höhen** einzeln ein. Klicke dann auf **Klang übernehmen**.

| Klangprofil | Bass | Höhen |
| --- | ---: | ---: |
| Normal | 0 dB | 0 dB |
| Techno | +4 dB | +2 dB |
| Rock | +2 dB | +3 dB |
| Klassik | 0 dB | +1 dB |

Wenn deine Werte keinem Profil entsprechen, zeigt das Radio **Individuell** an. Im Browser steht **Benutzerdefiniert**.

Beide Regler reichen von **−6 bis +6 dB**. **0 dB** ist neutral. Bei laufender LAN-Wiedergabe blendet die Firmware Änderungen sofort sanft ein und hält bei Anhebungen Pegelreserve gegen Übersteuerung frei.

## Uhr, Helligkeit und Bildschirmschoner

### Uhrzeit stellen

Öffne **Einstellungen → Uhrzeit** oder im Browser **Uhrzeit → Zeitquelle**. Wähle **Automatisch (NTP)** oder **Manuell** und bestätige die Änderungen mit **Übernehmen**. Im Browser heißt die Schaltfläche **Uhrzeit übernehmen**.

- **Automatisch (NTP)** verwendet ab Werk `pool.ntp.org`, UTC+01:00 und die automatische EU-Sommerzeit. Für Deutschland bleibt der Standardzeitversatz auch im Sommer UTC+01:00. Die Automatik schaltet die Anzeige auf UTC+02:00 um. Ein anderer NTP-Server lässt sich als Hostname oder IPv4-Adresse eintragen. Im Browser kannst du auch `ntp://pool.ntp.org:123/` eingeben. Nach der ersten Synchronisierung läuft die Uhr bei eingeschaltetem Radio auch ohne Internet weiter. Nach einem Neustart erscheint bis zum nächsten erfolgreichen Zeitabgleich `--:--`.
- **Manuell** stellt die Ortszeit im 24-Stunden-Format ein. Wähle am Gerät **Stunde** und tippe am Handsender vier Ziffern ein, etwa **0 8 3 0** für 08:30 Uhr. Nach einer Stromunterbrechung läuft die manuelle Uhr ab der zuletzt gespeicherten Stunde und Minute weiter. Stelle sie bei Bedarf erneut. NTP holt sich nach dem Neustart die aktuelle Zeit aus dem Netz.

### Große Uhr und Hintergrundbeleuchtung

**i** zeigt die große Uhr. Oben stehen die aktiven Alarme, etwa `Alarm: (1) 6:30 Uhr (2) 7:00 Uhr`. Unten zeigt das LCD den Wiedergabe- oder Stoppstatus, bei laufender Wiedergabe den Sendernamen und rechts die Lautstärke in Prozent. **Stop** hält den Stream an. Mit **Play** startet der letzte Sender erneut, und die Uhr bleibt sichtbar.

![Uhransicht bei Stopp und Wiedergabe in der LCD-Vorschau](screenshots/display-uhr.png)

Unter **Einstellungen → Helligkeit** stellst du die Beleuchtung mit ↑ oder ↓ in Zehnerschritten ein. Im Browser findest du den Regler unter **Anzeige**. **0 %** schaltet die Hintergrundbeleuchtung aus. Für vollständige Stille nutze **Stumm**. **0 % Lautstärke** ist die kleinste Reglerstufe.

Unter **Einstellungen → Bildschirmschoner** wählst du **Wartezeit** oder **Helligkeit** mit ↑ oder ↓. Gib den Wert mit den Zifferntasten ein und bestätige mit **Play**. Am Gerät öffnest du das ausgewählte Feld mit **→** und änderst den Wert mit ↑ oder ↓. Im Webabschnitt **Uhrzeit** trägst du die Wartezeit ein und stellst die Helligkeit mit dem Schieberegler ein. Der Prozentwert steht am Regler. Klicke **Bildschirmschoner übernehmen**, um beides zu speichern.

Nach **1 bis 3600 Sekunden** ohne Bedienung zeigt das Radio die große Uhr. Es dimmt die Beleuchtung, wenn du für den Bildschirmschoner eine niedrigere Helligkeit eingestellt hast. Ein laufender Stream spielt weiter. Der erste Tastendruck stellt sofort die normale Helligkeit wieder her. **0 Sekunden** schalten den Bildschirmschoner ab. **0 % Helligkeit** schaltet die Beleuchtung im Bildschirmschoner aus. Das Display verwendet Helligkeitsstufen in Zehnerschritten.

Außerhalb eines Alarms geht das Radio mit **Power** in Standby. Beim Aufwecken kehrt die eingestellte Helligkeit zurück. Drücke **Play**, um den letzten Sender wieder zu starten. Ein fälliger Alarm kann das Radio aus dem Standby wecken.

## Alarme

Richte bis zu fünf tägliche Alarme ein. Für jeden Alarm legst du **Ortszeit**, **Wecksignal**, **Lautstärke**, **Displayhelligkeit** und **Weckdauer** fest.

1. Drücke **Setup**, um das Hauptmenü zu öffnen. Drücke **Play** oder **→ (OK)**, um **Alarme** zu öffnen. Wähle Platz **1–5** und bestätige erneut, um das Profil zu bearbeiten.
2. Schalte den Alarm in der ersten Zeile mit **Play** oder **→ (OK)** an oder aus. Das wirkt sofort. Wähle unter **Quelle** einen Sender oder **Weckton**. Die Weckdauer findest du unter **Dauer** direkt nach **Helligkeit**. Öffne einen Wert mit **→** und ändere ihn mit ↑ oder ↓. Stunde, Minute und Dauer kannst du auch mit den Zifferntasten eingeben.
3. Das Radio übernimmt Änderungen automatisch beim Verlassen des Felds oder Alarmprofils oder nach zwei Sekunden Eingabepause. Gib Stunde und Minute mit je zwei Ziffern ein, zum Beispiel **0 8 3 0** für 08:30 Uhr. Eine einzelne Ziffer bleibt bis zur zweiten Ziffer oder bis zum Verlassen des Felds in der Eingabe.
4. Halte in der Alarmliste eine der Tasten **1–5**, um den passenden Alarm umzuschalten. Eine Kurzbetätigung startet den belegten Senderspeicher. Aktive Alarme stehen über der großen Uhr.

Im Webabschnitt **Alarme** wählst du den Alarmplatz, das **Wecksignal** und die übrigen Werte einschließlich **Weckdauer (Minuten)**. Klicke dort auf **Alarm übernehmen**.

Das Radio schreibt die Einstellungen frühestens 800 ms, nachdem es die letzte Änderung übernommen hat, in den Flash-Speicher. Bei laufendem Stream schreibt es erst nach **Stop**.

Zum Wecken braucht das Radio Strom und eine gültige Ortszeit. Der lokale **Weckton** funktioniert ohne Netzwerk. Ist ein Sender eingestellt, springt der Weckton bei einem Streamfehler ein oder wenn die Wiedergabe nach 20 Sekunden noch nicht begonnen hat. Lautstärke, Helligkeit und die verbleibende Weckdauer richten sich weiter nach dem Alarmprofil. Wenn zwei Alarme zur selben Minute fällig sind, spielt der Alarm mit der kleineren Nummer. War das Gerät zum Termin ausgeschaltet, wartet es auf den nächsten Termin.

Gespeicherte Senderalarme behalten beim Update ihre Senderzuordnung. Nach der Rückkehr zu einer älteren Firmware erscheinen Profile mit **Weckton** dort als deaktiviert.

Die **Weckdauer** reicht von **0 bis 1440 Minuten**. **0 Minuten** erscheinen am Gerät als **Unbegrenzt**. In dieser Einstellung beendest du den Alarm von Hand.

![Alarm 1 mit 30 Minuten Weckdauer und 20 Prozent Helligkeit](screenshots/display-alarmprofil-werte.png)

Während eines Alarms bleibt die im Profil gewählte Helligkeit auch beim ersten Druck auf eine Navigationstaste aktiv. **Stop** hält die Wiedergabe an. Alarmhelligkeit und Weckdauer bleiben aktiv. Der Alarm endet, wenn die eingestellte Dauer abläuft oder du **Power** am Gerät oder Handsender beziehungsweise **⏻ Standby** im Browser drückst. Die Wiedergabe stoppt und das Radio zeigt die große Uhr bei normaler Helligkeit. Wenn der Alarm beendet ist, schaltet **Power** in Standby.

## MQTT und Home Assistant

openNoxon ist ein **MQTT-Client**. Es verbindet sich über LAN oder WiFi mit einem vorhandenen Broker. Öffne den Webabschnitt **MQTT**, aktiviere die Verbindung und trage die Broker-Adresse als IPv4-Adresse oder Hostname ein. Bei Bedarf ergänze Port, Benutzername und Kennwort. Ohne Portangabe verwendet das Gerät **1883**. Bestätige mit **MQTT-Einstellungen übernehmen** und prüfe den Verbindungsstatus.

Im Feld **Topic-Pfad** kannst du einen eigenen Basispfad wie `haus/kueche/radio` vergeben. Bei leerem Feld verwendet das Radio `opennoxon/<geraete-id>`. Der tatsächlich genutzte Pfad erscheint als **Befehls-Topic**. Mit **Home Assistant Discovery** meldet das Radio Senderstatus, Lautstärke, Helligkeit, Stumm, die neun Speichertasten und Stop beim Broker an. Home Assistant muss mit demselben Broker verbunden sein. Schaltest du Discovery bei bestehender Broker-Verbindung aus, entfernt das Gerät die hinterlegten Discovery-Meldungen.

### Beispiel für einen Weckbefehl

Veröffentliche den Befehl auf `haus/kueche/radio/set` mit **QoS 1** und **Retain aus**. Belege vorher Senderspeicher 1. Das Beispiel startet diesen Platz mit 40 % Lautstärke und 20 % Helligkeit. Verwende für jeden geplanten Aufruf eine eigene `id`.

```json
{"id":"wecker-0715","action":"play","preset":1,"volume":40,"brightness":20,"muted":false}
```

| Topic unter dem Basispfad | Bedeutung |
| --- | --- |
| `set` | `play` ruft einen Speicherplatz von 1–9 ab. `stop` beendet die Wiedergabe. `set` ändert Lautstärke, Helligkeit oder Stummschaltung. |
| `state` | Aktueller Sender, Wiedergabestatus, Lautstärke, Helligkeit und Stumm. Hier erscheinen auch Änderungen am Gerät, per Fernbedienung und im Web. |
| `availability` | `online` oder `offline`. |
| `result` | Rückmeldung zur Auftrags-ID, etwa `accepted`, `playing`, `empty_preset` oder `stream_error`. |

Weboberfläche und MQTT verwenden unverschlüsselte Verbindungen. Verwende sie im vertrauenswürdigen Heimnetz. MQTT-Kennwörter sind im Einstellungsexport nicht enthalten.

## Simulator ausprobieren

Für die lokale Vorschau genügen C-Compiler, Make und Python 3. Der folgende Befehl startet den Simulator aus dem Projektstamm.

```sh
make -C firmware/open serve
```

- Die mobile Geräteoberfläche zeigt Betrieb und Einstellungen. [Geräte-Weboberfläche im Simulator](http://127.0.0.1:8765/geraet)
- Die Werkstatt bietet das Radiomenü mit Tasten und simulierter Netzwerkverbindung. [Simulator-Werkstatt](http://127.0.0.1:8765/werkstatt)
- Die Grafikvorschau zeigt das **128 × 64 Pixel** große LCD mit weißer Schrift auf blauem Grund. [LCD-Grafikvorschau](http://127.0.0.1:8765/werkstatt?view=lcd)

Der Simulator modelliert Netzwerk und Wiedergabe lokal. Das Flash-Modell verwendet bei einem Probelauf das lokal bereitgestellte TerraTec-Paket 6921. Der Simulator lässt sich im Terminal mit **Strg+C** beenden.

## Installation und Wiederherstellung

Die passende BCD-Datei wird lokal gebaut und per LAN im Bootloader installiert. Exportiere vor dem Wechsel die Senderliste als CSV und die Einstellungen als JSON. Halte die Original-Firmware **TerraTec 6921** für den Rückweg bereit. Die Update-Anleitung beschreibt den kurzen Reset beim Einschalten, die Bootloader-Adresse und den Wiederherstellungsablauf. [Schritt-für-Schritt-Anleitung für Update und Wiederherstellung](update.md)
