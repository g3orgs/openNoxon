# openNoxon

openNoxon ist eine eigenständige Firmware von **DM1OK** für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**. Das Radio spielt Internetradio-Streams ab und lässt sich über die Gerätetasten, die Fernbedienung oder eine Weboberfläche im Heimnetz bedienen.

[Releases](https://github.com/g3orgs/openNoxon/releases) · [Bedienung](docs/bedienung.md) · [Update und Wiederherstellung](docs/update.md) · [Versionshinweise](docs/release-v0.1.0.md)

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

![Hauptmenü auf dem NOXON-Display](docs/screenshots/display-hauptmenue.png)
![Uhrenradio mit Alarmzeiten und Wiedergabestatus](docs/screenshots/display-uhr.png)

## Installation

Das Release-Archiv enthält den Quellcode und die Build-Skripte. Das installierbare BCD-Paket wird lokal mit dem TerraTec-Paket 6921 und der LAN-MAC-Adresse des Radios gebaut. Die Installation erfolgt per LAN über den Bootloader. [Build, Update und Wiederherstellung](docs/update.md)

## Simulator

Der Simulator benötigt einen C-Compiler, Make und Python 3. Die Geräte-Weboberfläche ist nach dem Start unter Port 8765 erreichbar. [Weboberfläche des Simulators](http://127.0.0.1:8765/geraet)

```sh
make -C firmware/open serve
```
