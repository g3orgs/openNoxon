# Teststand für Fernbedienung und WLAN-Senden

Der Branch basiert auf der WLAN-Vorabversion `v0.1.3-manual-ap.1`. Er verkürzt Aufrufe des Audio-Service ohne aktive Testausgabe. Beim Befüllen der WLAN-Sendewarteschlange liest der Treiber ausgerichtete Datenwörter mit 32 Bit. Die Reihenfolge der Schreibzugriffe und die Behandlung unausgerichteter Daten bleiben gleich.

## Geprüft

- Ein Host-Test prüft die gesendeten Bytes bei verschiedenen Pufferausrichtungen und Restlängen. Er prüft auch Schreibfehler und den nächsten Sendeversuch danach.
- Die ARM926-Modelltests bestanden. Der Modellvergleich lieferte dieselben NEC-Tastenereignisse und dieselbe Folge von WLAN-Schreibzugriffen. Der Build ließ sich bytegleich wiederholen.

## Am Radio ausstehend

Die LAN-Übertragung des Testpakets endete vor der vollständigen Validierung im Bootloader. Anschließend startete die zuvor installierte WLAN-Vorabversion. Das Gerät wurde später auf die stabile **v0.1.2** zurückgesetzt.

Für die Abnahme sind Setup, Info, Lauter und Leiser sowie Halten und Loslassen bei laufender Wiedergabe zu prüfen. Der WLAN-Vergleich braucht denselben lokalen MP3-Stream mit 128 kbit/s und identischer Sendetaktung vor und nach der Installation. Bis dahin gilt **v0.1.2** als empfohlene Firmware. [Stabiles Release](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.2)
