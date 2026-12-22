# TCP/IP mit lwIP

Dieser Port verwendet den Raw-API-Betrieb `NO_SYS` von lwIP. Er verbindet
eine IPv4-Netzwerkschnittstelle mit einem Treiber für Ethernet-II-Frames.
Die Ereignisschleife übergibt eingehende Frames, bedient die TCP-Zeitgeber
und speist die laufende Millisekundenuhr und eine Zufallsquelle ein.
TCP, ARP, UDP und DNS sind aktiviert. Für die IP-Adresse nimmt der Port
feste IPv4-Werte oder das Ergebnis des separaten DHCP-Clients an.

Der Ethernet-Treiber ergänzt und prüft die FCS. Der Port übernimmt
Mindestlänge und internen Ausrichtungsausgleich. `nx_lwip_receive`
kopiert einen empfangenen Frame. Der Sendecallback muss den Frame vor
der Rückgabe selbst übernehmen. Das erlaubt einen Treiber mit eigenem
DMA-Puffer. Alle Aufrufe erfolgen in derselben Ereignisschleife.

Das Empfangsfenster fasst vier MSS. Fehlt das erste Segment einer
Serie, darf lwIP pro Verbindung bis zu drei nachfolgende Segmente
mit insgesamt höchstens drei MSS und drei Paketpuffern zwischenspeichern.
Nach Eintreffen der Lücke kann der Decoder die ganze Serie übernehmen.
Für reine Fensteraktualisierungen bündelt der Port die freigegebenen
Bytes bis zur Schwelle von zwei MSS. Die unmittelbaren Bestätigungen
bei einer Sequenzlücke bleiben erhalten.

## Reproduzierbarer Test

Im Verzeichnis `firmware/open/network/tcp` ausführen.

```sh
make fetch
make test
```

`make fetch ARCHIVE=/pfad/zur/lwip-STABLE-2_2_1_RELEASE.tar.gz` verwendet
eine lokal vorhandene Datei. `make test` greift ausschließlich auf die
vorbereiteten Quellen zu. `make test LWIP_SRC=/pfad/zu/lwip` baut mit
einer separat bereitgestellten Quelle.

Verwendet wird lwIP 2.2.1, Tag `STABLE-2_2_1_RELEASE`, Commit
`77dcd25a72509eb83f72b033d219b1d40cd8eb95`. Das Programm prüft das Archiv
auf SHA-256 `ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539`
und liest den Commit aus dem Archiv. Der entpackte Quellcode enthält
seine BSD-Lizenz in `COPYING`. [Projektrelease](https://github.com/lwip-tcpip/lwip/tree/STABLE-2_2_1_RELEASE)

Der Test verbindet zwei lwIP-Schnittstellen über einen Ethernet-Puffer.
Er prüft ARP-Anfrage und -Antwort, die Wiederholung eines absichtlich
verlorenen ersten SYN, den TCP-Verbindungsaufbau und den beidseitigen
Verbindungsabbau. Der Client verarbeitet die geteilten Kopfzeilen einer
synthetischen HTTP-Antwort mit dem openNoxon-Streamparser und vergleicht
die 2.000 Byte des Antwortinhalts. Der Test läuft ohne Sockets und
ohne Zugriff auf ein Radio. MAC/PHY-Anbindung, Hardware-Zeitgeber und
Zufallsquelle müssen für den Betrieb auf der Platine bereitgestellt werden.

Mit LLVM 21 und ARM-Newlib-Headern übersetzt `make arm-check
ARM_C_HEADERS=/pfad/zu/newlib` den Port und die lwIP-Kernmodule für
den ARM926EJ-S. Der Test mit Newlib 4.6.0 erzeugte ein verschiebbares
Objekt mit 47.416 Byte Code und Konstanten, 10 Byte initialisierten
Daten und 40.868 Byte BSS. Für den abschließenden Firmware-Link
benötigt es noch die ausgegebenen C-Bibliothekssymbole.
