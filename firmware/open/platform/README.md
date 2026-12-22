# Eigenständiger ARM926-Plattformtest

Der Test enthält eigenen ARM-Startcode, einen eigenen UART1-Sendepfad und
einen optionalen Durchlauf mit der eigenen Radiooberfläche. Er läuft
ohne Bibliotheken oder Laufzeitcode von 6921. Der vorhandene Bootloader
bleibt als möglicher Einstieg für eine spätere Anwendung vorgesehen.

## Bauen und prüfen

Benötigt werden Clang mit ARM-Ziel, LLD, LLVM-Objektwerkzeuge sowie
Python 3 mit Unicorn 2 und ARM926-Unterstützung.

```sh
make -C firmware/open/platform test
make -C firmware/open/platform test-ui
```

Werkzeuge lassen sich über `CLANG`, `LLD`, `LLVM_NM`, `OBJCOPY` und
`PYTHON` wählen. `BUILD` erlaubt einen separaten Ausgabeordner.
Die drei ELF- und Rohdateien unter `build/` sind Entwicklertests.
Die Dateiendung `.bin` bezeichnet hier einen flachen Codeblock mit
eingebettetem Initialisierungswert. Die Bootloader-Webseite erwartet
eine zur Hardware passende BCD-Datei.

| Test | Abdeckung auf ARM926 |
| --- | --- |
| `probe-nor-model` | Einstieg an der dokumentierten Anwendungsadresse im NOR `0x40140080`. Unicorn bildet die Region als nur lesbaren, ausführbaren Speicher ab. |
| `probe-sdram-model` | Eigene ausführbare Region im SDRAM ab `0x60008000`. |
| Beide Plattformmodelle | Stack und AAPCS-Ausrichtung, IRQ/FIQ maskieren, initialisierte Daten kopieren, BSS löschen und fehlerhafte Initialisierungsdaten melden. Benutzerprivilegien führen zum Halt vor Speicher- und UART-Zugriff. |
| UART1 | Ausschließlich 32-Bit-Zugriffe auf FIFO-Status `0xE000202C` und Sendedaten `0xE0002030`. Vollständige Kennzeile, verzögert freier FIFO und begrenzte Wartezeit bei Blockade geprüft. |
| `probe-ui-model` | Eigener UI-Code, Startaktionen für Audiopegel, Beleuchtung und simuliertes LAN, Radio öffnen, Groove Salad, Play, Playing, Stop und verspätete Rückmeldung. |
| IR und Anzeige im UI-Test | NEC-Datenwort mit Adress- und Kommandoprüfung, Ziffern 0–9, Vor/Zurück. Acht Textzeilen im LCD-Puffer, ST7565S-Befehle in beiden Ausrichtungen, Seitenübertragung, Abbruch beim ersten Busfehler und Lichtwert über getrennten Callback. |
| DHCP | DISCOVER, OFFER, REQUEST und ACK mit Beispieldaten. Der Test prüft Lease-Daten und ignoriert unpassende Transaktionsnummern und abgeschnittene Antworten. |
| Einstellungen | Export und Import aus der Oberfläche, simulierte Unterbrechung vor dem Commit und Rückfall auf die vorherige Kopie bei CRC-Fehler. |
| HTTP | In zwei Teile zerlegte 302-Antwort, MP3-Erkennung bei HTTP 200, Übergang zu den unverbrauchten Nutzdaten und Fehler bei abgeschnittenen Kopfdaten. |
| PCM | Beidseitige Dämpfung um 20 dB, Stille bei zu wenigen Frames und nach Stop sowie Ablehnung einer Rückmeldung mit altem Wiedergabetoken. |

Die Zeichenkette `openNoxon native platform probe` bestätigt den Start.
Der kombinierte Test meldet danach die Ergebnisse von UI, DHCP,
Einstellungsspeicher, HTTP und PCM einzeln über UART.

## Arbeitsannahmen für die Platine

Die Linkerdatei des Prüfmodells reserviert 48 KiB für das Image,
SDRAM ab `0x60014000` für eigene Daten und den Stack ab `0x60018000`.
Diese Aufteilung gilt nur für die Modelltests. Die Adressen liegen im Bereich, den die
Originalanwendung verwendet. Ein späterer Test muss daher bestätigen,
dass der Speicher beim Einsprung frei und beschreibbar ist. Für das
Modell sind privilegierter ARM-Modus, ausführbarer Code, SDRAM und UART1
vorgegeben. Im UART-Test bleiben Takt, Teiler und Pinmux beim vorigen
Zustand. T01 zeigte für den frühen App-Einstieg am Gerät lesbare Ausgabe
bei 57.600 Baud. Einstieg und UART1

| Funktion | Nächster Nachweis |
| --- | --- |
| SDRAM und Interrupts | Einschaltzustand, MMU und Cache, sichere Ausführungs- und Arbeitsregion, Interrupt-Controller, Timer. Der Modelltest läuft synchron mit maskierten IRQ/FIQ. |
| Anzeige und Beleuchtung | Der GPIO-Adapter steuert A0 vor jedem SPI-Byte und kennt die binären Lichtpegel. J2, SPI0, Chip Select, Versorgung, Verzögerungen und mögliche Dimmung müssen elektrisch geprüft werden. [SPI0 und Beleuchtung](LCD-TRANSPORT.md) |
| Tasten, Drehregler und IR | Die IR-Funktion verarbeitet bereits erfasste NEC-Wörter. Erfassung, Signalzeiten, Wiederholungen und Loslassen brauchen einen Timer oder passenden Empfangstreiber. Die Tastenmatrix und der Drehgeber brauchen eine Pinzuordnung und Entprellung. Tastenbefunde |
| Audio | Die UI erzeugt Play, Stop und Pegelaktionen. Die PCM-Schlange dämpft fertig dekodierte Samples. Für hörbare Ausgabe fehlen MP3-Decoder, Transport der Samples über den BridgeCo-Audiopfad sowie die Ein- und Ausschaltreihenfolge des Verstärkers. |
| Netzwerk | Eigenständige Ansteuerung von Ethernet-MAC und PHY, DMA-Puffer und Interrupts, TCP/IP mit DHCP. Für Broadcom 4318 sind die konkrete Schnittstelle, der Treiber und die zugehörigen Firmware- und Kalibrierungsdaten zu klären. |
| Update und Recovery | Die Start- und LCD-Tests beschreiben weder Flash-Protokoll noch BCD-Annahme. Der 6921-Rückweg per vorhandenem Bootloader und Ethernet ist separat am Gerät belegt. Wiederherstellung |

Die Emulatorregionen lassen versehentliche MMIO- oder Flash-Zugriffe als
Fehler auffallen. Das Programm führt keine Geräteerkennung aus und
aktiviert keine weiteren Peripherieblöcke. Der Test bedient keine
Hardware. Ein späteres Aufspielen erfordert ein gesondert geprüftes
Paket und einen für diese Anwendung bestätigten Einstieg.
