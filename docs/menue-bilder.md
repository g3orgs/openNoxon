# Das openNoxon-Menü in Bildern

Die Aufnahmen zeigen das Display des NOXON im Simulator. Die abgebildeten Uhrzeiten, Sender und Netzwerkdaten sind Beispiele. Für die vollständige Tastenbelegung und die Bedienung im Browser gibt es das [Handbuch](bedienung.md) und den [Menüplan als PDF](menuestruktur.pdf).

## Hauptmenü

Drücke **Setup** (Zahnräder) auf der Fernbedienung. Im Browser öffnet **Menü** unter **Anzeige → Geräteanzeige** dieselbe Ansicht. **Alarme** ist vorausgewählt. Mit **↑/↓** wählst du einen Eintrag, mit **Play** oder **→ (OK)** öffnest du ihn.

![Hauptmenü mit Alarme, Internetradio, Wiedergabe und Einstellungen](screenshots/display-hauptmenue.png)

## Wiedergabe und Radiowecker

**Home** (Haussymbol) zeigt Sender, Wiedergabestatus, Lautstärke und Uhrzeit. Mit **i** wechselst du zur großen Uhr. Über der Uhr stehen die aktiven Alarme, darunter der laufende Sender oder der Weckton und die Lautstärke. Die Wiedergabe läuft beim Ansichtswechsel weiter.

| Home · Wiedergabe | Info · Radiowecker |
| --- | --- |
| ![Wiedergabe mit Sunshine Live, Lautstärke und Uhrzeit](screenshots/display-home.png) | ![Radiowecker mit zwei aktiven Alarmen und dem laufenden Sender](screenshots/display-radiowecker.png) |

## Sender und Favoriten

Öffne **Internetradio** im Hauptmenü oder drücke **Stations** (Globus). Wähle mit **↑/↓** einen Sender und starte ihn mit **Play**. Der lachende Smiley schaltet das Herz für den gewählten Sender um. **FAV** zeigt die markierten Sender als eigene Liste.

| Senderliste | Favoriten |
| --- | --- |
| ![Werkssender in der Senderliste mit Herzmarkierungen](screenshots/display-sender.png) | ![Favoritenliste mit Groove Salad und Sunshine Live](screenshots/display-favoriten.png) |

## Alarme einrichten

1. Drücke **Setup → Play**, um **Alarme** zu öffnen. Wähle einen der fünf Plätze und bestätige mit **Play**.
2. Schalte den Alarm in der ersten Zeile mit **Play** oder **→ (OK)** an oder aus. Das wirkt sofort. Öffne **Stunde**, **Minute**, **Quelle**, **Lautstärke**, **Helligkeit** oder **Dauer** mit **→** und ändere den Wert mit **↑/↓**. Unter **Quelle** wählst du einen Sender oder **Weckton**. Bei einem Sender siehst du unten den Namen zur gewählten Nummer.
3. Das Radio übernimmt geänderte Werte beim Verlassen des Felds oder Profils oder nach zwei Sekunden Eingabepause automatisch. Stunde und Minute gibst du mit je zwei Ziffern ein. In der Übersicht kannst du einen konfigurierten Alarm durch langes Halten der zugehörigen Taste **1–5** umschalten.

Im Browser findest du unter **Alarme** die Felder **Wecksignal** und **Weckdauer (Minuten)**. Speichere dort mit **Alarm übernehmen**. Der lokale Weckton funktioniert ohne Netzwerk und springt automatisch ein, wenn der gewählte Stream ausfällt. Die **Dauer** stellst du je Alarm auf **0 bis 1440 Minuten** ein. Bei **0** zeigt das Gerät **Unbegrenzt** und du beendest den Alarm von Hand.

Beim Navigieren bleibt die Alarmhelligkeit aktiv. **Stop** hält die Wiedergabe an. Nach Ablauf der Weckdauer oder wenn du **Power** am Gerät oder auf der Fernbedienung beziehungsweise **⏻ Standby** im Browser drückst, endet der Alarm. Die Wiedergabe stoppt und die große Uhr erscheint bei normaler Helligkeit. Wenn der Alarm beendet ist, schaltet **Power** in Standby.

![Alarmliste mit fünf Plätzen und zwei eingeschalteten Alarmen](screenshots/display-alarme.png)

| Alarmprofil · obere Felder | Alarmprofil · Helligkeit und Dauer |
| --- | --- |
| ![Oberer Teil von Alarm 1 mit Ein-Aus-Schalter, Uhrzeit und Lautstärke](screenshots/display-alarmprofil.png) | ![Unterer Teil von Alarm 1 mit 20 Prozent Helligkeit und 30 Minuten Dauer](screenshots/display-alarmprofil-werte.png) |

## Einstellungen

Scrolle im Hauptmenü zu **Einstellungen**. Unterhalb von **Uhrzeit** folgen **Sprache**, **Bildschirmschoner** und **About**.

![Einstellungen mit Netzwerk, Helligkeit, Tastentest, Firmware und Uhrzeit](screenshots/display-einstellungen.png)

### Klang

Öffne **Einstellungen → Klang**. Unter **Profil** findest du Normal, Techno, Rock und Klassik. Darunter kannst du **Bass** und **Höhen** einzeln von −6 bis +6 dB einstellen. Im Browser findest du dieselben Einstellungen unter **Wiedergabe → Klang**. [Klang einstellen](bedienung.md#klang-einstellen)

### Netzwerk

Unter **Netzwerk** wählst du **LAN** oder **WiFi** und **DHCP** oder eine feste Adresse. Im WiFi-Modus zeigt dasselbe Menü die Suche, den Netznamen und das Feld für den Schlüssel. Beginne die WiFi-Suche bei aktiver LAN-Verbindung und gestoppter Wiedergabe. Die Adresse des Radios steht unten im Netzwerkmenü. [WiFi am Radio einrichten](bedienung.md#wifi-am-radio-einrichten)

| Netzwerk · LAN | Netzwerk · WiFi |
| --- | --- |
| ![LAN-Modus mit DHCP, Übernehmen und Beispiel-IP](screenshots/display-netzwerk-lan.png) | ![WiFi-Modus mit Suche, WiFi-Name und WiFi-Schlüssel](screenshots/display-netzwerk-wifi.png) |

![Liste gefundener WiFi-Netze mit zwei simulierten Netzen und Erneut suchen](screenshots/display-wifi-suche.png)

### Uhrzeit und Sprache

Unter **Uhrzeit** stellst du die Uhr von Hand oder wählst den Zeitabgleich per NTP. Unter **Sprache** zeigt der Haken die derzeit gewählte Sprache an.

| Uhrzeit · manuell | Sprache |
| --- | --- |
| ![Uhrzeit mit manueller Eingabe von Stunde und Minute](screenshots/display-uhrzeit.png) | ![Vier verfügbare Sprachen mit Haken neben Deutsch](screenshots/display-sprache.png) |

### Helligkeit und Bildschirmschoner

**Helligkeit** ändert das Licht im normalen Betrieb. Im **Bildschirmschoner** speicherst du eine eigene Helligkeit und eine Wartezeit. Im Beispiel wechselt das Display nach **120 Sekunden** zur großen Uhr und dimmt von **70 %** auf **20 %**. Der erste Tastendruck stellt **70 %** wieder her. Eine Wartezeit von **0 Sekunden** schaltet den Bildschirmschoner ab.

| Normale Helligkeit | Bildschirmschoner |
| --- | --- |
| ![Normale Hintergrundbeleuchtung auf 70 Prozent](screenshots/display-helligkeit.png) | ![Bildschirmschoner mit 120 Sekunden Wartezeit und 20 Prozent Helligkeit](screenshots/display-bildschirmschoner.png) |

### Tastentest, Firmware und About

Der **Tastentest** zeigt erkannte Tastendrücke. Unter **Firmware** steht die Geräteadresse für die Wartung im Browser. **About** zeigt Firmwarestand, Autor und Projektadresse. [Firmware installieren oder wiederherstellen](update.md)

| Tastentest | Firmware | About |
| --- | --- | --- |
| ![Tastentest mit der erkannten Pfeiltaste Hoch](screenshots/display-tastentest.png) | ![Firmwareansicht mit einer Beispiel-IP für die Wartung](screenshots/display-firmware.png) | ![About mit Firmwarestand, Autor und GitHub-Projektadresse](screenshots/display-about.png) |
