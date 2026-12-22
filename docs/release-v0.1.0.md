# openNoxon v0.1.0

Erste öffentliche Vorschau der eigenständigen Firmware von DM1OK für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**.

## Funktionen

- **Wiedergabe** · MP3-Radiostreams über LAN oder 2,4-GHz-WiFi, Favoriten und neun Senderspeicher. Fünf Plätze sind zusätzlich am Gerät erreichbar.
- **Netzwerk** · DHCP oder feste IPv4-Daten, WiFi-Suche, WPA2-Personal und Eingabe des Profils am Gerät oder im Browser.
- **Verwaltung** · Mobile Weboberfläche mit Radio-Softtasten, Senderverwaltung, CSV-Import und -Export sowie Einstellungsübersicht als JSON. Deutsch, Englisch, Spanisch und Französisch.
- **Uhrenradio und Anzeige** · Drei Sekunden Startlogo, große Uhr mit aktiven Alarmen und Wiedergabe- oder Stoppsymbol, automatischer Wechsel nach einstellbarer Wartezeit, NTP und elf Helligkeitsstufen.
- **Alarme** · Fünf tägliche Termine mit eigenem Sender, Pegel und Licht.
- **Hausautomation** · MQTT-Client mit Broker-Konfiguration, einstellbarem Topic-Pfad, Statusmeldungen und Home Assistant Discovery.

## Gerätetest am 22.12.2026

v0.1.0 wurde auf einem NOXON 90elf V1.4 mit Hardware-ID **13063.2** und Bootloader **2.6856** geprüft.

- **Kaltstart** · Bei der Sichtprüfung war das openNoxon-Logo nach dem Einschalten am Netzschalter etwa drei Sekunden sichtbar. UART bestätigte den Menüstart und die LAN-Adresse per DHCP.
- **Zwei Alarme** · UART bestätigte die Zeile `Alarm:1 - 7:30 2:8:05` über der Uhrzeit.
- **Stop und Play** · UART bestätigte die Stop-Anzeige ohne Sendernamen und mit Prozentpegel. Play startete Sunshine Live erneut. Das Play-Symbol stand vor dem Sender, und die Uhransicht blieb geöffnet.

## Build und Installation

`openNoxon-v0.1.0-build.zip` enthält den Quellstand und die Build-Skripte. `SHA256SUMS.txt` dient zur Prüfung der ZIP-Datei. Die installierbare BCD baust du mit dem TerraTec-Originalpaket 6921 und der LAN-MAC-Adresse deines Radios. Folge dazu der [Build- und Update-Anleitung](update.md).

Für das Update braucht das Radio einen funktionsfähigen Bootloader 2.6856, ein LAN-Kabel und einen Router mit DHCP. Unterstützt sind MP3-Streams über HTTP und kompatible WPA2-Personal-Netze mit AES/CCMP. Die Vorschau bevorzugt den am Gerät erprobten WiFi-Kanal 1 bei der Anmeldung.

Vor der Installation bitte Senderliste und Einstellungen exportieren. WiFi- und MQTT-Kennwörter separat bereithalten. Nutze die Weboberfläche und MQTT im vertrauenswürdigen Heimnetz.

Zum Ausprobieren im frisch entpackten Quellbaum `make -C firmware/open serve` starten und die [Weboberfläche des Simulators](http://127.0.0.1:8765/geraet) öffnen.

[Releases](https://github.com/g3orgs/openNoxon/releases) · [Bedienung](bedienung.md)
