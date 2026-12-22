# NOXON iRadio Main V1.4 – Ethernet-Transport

## Projektgerät und Nachweisgrenze

Am Projektgerät sitzt ein BridgeCo DM840E-CQL mit einem Davicom
DM9161BEP an U6. Die laufende Anwendung 6921 meldet MACB für die
Ethernet-Schnittstelle. Der T08-Gerätetest bestätigt Ethernet mit
DHCP und MP3-Streaming. Die folgenden Registerbefunde stammen aus
der Offline-Disassemblierung der Anwendung 6921. Der Geräteversuch
lief mit dem Originaltreiber. Der eigene lwIP-Test verwendet
simulierte Ethernet-Frames. Platine
· Ethernet-Gerätetest

## MACB, Rücksetzen und MDIO

**Basisadresse `0xE0017000`.** Der reguläre MACB-Start ab
`0x6003EBE0` übergibt das Literal bei `0x6003EFAC` an die
Erkennungsroutine `0x60204EC0`. Die Erkennung liest
`base+0xFC` und erwartet mit Maske `0x000F0000` den Wert
`0x00010000`. Die separate Kabelerkennung verwendet bei
`0x60205BE4` dieselbe Basis. Die CPU-Mapping-Tabelle des laufenden
Geräts führt die MMIO-Region als ungepuffert und ohne Cache.
Gesicherte MMU-Tabelle

| Teil | Beobachtung in der 6921-Anwendung |
|---|---|
| Rücksetzen im SoC | Der MACB-Start ruft bei `0x6003EEA4` den allgemeinen Reset-Helfer mit Maske `0x100` auf. Dieser schreibt bei `0x6022623C` und `0x60226254` nach `0xE0007020` beziehungsweise `0xE0007024`, jeweils gefolgt von einer kurzen Wartefolge. Die Aufrufe sind Teil des Originalstarts. Die Funktion der Takt- und Pin-Steuerung beim späteren eigenen Einstieg ist noch offen. |
| Innere MACB-Initialisierung | Der Pfad bei `0x6020551C` schreibt `0x30` nach `base+0x00` und `0x803` nach `base+0x04`. Er löscht Status, sperrt Quellen über `+0x2C`, nullt die Queue-Adressen bei `+0x18/+0x1C` und vergleicht ausgewählte Register mit den erwarteten Werten. |
| MDIO-Bereitschaft | `0x60205030` setzt Bit 4 in `base+0x00`. `0x60205340` prüft Bit 2 in `base+0x08`. Nach Abschluss liest `0x6020532C` die unteren 16 Bits aus `base+0x34`. |
| PHY-Lesen und Schreiben | Beide Befehle verwenden `base+0x34`, PHY-Adresse in Bits 27–23 und Registernummer in Bits 22–18. `0x60205354` setzt für Lesen `0x60020000`. `0x60205384` setzt für Schreiben `0x50020000` und ergänzt die 16 Datenbits. Beide Routinen begrenzen Adresse und Registernummer auf 0–31. |
| PHY-Auswahl | Der Scan ab `0x6003EEFC` liest Register 1 an Adressen 0–31 und wartet je Transaktion mit einem Zähler von 5.000 Abfragen. Antworten mit 0 oder `0xFFFF` gelten als ungültig. Die gefundene Nummer wird bei `0x6003F000` gespeichert. Aus diesem Code folgt keine feste Nummer für den DM9161BEP. |
| PHY-Reset und Status | Die PHY-Routine `0x601FF60C` enthält einen Zweig, der MDIO-Registernummer 0 auf `0x8000` schreibt und auf das Löschen von Bit 15 wartet. Die abgeleitete Register-1-Statusabfrage bei `0x601FB700` beobachtet Bit 2 als Link. Der Softwaretreiber nennt sich `DM9161A`. Das ist ein Treibername, der Chipaufdruck am konkreten Board lautet DM9161BEP. |
| Teilereinstellung | `0x602057E8` setzt Bits 15–14 in `base+0x04`. Der reguläre Start ruft diese Funktion bei `0x6003F0F0` mit Wert 2 auf. Eine reale MDC-Frequenz und das Taktverhalten beim eigenen Einstieg müssen gemessen werden. |

Der eigene Treiber braucht zunächst nur Identifikation und
MDIO-Lesen. Für den ersten Versuch bleiben der PHY-Reset und
die DMA-Register unberührt. MII/RMII-Auswahl, Pegel und Pinmux
sind aus diesem begrenzten Codeausschnitt nicht ableitbar.

## DMA-Spuren im regulären Start

| Bereich | Statisch beobachteter Aufbau |
|---|---|
| Empfang | Die Anwendung reserviert bei `0x6003F104–0x6003F178` 8.192 Byte für 64 Puffer zu 128 Byte und 512 Byte für 64 Deskriptoren zu je 8 Byte. Ringbasis wird bei `0x602058AC` nach `base+0x18` geschrieben. Die Pufferadresse liegt im ersten Wort. Der Treiber löscht Bit 0 zum Übergeben an DMA, setzt Bit 1 am Ringende und testet Bit 0 beim Empfang. Bei der Verarbeitung prüft er Bit 15 und 14 im zweiten Wort auf Framegrenzen. Der Verbraucher bei `0x600139D8–0x600139E8` begrenzt die Länge aus dem unteren 11-Bit-Feld auf 1.518 Byte. |
| Senden | Die Anwendung reserviert ab `0x6003F1A4` 2.048 Byte Puffer und zwei Deskriptoren zu je 8 Byte. Ringbasis wird nach `base+0x1C` geschrieben. Die Initialisierung hinterlegt im zweiten Wort `0x800087FF` und am Ringende `0xC00087FF`. Die Rückgewinnung ab `0x60204F54` prüft Bit 31. Der Sendestart setzt bei `0x60205984` die Bits 9 und 3 in `base+0x00`. |
| Speicher und Interrupt | Der Originaltreiber prüft die Adressausrichtung und reserviert die Bereiche mit Allokatorparameter 7. Bedeutung und konkrete DMA-Adressen dieses Parameters sind hier nicht rekonstruiert. Die Anwendung registriert bei `0x6003F200–0x6003F224` Handler 116. Der erste eigene Test kann mit Polling arbeiten, bis Interrupt-Routing und Quittierung separat belegt sind. |

Die MMU-Tabelle der 6921 zeigt SDRAM ab `0x60000000` mit
Write-back-Cache und die Region ab `0x70000000` ohne Cache
mit Schreibpuffer. Damit ist noch keine DMA-Adresszuordnung
für die eigene Anwendung belegt. Vor dem ersten DMA-Start
müssen CPU- und DMA-Sicht der Adressen, Reservierung,
Cache-Pflege und Reihenfolge der Eigentumswechsel feststehen.
Die Ringgröße allein genügt dafür nicht.

## Implementierte Bausteine und Modelltest

Der eigene [MACB-Baustein](noxon_macb.c) liest die Kennung und
einen PHY-Wert über geordnete Register-Callbacks. Die Wartezeit
ist vor und nach der Leseanforderung begrenzt. Er kann die
Management-Schnittstelle für den Lesevorgang kurz einschalten,
in diesem Fall nur bei deaktiviertem Empfang und Sender.
Nach dem Aufruf ist der vorherige Kontrollwert wiederhergestellt.
PHY-Schreiben und Controller-Reset bleiben außerhalb dieses Bausteins.

Die Funktionen für Deskriptoren prüfen Ausrichtung, Adressüberlauf,
TX-Länge und RX-Grenzen. Sie bereiten die beiden Wörter für den
lokalen Speicher vor oder lesen aus einem stabilen Abbild des Rings.
Ein vorbereiteter TX-Deskriptor bleibt im Besitz der CPU. Die
Funktionen übergeben ihn nicht an DMA. Die RX-Analyse prüft
Eigentümerbits, Start, Ende und Umlauf sowie die verfügbare Länge.

Die [Tests](test_noxon_macb.c) simulieren Kennung, MDIO-Abschluss,
Wartezeitfehler vor und nach dem Auftrag, Lesefehler, Adressgrenzen
und ein RX-Frame über das Ringende. Der Testlauf auf ARM926
verwendet Rückrufe mit simulierten Registern und Speicher.
Für die Prüfung am Rechner kann `probe_macb_test` separat
als Programm gebaut werden.

```sh
cc -O2 -Wall -Wextra -Werror -pedantic -std=c11 -DNX_MACB_STANDALONE_TEST \
  firmware/open/platform/noxon_macb.c firmware/open/platform/test_noxon_macb.c \
  -o /tmp/test-opennoxon-macb
/tmp/test-opennoxon-macb
```

## Kleinster Nachweis für eine eigene Netzwerkschnittstelle

1. Auf dem noch laufenden Originalpfad oder mit einer separaten
   verifizierten Testanwendung die MACB-Kennung prüfen. Bei
   funktionierendem Takt ausschließlich die zum Linktest nötigen
   MDIO-Register lesen. An der ermittelten PHY-Adresse die
   Identifikationsregister 2 und 3 sowie den Link beim Einstecken
   und Abziehen des Kabels am UART ausgeben. Die Adresse nicht
   fest eintragen, bevor sie reproduzierbar festgestellt ist.
2. Mit nachgewiesenen DMA-Adressen und geschützten Rändern um
   Ring und Datenpuffer in einem isolierten Ethernet-Segment einen
   bekannten Frame empfangen und einen zurücksenden. Auf beiden
   Seiten Bytes und Länge vergleichen. Den Test bei fehlendem
   Link mit festem Timeout beenden. Erst bei erfolgreicher
   Rückgabe der Deskriptoren wiederholen.
3. Die getesteten Ein- und Ausgabefunktionen als Transport an
   lwIP `netif` binden. ARP, DHCP und TCP mit Mitschnitt auf der
   Gegenseite prüfen. Die MAC-Adresse aus der geräteeigenen
   Konfiguration übernehmen. Für das erste Webupdate bleibt der
   bestehende Recovery-Pfad über LAN relevant.
   Wiederherstellung

Untersucht wurden die beiden Referenzen auf `0xE0017000`, die
direkt aufgerufenen Initialisierungs-, MDIO- und Ringfunktionen
sowie die vorhandenen Projektlogs. Der Dump basiert auf dem
bekannten SHA-256 des Originalpakets 6921 und der
SDRAM-Kopiertabelle.
Kein Register des Projektgeräts wurde für diese Analyse gelesen
oder beschrieben.
