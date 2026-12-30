# openNoxon

openNoxon ist eine eigenständige Firmware von **DM1OK** für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**. Das Radio spielt Internetradio-Streams ab und lässt sich über die Gerätetasten, die Fernbedienung oder eine Weboberfläche im Heimnetz bedienen.

[Releases](https://github.com/g3orgs/openNoxon/releases) · [Handbuch](docs/bedienung.md) · [Menüs in Bildern](docs/menue-bilder.md) · [Menüplan als PDF](docs/menuestruktur.pdf) · [Installation und Wiederherstellung](docs/update.md) · [Lizenzen](docs/lizenzen.md)

## Firmware für das Radio

- **v0.1.2** ist der stabile und für den Alltag empfohlene Stand. Die Rückkehr von der WLAN-Vorabversion wurde am NOXON 90elf über LAN geprüft. [Stabiles Release](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.2) · [Installieren oder zurückwechseln](docs/update.md)
- **v0.1.3-manual-ap.1** erprobt die manuelle Wahl eines Zugangspunkts im gespeicherten WLAN. Suche und Rückkehr zum bisherigen Zugangspunkt funktionierten am Radio. Die Anmeldung am zweiten Testzugangspunkt scheiterte. [Vorabversion](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.3-manual-ap.1) · [Bedienung](docs/bedienung.md#im-selben-wlan-den-zugangspunkt-wechseln) · [Geräteabnahme](docs/wlan-zugangspunkte-test.md)
- Auf **`test/ir-wlan-optimierung`** liegt der Quellcode für weniger CPU-Aufwand im Audio-Service und beim Befüllen der WLAN-Sendewarteschlange. Die ARM926-Modelltests bestanden. Die Abnahme von Fernbedienung und Wiedergabe am Radio steht aus. [Testbranch](https://github.com/g3orgs/openNoxon/tree/test/ir-wlan-optimierung)

## Das NOXON 90elf

![TerraTec NOXON 90elf mit Fernbedienung und openNoxon-Startlogo auf dem Display](docs/screenshots/noxon-90elf.png)

Das Leipziger Fußballradio 90elf startete im August 2008 und übertrug alle Spiele der 1. und 2. Bundesliga live. TerraTec brachte 2009 gemeinsam mit dem Sender das NOXON 90elf auf den Markt. An Spieltagen rief die erste Sendertaste die Bundesliga-Konferenz auf. Nach dem Verlust der Bundesliga-Audiorechte endete das Fußballprogramm im Juni 2013. [Wikipedia](https://de.wikipedia.org/wiki/90elf) · [Gerätevorstellung bei PCMasters](https://www.pcmasters.de/news/13371455-terratec-stellt-noxon-90elf-vor.html) · [Bericht zur Einstellung bei Digital Fernsehen](https://www.digitalfernsehen.de/news/empfang/radio/nach-rechteverlust-90elf-wird-eingestellt-411504/)

## Funktionen

- 📻 **Internetradio** · MP3-Streams direkt oder aus M3U-Listen über HTTP und HTTPS, eigene Senderlisten, Favoriten und neun Senderspeicher. Je nach Firmware-Build auch AAC und Ogg Opus. [Sender hinzufügen](docs/bedienung.md#sender-und-speicherplätze-verwalten)
- 🎚️ **Klang** · Über LAN stehen Normal, Techno, Rock und Klassik sowie Bass und Höhen von −6 bis +6 dB zur Verfügung. Über WLAN spielt das Radio automatisch neutral. [Klang einstellen](docs/bedienung.md#klang-einstellen)
- 📡 **Netzwerk** · LAN und 2,4-GHz-WiFi mit WPA2-Personal. IPv4-Konfiguration per DHCP oder manuell. [Deutschlandfunk über WLAN im Gerätetest](docs/wlan-audio.md#https-live-streams-auf-portable10)
- 📱 **Weboberfläche** · Steuerung und Einstellungen im Browser mit mobiler Ansicht. Sender lassen sich bearbeiten, sortieren und per CSV importieren oder exportieren. Die [Debug-Ansicht](docs/bedienung.md#wiedergabe-und-wlan-diagnostizieren) zeigt Streamdaten, Puffer und CPU-Zeit.
- 🕒 **Uhrenradio** · Große Uhr mit aktiven Alarmen und Wiedergabestatus, NTP und einstellbarer Bildschirmschoner. Fünf tägliche Alarme mit eigener Lautstärke, Alarmhelligkeit und Weckdauer. Jeder Alarm kann mit einem Sender oder dem lokalen Weckton starten. Bei einem Streamausfall übernimmt der Weckton automatisch. [Alarme einrichten](docs/bedienung.md#alarme)
- 💡 **Anzeige** · openNoxon-Startlogo, elf Stufen für die Hintergrundbeleuchtung und eine eigene Helligkeit für den Bildschirmschoner.
- 🏠 **Hausautomation** · MQTT mit einstellbarem Topic-Pfad und Home Assistant Discovery.
- 🌐 **Vier Sprachen** · Deutsch, Englisch, Spanisch und Französisch. Deutsch ist voreingestellt.

## Bass und Höhen einstellen

Drücke am Radio oder auf der Fernbedienung **Setup** und öffne **Einstellungen → Klang**. Im Browser findest du den Abschnitt unter **Wiedergabe → Klang**. Wähle eines der Profile **Normal**, **Techno**, **Rock** oder **Klassik** oder stelle Bass und Höhen einzeln ein. **0 dB** ist neutral. [Schritt für Schritt](docs/bedienung.md#klang-einstellen)

## Ansichten

### Display

Die LCD-Vorschau bildet das 128 × 64 Pixel große Display mit weißer Schrift auf blauem Grund ab.

**Home · Wiedergabe**

![Wiedergabeansicht mit Sunshine Live, Lautstärke und Uhrzeit](docs/screenshots/display-home.png)

**Info · Radiowecker**

![Große Uhr mit zwei aktiven Alarmen und dem laufenden Sender](docs/screenshots/display-radiowecker.png)

**Hauptmenü**

**Setup** öffnet das Hauptmenü mit vorausgewähltem Menüpunkt **Alarme**.

![NOXON-Hauptmenü mit Alarmen, Internetradio, Wiedergabe und Einstellungen](docs/screenshots/display-hauptmenue.png)

### Weboberfläche

![openNoxon-Weboberfläche im Simulator mit Wiedergabe und Senderverwaltung](docs/screenshots/webinterface.png)

## Installation

Die Anleitung führt von den Downloads bis zum ersten Start auf dem Radio. Das Installationspaket erstellt die BCD lokal aus dem separat erhältlichen TerraTec-Paket 6921. Unter Windows genügt dafür ein Doppelklick. [Von der TerraTec-Firmware zu openNoxon](docs/update.md)

## Simulator

Der Simulator benötigt einen C-Compiler, Make und Python 3. Er nutzt denselben Bedienkern wie die Firmware. Die Weboberfläche enthält die Fernbedienung, Senderverwaltung und Einstellungen. Die Werkstatt zeigt das blau-weiße LCD und bietet simulierte Netz- und Wiedergabezustände. [Weboberfläche](http://127.0.0.1:8765/geraet) · [LCD-Werkstatt](http://127.0.0.1:8765/werkstatt?view=lcd)

```sh
make -C firmware/open serve
```
