# Audio auf dem NOXON iRadio Main V1.4

## Eigener Treiber ab 10:24

Die folgenden Komponenten laufen ohne den Originalplayer.

- [board_audio.c](../standalone/board_audio.c) puffert 16.384
  Stereoframes. Nach 12.288 Frames beginnt der stummgeschaltete Vorlauf.
  Erst nach mindestens 2.208 Nullframes und bestätigter Synchronisation
  wird der DAC freigegeben. Die erste Rampe umfasst 1.024 Frames.
  Mute und Stop wirken zusätzlich zur Softwarelautstärke auf GPIO5.
- [av_port.c](../standalone/av_port.c) konfiguriert DCO0, I²S-Port 4,
  PTU und die GPIOs für den DAC. Der 13063-Zweig bei
  `0x6019a894–0x6019a948` setzt außerdem GPIO13 als Ausgang auf High.
  Eine Ausführung des Originalpfads im ARM926-Modell ergab dafür die
  Maske `0x2000` an `0xffff0404` und `0xffff0408`.
- [av_counter.c](../standalone/av_counter.c) richtet für die
  1394-Zeitbasis DCO3 ein. Der Startpfad von 6921 bei `0x60204a28`
  setzt im LLC-Register `0xb3000048` den Wert `0x10000008`. Die
  Originaldiagnose bei `0x60203aa0` bezeichnet Bit 28 als
  `cycleTimer`. Der Treiber erhält den Ethernet-Takt und die
  Ethernet-Korrekturregister. Der UART-Test vergleicht die
  Zählerdifferenzen über ein Zeitfenster von 12 ms.
- [av_dma.c](../standalone/av_dma.c) befüllt Kontext 62 mit acht
  Stereoframes je Paket. Bei 44.100 Hz entstehen pro Paket
  196.608.000 / 44.100 Ticks. Die Restakkumulation vermeidet eine
  fortlaufende Rundungsabweichung. Das erste Wort `0x26000044`
  beschreibt die verbleibenden 68 Bytes. Es folgen der Zeitstempel
  und 16 AM824-Wörter mit dem Label `0x40`. Das Quellpaket liegt
  standardmäßig in einem eigenen SDRAM-Bereich ab `0x60200000`.
  Das FIFO liegt im AHB0-SRAM, die LAN-Puffer im AHB1-SRAM.
  Die [Diagnoseprofile](../standalone/README.md#wiederholbare-audiotests-über-j1)
  können den freien Bereich vor den LAN-Puffern nutzen. Die
  Übertragung zählt erst, wenn der fünf Bit breite Schreibzähler
  genau um eins weitergelaufen ist. Beim ersten Paket prüft die
  Diagnose zusätzlich Header, Zeitstempel und das erste Nullsample
  am fest zugeordneten Speicherplatz.

Die ARM-Diagnose bei `0x600457ec` ordnet der Portkonfiguration
`0x22` AM824, Raw Audio und 24-Bit-Slots zu. Die Originalroutinen
ab `0x60118cf8` setzen das Label für die WARP-Routen. Die Ausführung
des Deframers im MIPS-Modell mit synthetischen Testwerten ergab für
−32768, +32767, Stille und −1 die Wörter `40800000`, `407fff00`,
`40000000` und `40ffff00`. Die Ergebnisse vom Radio sind im
Gerätetest getrennt
von den Modellbefunden festgehalten.

## Nachweise

| Bereich | Befund | Offene Zuordnung |
|---|---|---|
| Analoger Ausgang | Am Projektgerät waren der lokale T06-Testton und die T08-Wiedergabe über WLAN hörbar. Der T06-Ton enthält 440 Hz mit Ein- und Ausblendung bei −30,51 dBFS Spitze. Beide Tests verwenden den Originalplayer. T06-Gerätetest · T08-WLAN-Hörtest | Line-Out, Kanäle, Lautsprecher und tatsächliche Spannungen getrennt messen. Der Testton bestätigt die Ausgabe über den bereits initialisierten Originalpfad. |
| Audio-Bauteile | U9 trägt den Aufdruck **NXP TDA1517P**. U8 und U14–U16 tragen **JRC 4580**. Der Bereich um U9 enthält den zweipoligen Stecker JP1 und den unbestückten Platz K1. U9 und JP1 · U8 · U14–U16 | DAC-Typ, Signalweg zum Line-Out, Belegung von JP1 und Schaltung der Stummschaltung. |
| PCM im Original | Der Kaltstart lädt `AudioHWService`, `WaveStreamProcess` und `LpcmStreamProcess`. Die Werkskonfiguration meldet `audio/L16` für 44,1 und 48 kHz mit einem oder zwei Kanälen. Bootlog · Firmware 6921 | Die Formate beschreiben den Eingang des Players. Die PCM-Wortbreite, Kanalfolge und Taktrate am Wandler müssen gemessen werden. |
| Digitaler Ausgabepfad | Die Originalanwendung verwendet `NapAvPortOutput`, `AvAudioOutputFifoProcessor` und `ChekovDMA`. Die Diagnose meldet AES auf Port 3 und I²S auf Port 4, jeweils über Schnittstelle 0 als Ausgang. | Messpunkte für Daten, Takte und DAC-Leitungen, Aufbau der PTU-Pakete und Initialisierungsfolge. |
| DAC-Steuerung | Initialisierung in `HWCom.cpp` fragt zwei GPIO-Schnittstellen über die logischen HAL-Argumente **(4,4)** und **(4,5)** ab. Die Fehlerpfade nennen sie **DAC_NReset** beziehungsweise **DAC_NMute**. Beim Testton wechselte GPIO 5 auf High. | Elektrische Messpunkte und zeitlicher Zusammenhang mit Versorgung, Takten und Verstärkerfreigabe. |

Der eigene [PCM-Kern](README.md) liefert vorzeichenbehaftete, interleavte
16-Bit-Stereosamples. Die Geräteanbindung braucht einen Treiber, der diese
Samples in das tatsächlich verwendete AV-Port-Format überträgt. Er muss
die Takte, den FIFO oder DMA und das Stummschalten vor der ersten
Ausgabe beherrschen. Ein Software-Pegelwert begrenzt die Samples. Am
analogen Ausgang bestimmt zusätzlich die Schaltung den tatsächlichen
Pegel.

## Fundstellen in 6921

Die Original-BCD enthält ab Dateioffset `0x1720C` die
`0x31C73C` Bytes der SDRAM-Kopie ab `0x60008000`. Die SHA-256 dieses
Abschnitts ist
`7ac0a899dfbe0c285d3bbc8dd86f2a69ff1ef017663ed4df751ba082de3e0b95`.
Die Bytes wurden mit dem archivierten Paket
verglichen. Die Werks-CnE beginnt in der BCD bei `0x342684`.

| Stelle | Beobachtung |
|---|---|
| CnE +`0x2F9A` | `SinkProtocolInfo` führt die vier LPCM-Kombinationen auf. |
| `0x6019A614` bis `0x6019A634` | ARM-Aufruf über HAL-Tabellenposition `+0x80` mit Argumenten 4 und 4. Ergebnis in Objektfeld `+0x40`. Der Diagnosepfad bei `0x6019A638` verweist auf `DAC_NReset` bei `0x6019A82C`. |
| `0x6019A6C8` bis `0x6019A6E8` | Dieselbe HAL-Methode mit Argumenten 4 und 5. Ergebnis in Objektfeld `+0x44`. Der Diagnosepfad bei `0x6019A6EC` verweist auf `DAC_NMute` bei `0x6019A838`. |
| `0x6019A874` bis `0x6019A8B8` | Ein nach Hardware-ID verzweigter Pfad fragt zusätzlich (4,13) ab. 13063 fällt in diesen Zweig. Die zugehörige Diagnose nennt `PoweredUp` bei `0x6019A95C`. |
| `0x602C0064`, `0x602C0154` | Die Daten enthalten Zeiger auf die Formatnamen `I2SCompatible` und `I2S 32FS`. Der am Gerät aktive Eintrag bleibt zuzuordnen. |

### Registerbefunde für die erste eigene Ausgabe

| Bereich | Statisch beobachtete Zuordnung in 6921 |
|---|---|
| AV-Block | Die Diagnose ab `0x6021C5D8` liest ab Basis `0xE0010000`. Bei `+0x00` steht `avActivate`, bei `+0x04` `avCUUnitOn`, bei `+0x10` `avComConfig0`, bei `+0x20` und `+0x24` die CU-Konfiguration. Der Diagnoseabschnitt `0x6021C654–0x6021C69C` ordnet `+0x800` bis `+0x810` den Anzeigewerten für AV-Port, vorhandenen Port, ADAT, PWM und AES zu. |
| PTU-Block | Die Diagnose ab `0x6021D970` liest ab Basis `0xE0012000`. `+0x00`, `+0x04`, `+0x08` sind die drei PTU-Kontrollwörter. `+0x800` und `+0x804` zeigen FIFO-Empty und FIFO-Full. Die Diagnose benennt DMA-Abbruch bei `+0xC20` als Set- und bei `+0xC24` als Clear-Register. Die ursprüngliche Fehlerabfrage liest Bit 0 aus `+0xC24` bei `0x6021D9F4–0x6021DA04`. |
| Gemeinsame Initialisierung | Der einmalige Block `0x6019D5E8–0x6019D648` setzt im ersten PTU-Kontrollwort die Felder 1:0 und 5:4 auf 2 und löscht die Felder 17:16 und 23:20. Im AV-Block löscht er Bits 7:0 von `+0x00`, setzt Bit 16 von `+0x10` und schreibt 0 nach `+0x100`. Weitere Schritte stellen Port und FIFO separat ein. |

Der H03-Playerstatus
meldet bei Wiedergabe 44.100 Hz, 2.048 Samples pro Ausgabeblock und
`NapAvPortOutput` im Zustand `PLAYING`. Die Live-Diagnose an H03
ordnet Port 4 ab `0xE000C000` dem I²S-Ausgang mit 24-Bit-Slots,
Konfiguration `0x22` und Schnittstelle 0 zu. Dessen FIFO-Lookup zeigt
auf DMA-Kontext 62. Der Kontext ist im Paket-FIFO-Modus eingerichtet
und akzeptiert laut Diagnose maximal 72 Bytes pro Paket. Die Firmware
setzt Deskriptoren aus je acht 32-Bit-Wörtern in die Chekov-DMA-Tabelle
ab `0xB5004000` (Schreibroutine bei `0x601F6258`). Beim lokalen Testton
stieg die Befüllung von Port 4 und GPIO 5 wechselte von Low auf High.
Die elektrische Zuordnung zum DAC und der Paketinhalt müssen
am Ausgabepfad bestätigt werden.

Die ARM-Routine `0x60019328` setzt vor dem DMA-Transfer zwei
32-Bit-Wörter in den vom Framer bereitgestellten Puffer. Ab Offset 12
steht `0x26000000` mit der um 12 verminderten Objektlänge im unteren
Halbwort. Offset 16 enthält den korrigierten Zeitstempel im
24.576.000-Ticks-Zyklus. Der FIFO-Prozessor bei `0x60018F34` trägt die
Adresse des ersten Kopfs in das Deskriptorwort bei `+0x08` ein.
Er stößt den Transfer über `0xB5008000 + 4 × Endpunkt` mit
`0x800 + DMA-Kontext` an. Das Modell mit Kontext 62 prüfte diesen
Ablauf mit einer synthetischen Objektlänge und einem Zeitstempel über
den Sekundenwechsel. Der ARM-Pfad übernimmt die folgenden Audiodaten
aus dem vorhandenen Puffer. Die Formatumwandlung vor der Übergabe und
die reale Endpunktzuordnung erfordern weitere Befunde zum WARP-Framer.

Im MIPS-ELF bei `0x602DCB84` der SDRAM-Kopie ist die
WARP-Funktion `dmaStartOut` symbolisiert. Sie übersetzt den lokalen
Quelloffset durch Addition von `0xAC000000` und schreibt ihn in
das gleiche Deskriptorwort bei `+0x08`. Die bei H03 gelesene
DMA-Quelle `0xAC00175C` liegt damit im WARP-Speicherfenster.
Das andere eingebettete MIPS-Modul enthält den Deframer.
Seine Routentabelle wählt zwischen unveränderten 32-Bit-Samples,
Linksverschiebung um acht Bits und Rechtsverschiebung mit Formatmaske.
Die aktive Auswahl für den I²S-Ausgang folgt aus diesen Zweigen allein
nicht.

Der [Ausgabedienst](standalone_audio.h) liefert pegelbegrenztes S16-PCM
an ein Ausgabebackend mit gemeldeter freier Kapazität. Die Schnittstelle
wartet am Streamende auf das Abspielen des letzten Blocks und stoppt
den Ausgabepfad bei einem Fehler. Für die erste Platinenanbindung
müssen der aktive AV-Port, der 44,1-kHz-Takt, Wortbreite und Kanalfolge,
FIFO/DMA-Ziel sowie DAC-Mute und Reset bestätigt sein.

## Erster Messdurchlauf mit kleinem Signal

1. Am stromlosen Gerät die Masse am Line-Out gegen einen bekannten
   Platinen-GND prüfen. Zunächst den Line-Out an einem hochohmigen
   Messgerät erfassen. Den Lautsprecherzweig bei Bedarf differenziell
   messen. Ein Masseclip an einem unbekannten Lautsprecheranschluss
   kann den Verstärkerausgang kurzschließen.
2. Mit der laufenden Originalsoftware den Ruhepegel vor, während und
   nach PLAY und STOP messen. Für eine Referenz den bereits erprobten
   leisen Testton oder ein gleichwertiges vorhandenes Signal verwenden.
   Linken und rechten Line-Out-Kanal, Frequenz, Spitze und Ruhepegel
   getrennt festhalten. Den Pegel vor PLAY kontrollieren.
3. Kandidaten für Reset, Mute und Ausgangstakte anhand Leiterbahnen
   und Bauteilmarkierungen eingrenzen. Digitalpegel hochohmig erfassen.
   Aufzeichnung ab Einschalten, während Stille, während Wiedergabe,
   beim Stummschalten und nach STOP vergleichen. Bei I²S-Kandidaten die
   gemessenen Verhältnisse von Rahmen-, Bit- und gegebenenfalls
   Mastertakt sowie Bitversatz, Flanke und Kanalfolge dokumentieren.
   Die PCM-Quelle dient als Referenz für die Zuordnung.
4. Beim ersten eigenen Gerätetest den Ausgang mit Nullen starten
   und die Hardware-Stummschaltung aktiv halten. Nach überprüfter
   Initialisierungsfolge und stabilem Ruhezustand die Stummschaltung
   lösen und einen kurzen, weich ein- und ausgeblendeten 440-Hz-Ton mit
   höchstens **−50 dBFS Spitze** links, danach rechts ausgeben. Auf dem
   Oszilloskop Frequenz, Kanäle und Gleichspannung kontrollieren. Zum
   Abschluss Stille und Hardware-Stummschaltung prüfen, bevor der
   Lautsprecherpfad hinzukommt.

Die Befunde stammen aus vorhandenen Aufnahmen und der Offline-Auswertung.
Der elektrische Messdurchlauf steht aus.
