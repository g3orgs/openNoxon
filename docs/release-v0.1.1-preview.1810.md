# openNoxon v0.1.1-preview.1810

Vorschau für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**.

- Die Uhransicht zeigt die aktiven Alarme im Format `Alarm: (1) 6:30 Uhr (2) 7:00 Uhr`.
- Die Haus-Taste der Fernbedienung öffnet direkt die Wiedergabeansicht. Zweimal **Back** führt über die Senderliste ins Hauptmenü.
- Der Simulator und die Webvorschau stellen das LCD mit weißer Schrift auf blauem Grund dar.
- Das Handbuch beschreibt Tasten, Menüs, Netzwerk, Senderverwaltung, Weckfunktionen, MQTT und den Simulator. Der Menüplan ist für eine A4-Seite ausgelegt. [Handbuch](bedienung.md) · [Menüplan als PDF](menuestruktur.pdf) · [Menüplan als PNG](screenshots/menuestruktur.png)

## Gerätetest

Build **18:10** wurde am NOXON installiert. UART bestätigte die beiden Testalarme in der Uhransicht. Ein Druck auf die Haus-Taste der echten Fernbedienung öffnete von dort direkt die Wiedergabe. UART erfasste den Tastendruck und den Wechsel der Ansicht.

## Upload-Datei erzeugen

Das Build-Archiv enthält Quellcode, Build-Skripte, Handbuch und Menüplan. Die installierbare `.bcd`-Datei entsteht lokal aus diesem Quellstand, dem TerraTec-Paket 6921 und der LAN-MAC des jeweiligen Radios. Diese Datei wird anschließend im Bootloader über LAN hochgeladen. [Build und Update](update.md)
