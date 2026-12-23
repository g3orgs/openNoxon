# openNoxon v0.1.1-portable.4

Vorschau für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**. Der Build heißt **openNoxon-08:25**. Das Datum im Bootloader ist **2026-12-23 08:25:00**.

- **Weckdauer pro Alarm** · Am Gerät und im Web lassen sich 0 bis 1440 Minuten einstellen. Mit 0 bleibt der Alarm bis zum Standby aktiv. Bei einer Dauer von mindestens einer Minute schaltet das Radio nach Ablauf automatisch in Standby. [Alarmprofil mit Screenshot](menue-bilder.md#alarme-einrichten)
- **Alarmhelligkeit** · Während eines Alarms hat die im Profil gewählte Helligkeit Vorrang vor dem Bildschirmschoner. Mit **Power** lässt sich der Alarm vorzeitig beenden.
- **LCD-Uhr** · Bei einer fehlgeschlagenen LCD-Übertragung versucht die Firmware die Ausgabe erneut. Dadurch wird auch der Minutenwechsel im Bildschirmschoner nach einem Übertragungsfehler angezeigt.
- **Webinterface** · Die Gerätefernbedienung hat eine **⏻ Standby**-Taste. Unter **Uhrzeit** lässt sich die Helligkeit des Bildschirmschoners per Schieberegler einstellen.

## Gerätetest

Der NOXON startete nach dem Update über Bootloader 2.6856 und erhielt per LAN eine DHCP-Adresse. Die vorhandenen Alarmprofile waren weiterhin verfügbar.

- **08:15** · Die per UART ausgelesene LCD-Uhrzeile wechselte von 08:14 auf 08:15. Die Beleuchtung stieg beim Alarm von 20 auf 80 % und blieb auch nach der Wartezeit des Bildschirmschoners bei 80 %. Der LAN-MP3-Stream lief ohne neue Audiofehler weiter. Der Power-Befehl über UART beendete den Alarm, stoppte den Stream und schaltete die Beleuchtung aus.
- **08:16 bis 08:17** · Der zweite Alarm weckte das Radio aus dem Standby, startete den Stream und hielt die Alarmhelligkeit von 40 %. Nach etwa einer Minute schaltete das Gerät bei 08:17 automatisch zurück in Standby. Über UART wurden leere LCD-Zeilen, 0 % Beleuchtung und der gestoppte Player geprüft.

Nach dem Test wurden die ursprünglichen Einstellungen gespeichert. NTP synchronisierte sich erneut und der zuvor laufende Sender wurde wieder gestartet.

## Installation

Unter Windows 10 und 11 erstellt **BCD erstellen** die Installationsdatei per Doppelklick. Für die Erstellung wird das TerraTec-Originalpaket 6921 benötigt. Sichere bei einem Update deine Einstellungen und Sender vor dem Hochladen. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.4/openNoxon-v0.1.1-portable.4-windows.zip) · [Schritt-für-Schritt-Anleitung](update.md) · [Lizenzen und Quellcode](lizenzen.md)
