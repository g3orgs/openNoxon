# openNoxon

openNoxon ist eine eigenständige Firmware von **DM1OK** für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**. Das Radio spielt Internetradio-Streams ab und lässt sich über die Gerätetasten, die Fernbedienung oder eine Weboberfläche im Heimnetz bedienen.

[Releases](https://github.com/g3orgs/openNoxon/releases) · [Handbuch](docs/bedienung.md) · [Menüplan als PDF](docs/menuestruktur.pdf) · [Update und Wiederherstellung](docs/update.md) · [Lizenzen](docs/lizenzen.md)

## Funktionen

- 📻 **Internetradio** · MP3-Streams über HTTP, eigene Senderlisten, Favoriten und neun Senderspeicher.
- 📡 **Netzwerk** · LAN und 2,4-GHz-WiFi mit WPA2-Personal. IPv4-Konfiguration per DHCP oder manuell.
- 📱 **Weboberfläche** · Steuerung und Einstellungen im Browser mit mobiler Ansicht. Sender lassen sich bearbeiten, sortieren und per CSV importieren oder exportieren.
- 🕒 **Uhrenradio** · Große Uhr mit aktiven Alarmen und Wiedergabestatus, NTP und einstellbarer Bildschirmschoner. Fünf tägliche Alarme mit eigenem Sender, Pegel und Licht.
- 💡 **Anzeige** · openNoxon-Startlogo und elf Stufen für die Hintergrundbeleuchtung.
- 🏠 **Hausautomation** · MQTT mit einstellbarem Topic-Pfad und Home Assistant Discovery.
- 🌐 **Vier Sprachen** · Deutsch, Englisch, Spanisch und Französisch. Deutsch ist voreingestellt.

## Ansichten

![openNoxon-Weboberfläche im Simulator mit Wiedergabe und Senderverwaltung](docs/screenshots/webinterface.png)

Die LCD-Vorschau bildet das 128 × 64 Pixel große Display mit weißer Schrift auf blauem Grund ab.

![Simuliertes NOXON-Hauptmenü](docs/screenshots/display-hauptmenue.png)
![Simuliertes Uhrenradio mit Alarmzeiten und Wiedergabestatus](docs/screenshots/display-uhr.png)

## Installation

Das Release-Archiv enthält den Quellcode und die Build-Skripte. Das installierbare BCD-Paket wird lokal mit dem TerraTec-Paket 6921 und der LAN-MAC-Adresse des Radios gebaut. Die Installation erfolgt per LAN über den Bootloader. [Build, Update und Wiederherstellung](docs/update.md)

## Simulator

Der Simulator benötigt einen C-Compiler, Make und Python 3. Er nutzt denselben Bedienkern wie die Firmware. Die Weboberfläche enthält die Fernbedienung, Senderverwaltung und Einstellungen. Die Werkstatt zeigt das blau-weiße LCD und bietet simulierte Netz- und Wiedergabezustände. [Weboberfläche](http://127.0.0.1:8765/geraet) · [LCD-Werkstatt](http://127.0.0.1:8765/werkstatt?view=lcd)

```sh
make -C firmware/open serve
```
