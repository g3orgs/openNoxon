# openNoxon v0.1.1-portable.6

Vorschau für das **TerraTec NOXON 90elf V1.4** mit Bootloader **2.6856**. Unter **Einstellungen → About** steht der Build **openNoxon-v0.1.1-preview.wake-tone**. Das Build-Datum im Bootloader lautet **2026-12-23 14:35:55**.

## Weckton und Ersatz bei Streamausfall

- **Weckton auswählen.** Am Radio unter **Alarme → Alarmplatz → Quelle** den **Weckton** wählen und **Übernehmen** bestätigen. Im Browser unter **Alarme → Wecksignal** den **Weckton** wählen und **Alarm übernehmen** anklicken. Der lokale Ton funktioniert bei gültiger Uhrzeit auch ohne Netzwerk.
- **Automatischer Ersatz.** Bei einem Senderalarm übernimmt der lokale Weckton, wenn der Stream ausfällt oder die Wiedergabe innerhalb von 20 Sekunden nicht startet. Lautstärke, Helligkeit und verbleibende Weckdauer richten sich weiter nach dem Alarmprofil.
- **Alarm beenden.** Power beendet den Alarm und stoppt die Wiedergabe. Die Uhr bleibt bei normaler Helligkeit sichtbar. Ein weiterer Druck auf Power schaltet in Standby.

[Handbuch zu den Alarmen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.6/docs/bedienung.md#alarme)

## Am NOXON getestet

Nach einem Update über Bootloader 2.6856 blieben die gespeicherten Alarmprofile und Sender erhalten. Per UART wurden der direkt gewählte Weckton sowie der automatische Wechsel auf den Weckton bei unerreichbarem Stream und beim gezielten Abbruch eines bereits laufenden MP3-Streams geprüft. Die UART-Messung bestätigte in beiden Betriebsarten PCM-Ausgabe mit stabilem I²S-Sync. Power stoppte jeweils die Ausgabe und ließ die Uhr bei normaler Helligkeit sichtbar.

## Installation

Exportiere vor einem Update die Einstellungen und gespeicherten Sender. Entpacke das Windows-Paket vollständig und lege das separat heruntergeladene TerraTec-Originalpaket 6921 als ZIP in denselben Ordner. **BCD erstellen** erzeugt die Installationsdatei per Doppelklick. Python ist enthalten. [Windows-Paket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.6/openNoxon-v0.1.1-portable.6-windows.zip) · [TerraTec-Originalpaket 6921](https://www.noxon.ch/download/NOXON_90elf/Updates/TerraTec_NOXON_90elf_Firmware_6921.zip) · [Installation und Wiederherstellung](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.6/docs/update.md)

Für macOS und Linux gibt es ein separates Installationspaket. Das Quellpaket enthält die Buildskripte, Abhängigkeiten und Lizenzhinweise. [Installationspaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.6/openNoxon-v0.1.1-portable.6-install.zip) · [Quellpaket](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.6/openNoxon-v0.1.1-portable.6-source.zip) · [SHA-256-Prüfsummen](https://github.com/g3orgs/openNoxon/releases/download/v0.1.1-portable.6/SHA256SUMS.txt) · [Lizenzen](https://github.com/g3orgs/openNoxon/blob/v0.1.1-portable.6/docs/lizenzen.md)
