# openNoxon v0.1.1-portable.1

Vorschau für das TerraTec **NOXON 90elf V1.4** mit Bootloader **2.6856**.

## Automatische Geräte-MAC

openNoxon liest die LAN-MAC beim Start aus dem aktiven `MAC0`-Eintrag im Flash des Radios. Das Installationspaket lässt sich dadurch für weitere Geräte desselben Modells vorbereiten. Die WiFi-Adresse stammt aus dem Funkmodul.

## Installation

Das Installations-ZIP enthält die fertig gebaute Anwendung und ein Python-Skript. Das Skript kombiniert die Anwendung mit dem lokalen TerraTec-Originalpaket 6921 zur geprüften v2-BCD. Die erzeugte BCD lässt sich anschließend auf der Update-Seite des Bootloaders per LAN hochladen. [Installationsanleitung](update.md)

Der separate Quellcode-Download enthält die zur veröffentlichten Anwendung gehörenden Quellen und Buildskripte. [Lizenzen](lizenzen.md)

## Gerätetest

Der NOXON startete mit Build **18:35**, las seine vorhandene LAN-MAC und erhielt per DHCP wieder eine Adresse. Webstatus und UART bestätigten die Übernahme der Einstellungen. Die Wiedergabe über LAN wurde geprüft.

Der Versuch eines reinen Anwendungsupdates mit BCD v1 blieb im 6856 bei 98 Prozent stehen. Über dessen regulären Neustart ließ sich der vorherige Build wieder starten. Das Installationspaket verwendet deshalb den am Radio geprüften v2-Ablauf mit lokal bereitgestellten TerraTec-Daten.
