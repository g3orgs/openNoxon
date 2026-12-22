# NOXON iRadio Main V1.4 – LCD-Transport

## GPIO und Beleuchtung

Der UART-Mitschnitt aus T01
enthält die beiden vom LCD-Dienst benutzten GPIO-Objekte. A0 gehört zu
GPIO 8, die Beleuchtung zu GPIO 9. Der ursprüngliche Konstruktor
initialisiert A0 bei `0x600CB3C0–0x600CB41C` und die Beleuchtung bei
`0x600CB420–0x600CB45C` jeweils als Ausgang mit Pegel Low. Die drei
HAL-Methoden verwenden 32-Bit-Schreibzugriffe.

| Methode im SDRAM der 6921 | Register | Wirkung für den LCD-Pfad |
|---|---|---|
| `0x60019AE4` | `0xFFFF0404` | Ausgang einschalten. Die Methode schreibt `1u << Index`. |
| `0x60019AFC` | `0xFFFF0408` | Ausgang auf High setzen. |
| `0x60019B10` | `0xFFFF040C` | Ausgang auf Low setzen. |

`0x600CB010` setzt A0 für Befehle auf Low. `0x600CB0D4` setzt A0
für Pixelbytes auf High. Die A0-Maske ist `0x100`, die Lichtmaske
`0x200`. Diese Indizes bezeichnen GPIOs, keine Kontakte von J2.

Die allgemeine Routine `UIHWInterface::setLCDBacklightState` beginnt
bei `0x6009394C`. Sie arbeitet mit Zuständen 0, 1 und 2 und ruft für
die übersetzten Funktionen ON und DIM jeweils ausschließlich
Setzen oder Löschen auf. Ein Zweig behandelt Dimmzustand und Aus
gleich. Die ON/DIM-Funktionen werden im Konstruktor ab
`0x60093C84` über HAL übersetzt. Die allgemeine Routine beweist
keinen beschalteten DIM-Ausgang am Projektgerät. Der untersuchte
LCD-Konstruktor benutzt für GPIO 9 binäre Pegel. Der ST7565S-Befehl `81 2B`
gehört zum LCD-Kontrast und läuft getrennt vom GPIO für das Licht.

Der [eigene GPIO-Adapter](noxon_lcd_bus.c) setzt diese beiden Masken
über einen vom Aufrufer bereitgestellten 32-Bit-Schreibzugriff.
Er setzt A0 vor jedem Byte des synchronen SPI-Callbacks. Für die
Beleuchtung setzt er 0 Prozent auf Low und 100 Prozent auf High.
Bei Zwischenwerten bleibt der Ausgang unberührt. Diese
Lichtzuordnung folgt dem untersuchten Softwarepfad. Die optische
Wirkung der beiden Pegel bleibt am Gerät zu prüfen.

Der [Treiber für das 90elf V1.4](../standalone/board_lcd.c) ersetzt
diese einfache Lichtfunktion. Die Zuordnung bei `0x60325290` der 6921
verwendet GPIO 9 für ON und GPIO 15 für DIM. Der Treiber schaltet die
Paare (ON, DIM) in der Reihenfolge 00, 01, 11 oder umgekehrt. Bei den
Zwischenstufen wechselt Timer 2 zwischen benachbarten Paaren.
Beispielsweise besteht eine Periode bei 60 % aus vier Phasen DIM und
einer Phase mit beiden Ausgängen aktiv. Die prozentuale Einstellung ist
kein Messwert der Leuchtdichte.

Bei 13:58 aktivierte erst die Sammel-ID 125 in Slot 7 des Controllers
die Interrupts von Timer 2 (ID 110) auf dem Radio. 29.983 AHB-Takte
pro Phase und fünf Phasen ergeben bei 74,9568 MHz rund 500 Hz.
Bei 0, 50 und 100 % bleibt der Timer aus. Für NOR-Schreibvorgänge
pausiert die PWM. Bei einem Fehler bleiben drei feste Stufen nutzbar.
Messungen mit Musik und Webzugriff

## SPI0 in 6921

Die ursprüngliche LCD-Ausgabe übergibt jeweils ein Byte an
`0x6001ED04`. Das Trampolin springt nach `0x00581200` in den ITCM
und benutzt die Schreibmethode `vtable+0x1C` des über den Filedeskriptor
gefundenen Geräts. Der Builder ab `0x60044620` enthält einen
Hardware-SPI- und einen Slavepfad. Die Board-Konfiguration für den
Namen `spi0` liegt bei `0x602B12A0` und beginnt mit `01 08 00 01`.
Bei der Hardwarevariante ist das erste Byte ungleich null die
Auswahlbedingung. Die Vorgabe bei Offset 12 ist 15.000.000. Sie fließt
in die Divisorwahl des Hardwaretreibers ein. Eine wirkliche
SCK-Frequenz lässt sich daraus ohne die gemessene Taktbasis und den
Zustand am Board noch nicht angeben.

| Stelle im Hardwarepfad | Statisch beobachteter Zugriff |
|---|---|
| `0x6015EC8C–0x6015EDE8` | Basis `0xE0003000`. Initialisierung und Formatbits in `+0x00`, Masken in `+0x0C`, zusätzlich `0x00782850` nach `+0x18`. |
| `0x6015E950–0x6015EA44` | Normaler Schreibpfad mit Software-FIFO und IRQ. Die Treibervariable bei Objekt-Offset `+0x7B` wird vor der Übertragung nach `0xE0013100` geschrieben, am Ende folgt dort Null. |
| `0x6015EBE4–0x6015EC30` | Polling-Pfad. Prüft Bit 3 des Statusregisters `0xE0003004` und schreibt je ein Byte nach `0xE000301C`, sobald dieses Bit frei ist. Auch hier liegen die 32-Bit-Schreibzugriffe vor und nach der Schleife bei `0xE0013100`. Die Schleife bestätigt nur die Aufnahme durch die FIFO. |
| `0x600A44D0–0x600A4520` | IRQ-Handler prüft Statusbit 2 für den Sendepfad und Bit 4 für den Empfangspfad. Der Sende-Handler bei `0x6015E758` schreibt mit `strb` nach `+0x1C`. Der Empfangs-Handler bei `0x6015E708` liest mit `ldrb` aus `+0x20`. |

Der reine GPIO-Adapter implementiert keine neuen SPI-Registerwerte.
Die elektrische Funktion von `0xE0013100`, die CS-Leitung und der
Zeitpunkt der letzten SCK-Flanke müssen vor einem eigenen SPI-Backend
bestätigt werden. Der im Original sichtbare Polling-Pfad wartet vor
dem Einreihen auf Platz. Er enthält keinen sichtbaren Abschlusswait
auf die letzte Flanke. Für den Adapter muss `spi0_byte` synchron
fertig werden, da das nächste Byte A0 ändern kann.

## Erster Nachweis am Gerät

1. Mit installiertem T08 passiv an J2 messen und die Leitungen für
   CS, SCK, Daten, A0 und Beleuchtung zuordnen. Eine vollständige
   Aktualisierung beim Start oder Menüwechsel erfassen. Für die
   Beleuchtung zwischen den erreichbaren Originalzuständen wechseln.
   Auf einen konstanten Pegel oder periodische Pulse achten.
2. SCK-Frequenz, Flanke zum Einlesen, CS-Ruhepegel und Zeit von der
   letzten SCK-Flanke bis zum nächsten A0-Wechsel gegen die
   Befehlsfolge und Pixelbytes aus dem T02-Test
   abgleichen. Auch den Pegelverlauf während des Einschaltens erfassen.
3. Die erste eigene Anwendung zunächst mit UART-Kennung und
   statischem LCD-Testbild prüfen. Ziel sind ein eigener Einstieg,
   ein lesbares Bild in korrekter Ausrichtung und das binäre
   Schalten des Lichts. Paket und Rückweg für genau diesen Test
   separat freigeben. Wiederherstellung

Zur statischen Prüfung wurde das Originalpaket 6921 mit seinem bekannten
SHA-256 geprüft und die Kopiertabelle für SDRAM und ITCM ausgewertet.
Die Bereiche stammen bei SDRAM aus `0x401571D4–0x4047390F`.
Die ITCM-Tabelle kopiert `0x40478F38–0x4047C15B` nach `0x00580000`.
Die Schritte zur Rohdisassemblierung stehen in der
Analyse des Originalstarts.
`make -C firmware/open/platform test-ui` führt den eigenen Adapter
auf ARM926 aus. Der Test prüft GPIO-Register, Masken, A0 vor jedem
SPI-Byte, Abbruch beim simulierten SPI-Fehler und die beiden
Beleuchtungszustände. Die Register des echten Geräts wurden dabei
nicht beschrieben.
