# openNoxon

Eigenständige Firmware von **DM1OK** für das TerraTec **NOXON 90elf V1.4**. Das Radio spielt eigene Internetradio-Streams ab und lässt sich über seine Tasten, die Fernbedienung oder die Weboberfläche bedienen.

**v0.1.0 · Erste öffentliche Vorschau**

**Am Gerät geprüft** · v0.1.0 lief auf einem NOXON 90elf V1.4 mit Bootloader **2.6856**. Beim Kaltstart war das openNoxon-Logo etwa drei Sekunden sichtbar. Die Uhr zeigte zwei aktive Alarme. Stop blendete den Sender aus, und Play startete ihn erneut in derselben Ansicht.

[Releases](https://github.com/g3orgs/openNoxon/releases) · [Bedienung](docs/bedienung.md) · [Update und Wiederherstellung](docs/update.md) · [Versionshinweise](docs/release-v0.1.0.md)

- 📻 **Internetradio** · MP3 über LAN oder WiFi, Favoriten und neun Senderspeicher.
- 📱 **Weboberfläche** · Sender bearbeiten, sortieren und per CSV austauschen. Netzwerk, Anzeige und Radio vom Handy einstellen.
- 🕒 **Uhrenradio** · Große Uhr mit aktiven Alarmen und Wiedergabesymbol, NTP, Bildschirmschoner und fünf tägliche Alarme.
- 🏠 **Hausautomation** · MQTT mit einstellbarem Topic-Pfad und Home Assistant Discovery.
- 🌐 **Vier Sprachen** · Deutsch, Englisch, Spanisch und Französisch. Deutsch ist voreingestellt.

![openNoxon-Weboberfläche im Simulator mit Wiedergabe und Senderverwaltung](docs/screenshots/webinterface.png)

![Hauptmenü auf dem NOXON-Display](docs/screenshots/display-hauptmenue.png)
![Große Uhr mit Sender und Lautstärke auf dem NOXON-Display](docs/screenshots/display-uhr.png)

Das Release-Archiv enthält die Build-Dateien. Die installierbare Firmware erzeugst du lokal mit dem TerraTec-Paket 6921 und der LAN-MAC-Adresse deines Radios. Sichere vor der Installation deine Einstellungen und Senderliste. [Build und Update](docs/update.md)

Für WiFi wurde die Vorschau auf Kanal 1 am Radio erprobt.

## Ausprobieren

Für den Simulator genügen ein frischer Quellbaum, ein C-Compiler, Make und Python 3. Öffne nach dem Start die [Weboberfläche des Simulators](http://127.0.0.1:8765/geraet).

```sh
make -C firmware/open serve
```
