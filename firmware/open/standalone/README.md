# Eigenständiges openNoxon für das NOXON 90elf

Der ARM926-Build startet bei `0x40140080`, der dokumentierten
Anwendungsadresse von Bootloader 6856. Der kleine NOR-Einstieg meldet sich
an J1, kopiert den eigenen Code in SDRAM, richtet Stack und BSS ein und
startet die Geräteschleife mit dem vorhandenen C-Bedienkern.

Das grafische LCD zeigt beim Start der openNoxon-Anwendung das Logo von
DM1OK für drei Sekunden, ab dem Ende der Übertragung zum Display.
DHCP, UART und die Tasten werden in dieser Zeit bereits bedient.
Ein Neustart zurück in die Anwendung zeigt das Logo erneut.
Bei einem Start in die Recovery übernimmt Bootloader 6856 die Anzeige.

## Bauen und prüfen

Vorausgesetzt sind Clang/LLD und LLVM-Objektwerkzeuge für ARM926,
Newlib-Header eines ARM-Toolchains und seine Softfloat-`libgcc.a`.
Die lwIP-Quellen lassen sich mit dem vorhandenen
[Abrufskript](../network/tcp/fetch_lwip.py) vorbereiten.

```sh
make -C firmware/open/network/tcp fetch
make -C firmware/open/standalone test
make -C firmware/open/standalone test-boot test-sdram package \
  ARM_C_HEADERS=/pfad/zu/newlib/include \
  BCD_TIMESTAMP=2026-12-21T10:00:00
```

`test-boot` braucht Unicorn 2 und prüft das gelinkte ARM-Image vom
NOR-Einstieg bis zur Ausgabe des Menüs an J1. Bei aktiviertem LCD
oder Ethernet endet dieser Test vor dem Zugriff auf die Peripherie
in der SDRAM-Laufzeit. `test-lcd` und `test-ethernet` prüfen die
Treiber separat im ARM-Modell. `test` prüft den Logo-Zeitraum mit
gleichzeitiger DHCP- und UART-Verarbeitung sowie DNS, HTTP-Weiterleitung
und die lokale MP3-Testdatei bis zur Ausgabe der PCM-Frames an ein
Test-Backend.

Das Testpaket `build/openNoxon-standalone-lab.bcd` verwendet den
Modell-36-Header, die Werkseinstellungen und Ressourcen aus dem
Originalarchiv. Der Anwendungsbereich enthält den neuen ARM-Build.
Der Bootloader bleibt in seinen eigenen NOR-Sektoren. Die kurze Reset-
Prozedur und der Original-Restore sind in der
[Wiederherstellung](../../../docs/wiederherstellung.md#durchgängiger-restore-nach-kurzem-reset)
beschrieben.

[Vorliegende Start- und Recovery-Messungen](../../../evidence/open-standalone/geraetetest.md)

### Release für ein NOXON 90elf V1.4 bauen

Die folgenden Pfade müssen absolut sein. Der Release-Build liest die
LAN-MAC aus den dauerhaften Geräteparametern des NOXON.
`BOARD_MAC` kann für einen gezielten Laborbuild eine LAN-MAC aus
zwölf Hexziffern vorgeben.

```sh
make -C firmware/open/network/tcp fetch
python3 firmware/open/codec/build_libmad.py --board-service \
  --archive "${LIBMAD_ARCHIVE:?}" --output "${LIBMAD_DIR:?}"
python3 firmware/open/network/build_bearssl.py --arm \
  --headers "${ARM_C_HEADERS:?}" --destination "${BEARSSL_DIR:?}"
make -C firmware/open/standalone release \
  RELEASE_VERSION=v0.1.1-portable.1 \
  BOARD_WEB_VERSION=openNoxon-18:35 BCD_TIMESTAMP=2026-12-22T18:35:00 \
  BCD_STOCK="${BCD_STOCK:?}" \
  BOARD_WLAN_FW_DIR="${BOARD_WLAN_FW_DIR:?}" \
  LIBMAD_DIR="${LIBMAD_DIR:?}" ARM_C_HEADERS="${ARM_C_HEADERS:?}" \
  BEARSSL_DIR="${BEARSSL_DIR:?}"
```

- `LIBMAD_ARCHIVE` verweist auf
  [libmad 0.16.4](../codec/README.md#optionaler-festkomma-build-für-arm926).
  `LIBMAD_DIR` und `BEARSSL_DIR` sind die Zielpfade für die Bibliotheken.
  Ein lokales BearSSL-Archiv lässt sich mit `--archive` angeben. Für HTTPS
  muss ein älterer BearSSL-Build, der nur WPA2 enthält, neu gebaut werden.
- Für AAC die [FAAD2-Festkommabibliothek](../codec/README.md#aac-lc-und-he-aac-v1)
  erstellen und zusätzlich `FAAD_DIR=/pfad/zur/faad-bibliothek` übergeben.
  `tools/build-portable-release.sh` baut sie, wenn `faad2-2.11.4.tar.gz`
  in den Release-Abhängigkeiten liegt.
- HTTPS-Streams verwenden BearSSL mit TLS 1.2, der per NTP synchronisierten
  Uhr und dem BCM4318-Zufallsregister. Die verwendeten CA-Zertifikate stehen
  in [stream_tls_roots.inc](../network/stream_tls_roots.inc). Aktualisiere die
  daraus abgeleiteten Trust Anchors mit `brssl ta` aus BearSSL, wenn sich
  die öffentlichen Zertifikatsketten ändern.
- `BOARD_WLAN_FW_DIR` enthält `ucode5.fw`, `b0g0initvals5.fw`
  und `b0g0bsinitvals5.fw` aus [OpenFWWF 5.2](../platform/BCM4318.md#diagnosebuild-mit-funkfirmware).
  Diese Vorschau bevorzugt für die WiFi-Verbindung Kanal 1 und sucht
  bei Bedarf auch auf anderen Kanälen. Sie startet mit der
  TerraTec-Funkinitialisierung und der Antennenwahl des PHY.
- `BCD_STOCK` verweist auf das vom Hersteller bereitgestellte **6921**
  für das NOXON 90elf als ZIP oder BCD. Das Werkzeug prüft dessen
  SHA-256 und übernimmt die passenden Konfigurations- und Ressourcenblöcke.
- LLVM 21 wird standardmäßig als `clang-21`, `ld.lld-21` und
  `llvm-objcopy-21` aufgerufen. `ARM_LIBGCC` lässt sich für eine
  andere ARM-EABI-Installation explizit setzen. Das Ziel `fetch`
  verwendet bei Bedarf ein lokales lwIP-Archiv über `ARCHIVE=/pfad/zur/datei`.

Die erzeugte Datei liegt für dieses Beispiel unter
`firmware/open/standalone/build/openNoxon-90elf-v1.4-v0.1.1-portable.1.bcd`.
[Installation und Wiederherstellung](../../../docs/update.md)

## Hardware im Laborbuild

- Der NOR-Einstieg initialisiert den SDRAM-Controller und prüft 64
  Einstellungen von [tgSDDel](../../../docs/sdram-kaltstart.md).
  Vor dem Start der Anwendung vergleicht er jedes kopierte Wort.
  `test-sdram` prüft die Registerfolge und die Zeitlimits sowie die
  Kalibrierung bei vertauschten Halbwörtern, Fehlern bei schmalen
  Zugriffen und instabilen Einstellungen. `BOARD_SDRAM_INIT=0` setzt
  einen bereits korrekt initialisierten SDRAM voraus.
- Mit `BOARD_ETHERNET=1` übernimmt der Polling-Treiber MACB und DM9161B.
  Beim Start liest er den aktiven `MAC0`-Eintrag der Geräteparameter. Der
  Ethernet-Build richtet DCO2 ein,
  setzt PHY und MACB zurück und reserviert die DMA-Puffer im AHB1-SRAM.
  Auf J1 zeigen DISCOVER, OFFER, REQUEST und ACK den DHCP-Ablauf.
- `BOARD_LCD_SELECT=3` aktiviert den SPI0-Transport mit den auf H03
  ausgelesenen Registerwerten. Das Make-Ziel `test-lcd` modelliert
  den SPI-Byteabschluss und die vollständige Ausgabe eines Bildes.
  Die drei OEM-Lichtstufen verwenden GPIO9 und GPIO15.
- `LIBMAD_DIR` bindet den optionalen
  [Festkomma-Decoder](../codec/README.md) für ARM926 ein. Der
  [Audiotreiber](../audio/BOARD.md) für V1.4 wird mit `BOARD_AUDIO=1`
  gebaut. Er unterstützt 44,1 kHz und verwendet I²S-Port 4.
- `BOARD_KEYS=1` aktiviert Fronttasten an GPIO10–12 und den
  NEC-Empfänger an GPIO6. Die Power-Taste hat bisher keine Aktion.
- `BOARD_IR_DIAG=1` misst mit `BOARD_KEYS=1` und `BOARD_AUDIO=1`
  den Abstand zwischen tatsächlichen Abfragen des IR-Eingangs. Auf der
  UART-Konsole setzt `^` die Messung zurück und `|` gibt die `IRGAP`-Zeile
  aus. Die Werte `_max` stehen in Zählertakten bei der ausgegebenen
  Frequenz `hz`. `_over` zählt Pausen über rund 0,5 ms. Jede Pause zählt
  für die Phase, die den größten Zeitanteil daran hatte. `_mixed` zählt
  davon die Pausen mit Phasenwechsel. Bei `wlan` zählt dafür nur der
  Wechsel zwischen WLAN und einer anderen Hauptphase. Dieselbe Pause
  erhält zusätzlich die WLAN-Teilphase mit dem größten Zeitanteil.
  `wlan_rx` umfasst das Auslesen des Empfangs-FIFO und die
  Prüfsummenprüfung im PIO-Treiber. `wlan_frame` misst die
  WPA2/CCMP-Verarbeitung in beiden Richtungen. `wlan_tx` umfasst das
  Einreihen ausgehender Frames, die Übergabe an den Funkchip und das
  Lesen des Sendestatus. `wlan_ctrl` zählt den übrigen WLAN-Dienst.
  Beim Übergang in den TCP/IP-Stack wird WLAN nur für einen
  verschachtelten Sendeaufruf erneut erfasst. Setze die Messung vor dem
  Streamstart und nach Beginn der PCM-Ausgabe getrennt zurück.
  Für einen Opus-Vergleich ergänze beim Bibliotheksbuild `--board-service`
  um `--silk-service`. In diesem Diagnosebuild schalten `{` und `}` die
  zusätzlichen SILK-Abfragen während der Wiedergabe ein bzw. aus.
- Unter **Einstellungen → Netzwerk → Modus WiFi** steht „WiFi suchen“.
  Der passive Scan benötigt gestoppte Wiedergabe und einen freien
  Funkchip. Bei bestehender WLAN-Verbindung zuerst LAN übernehmen.
  Netzname und Schlüssel lassen sich am Radio und auf der lokalen
  Konfigurationsseite eingeben.
- Der Entwicklungsstand bietet im Build mit `BOARD_WPA2=1` bei aktiver
  WLAN-Verbindung zusätzlich **Einstellungen → Netzwerk → Zugangspunkte**.
  Die Suche unterbricht das WLAN bei gestoppter Wiedergabe und zeigt
  passende BSSIDs der gespeicherten SSID mit Kanal an. Der Wechsel nutzt
  das gespeicherte Profil. Beim nächsten Start gilt die automatische
  Zugangspunktwahl.
  [Bedienung](../../../docs/bedienung.md#im-selben-wlan-den-zugangspunkt-wechseln)
- `BOARD_WLAN_DIAG=1` aktiviert `W` für die PCMCIA- und D11-Prüfung.
  Mit `BOARD_WLAN_FW_DIR` lädt `Z` nach STOP den Mikrocode
  und prüft seine Versionsmeldung. `N` sucht auf den 2,4-GHz-Kanälen
  1 bis 13 nach Beacons. [BCM4318-Diagnose](../platform/BCM4318.md)
- Im WLAN- und Audiobuild zeigt `J` die Sende-, Empfangs- und CCMP-Zähler
  der aktuellen oder letzten Verbindung. Bei gestoppter WLAN-Schnittstelle
  schaltet `K` für den nächsten Versuch die Softwarefilterung und die
  FCS-Fehlerdiagnose ein oder aus. `L` schaltet das DHCP-Unicast-Flag um.
  `U` schaltet die OFDM-Empfangsinitialisierung um. `[` und `]` wählen
  einen Kanal für den nächsten Verbindungsversuch. Kanal 0 sucht
  automatisch. Die Startvorgabe für diese Suche lässt sich beim Bauen
  mit `BOARD_WLAN_CHANNEL=1` auf Kanal 1 setzen. Ohne Angabe gilt 0.
  `E` wählt die Antennenvorgabe des PHY (0, Startwert), Main (1)
  oder Aux (2). `B` beschränkt die dem Zugangspunkt gemeldeten
  Datenraten auf seine Basisraten. `I` schaltet für den nächsten
  Verbindungsversuch den standardmäßig aktiven Funkstart nach TerraTec 6921 um.
  `C` wechselt zwischen 6 Mbit/s OFDM und 1 Mbit/s CCK auf unterstützenden
  APs. `R` begrenzt optionale Raten auf 6, 12, 24 Mbit/s oder hebt die
  Grenze wieder auf. Die Basisraten des AP bleiben erhalten. DHCP fordert
  standardmäßig eine Unicast-Antwort an.
- Bei gestoppter Wiedergabe wechselt `P` die MP3-Vorfüllung für den
  nächsten WLAN-Stream. Die Profile 0 bis 3 wählen 128, 256, 32 KiB und
  den direkten Decoderpfad. Der Ring fasst 384 KiB. Mit Ring startet
  der Audioausgang mit einer Sekunde PCM-Reserve, direkt und über LAN
  mit einer halben Sekunde. Kurze Dateien starten auch bei frühem EOF.
  `v` meldet Vorfüllstand, PCM-Lücken und seit Wiedergabestart gemessene
  Zeiten für WLAN, Netzwerk und Audio in ms. Die Aufrufe zur Bedienung
  der Hardware sind in den jeweiligen Zeiten enthalten.
  Die über UART gewählten Diagnoseeinstellungen gelten bis zum Neustart.
- `BOARD_WEB=1` aktiviert die Geräte-Webseite auf der LAN-IP. Geräte-,
  Wiedergabe- und Netzwerkeinstellungen verwenden denselben Bedienkern.
- `BOARD_MQTT=1` ergänzt die MQTT-Steuerung mit vorhandenem lwIP TCP.
  UART `M` zeigt den Verbindungsstatus. `test-mqtt` simuliert Broker,
  DNS und Netzwechsel über echte lwIP-Schnittstellen. Das NOR-Journal
  verwendet für ein konfiguriertes Brokerprofil V5. Neue Alarme, Favoriten
  oder erweiterte MQTT-Felder verwenden V6. Belegungen auf Platz 6 bis 9
  und ein aktiver Bildschirmschoner verwenden V7. Vor einem Wechsel auf
  eine ältere Version die Einstellungen und Senderliste sichern.
- `BOARD_SETTINGS=1` reserviert S71 und S72 der Anwendungspartition für
  das NOR-Journal. Die Firmware prüft NOR-Typ, Anwendungslänge und
  Sektorschutz vor dem ersten Schreiben. Nach einem Installieren der
  Hersteller-Firmware 6921 können die openNoxon-Daten überschrieben sein.
  UART `~RESTART` startet die eigene Anwendung neu, sobald die
  Wiedergabe gestoppt und alle vorgesehenen Schreibvorgänge beendet sind.
- `BOARD_LCD_FINE=1` prüft Timer 2 vor der Freigabe von elf Lichtstufen.
  Der [Gerätetest](../../../evidence/open-standalone/geraetetest.md#helligkeit-und-wiedergabe-1358)
  ergab Route 0 mit Sammel-ID 125 in Slot 7, Timer-ID 110 und 500 Hz PWM.
  UART `F` zeigt Lichtstufe, IRQ-Zähler, Taktabweichung in AHB-Takten
  und Fehlercode. `f` schaltet auf die festen Stufen um. Bei gestoppter
  Wiedergabe prüft `g` den Timer im statischen Rückfallmodus erneut.

Über J1 zeigt `?` das Menü als Text. `w/s/a/d` navigieren, Enter
bestätigt, `h` öffnet das Hauptmenü und `p` bestätigt oder startet
die Wiedergabe. `x` stoppt, `+/-` ändern die Lautstärke und `m`
schaltet stumm. `t` öffnet die Senderliste, `e` die Einstellungen,
`l` die Favoriten und `D` die Uhrenansicht. `y` markiert oder
demarkiert einen Favoriten, `b` entfernt gezielt die Markierung.
Im Audiobuild liefert
`v` PCM-Pegel, Pufferstand, Paketanzahl, Fehlerzähler und Portstatus.
Die GUI maskiert WLAN-Schlüssel in der seriellen Anzeige. Mit
`BOARD_SETTINGS=1` speichert das NOR-Journal die Konfiguration.

### Audio und Bedienung auf V1.4

Für den Polling-Betrieb ruft der Decoder während längerer Schleifen
`nx_board_service` auf. Dieser Aufruf versorgt den Audio-FIFO und
erfasst IR-Flanken. Das Buildskript ergänzt die Aufrufe in einer
temporären Kopie der geprüften libmad-Quellen.

```sh
python3 firmware/open/codec/build_libmad.py --board-service \
  --archive "${LIBMAD_ARCHIVE:?}" --output "${LIBMAD_DIR:?}"
make -C firmware/open/standalone test test-boot test-sdram test-lcd \
  test-ethernet test-cache test-keys test-av test-reboot package \
  BUILD=build/private/player BOARD_MAC="${BOARD_MAC:?}" BOARD_LCD_SELECT=3 \
  BOARD_AUDIO=1 BOARD_KEYS=1 LIBMAD_DIR="${LIBMAD_DIR:?}" \
  ARM_C_HEADERS="${ARM_C_HEADERS:?}" BCD_TIMESTAMP=2026-12-21T11:58:00
```

Der NOR-Start und die frühe Geräteinitialisierung erfolgen mit
ausgeschaltetem Datencache. Ab 08:25 vom 22.12.2026 aktiviert der
Gerätebuild mit Tasten und Audio die geprüfte Write-through-Zuordnung
für CPU-SDRAM nach der Initialisierung der Oberfläche. So steht sie
bereits im Menü vor dem ersten PLAY zur Verfügung. MACB und Chekov-DMA behalten
direkt adressierbare, ungecachte Puffer. Der Betrieb des
Instruktionscaches bei ausgeschalteter MMU ist im
[ARM926EJ-S-Handbuch, Abschnitt 4.3](https://www.microchip.com/content/dam/mchp/documents/OTH/ProductDocuments/DataSheets/ARM_926EJS_TRM.pdf#page=101)
beschrieben.

Ab 11:46 aktiviert `c` bei gestoppter Wiedergabe
den Write-through-Datencache. `i` wählt I-Cache ohne Datencache.
Die Adressen bleiben identisch. Nur der CPU-SDRAM bei `0x60000000`
bis `0x601fffff` wird gecacht. LAN- und Audio-DMA-Puffer sowie
Geräteregister liegen in ungecachten Bereichen. `v` meldet
Decodierdauer pro MP3-Frame in AHB-Takten und die getrennten
Füllstände des TCP- und Decoderpuffers.

Ab 11:58 verwendet `k` für die Lautstärkerechnung den vollen
24-Bit-Wert im Audio-FIFO. `j` schaltet zum leisen Vergleich
auf die frühere Rundung auf 16 Bit. Beide Befehle gelten auch
während der Wiedergabe. `v` zeigt den Vergleich zwischen
erwarteten und zurückgelesenen Worten des ersten hörbaren Pakets.
`z` gibt nach der Wiedergabe 128 unverstärkte PCM-Stereoframes
für den Vergleich mit einer Referenzdekodierung aus.

### Wiederholbare Audiotests über J1

Im Laborbuild führt `T` bei gestoppter Wiedergabe die
[stummen Prüfungen](av_test.c) aus. `V` zeigt Laufzeit, Player,
Teststatus, LCD-Initialisierung, LAN-Link, empfangene Frames, MP3-Bytes,
Tastenereignisse und verworfene UART-Ausgaben. `x` bricht ab.
Die Tests sind per UART beliebig wiederholbar. Sie speichern nichts im NOR.

Zunächst prüft die Firmware GPIO4 vor und nach der Konfiguration der
Audio-Pinmatrix mit stummgeschaltetem DAC. Dann vergleicht sie
die 1394- und LAN-Zähler mit dem Board-Timer. Zwei Einzelpakete bei
deaktiviertem Port trennen den DMA-Schreibvorgang vom Verbrauch im
Audioport. Die weiteren Durchgänge verwenden acht Stereoframes pro
Paket. Die Profile unterscheiden sich jeweils vom Standardprofil 0.

| Profil | Einstellung |
|---|---|
| 0 | Quelle im SDRAM, FIFO im AHB0, Kanal 0, Vorlauf 1 ms |
| 1, 2, 3 | Quelle im AHB1, zweiter Kanal oder DMA-Steuerwort 5 |
| 4, 5, 6 | Vorlauf 2 ms, Ethernet-Zeitbasis nur für Stille oder 180-Byte-FIFO |
| 7, 8 | FIFO im AHB1 mit Quelle im SDRAM oder ebenfalls im AHB1 |
| 9, 10, 11 | CU-Bit aus H03, PLL-Auswahl 0 oder Aktivierung vor dem Einschalten des Ports |
| 12–17 | Zeitgesteuerte Pakete mit 1, 0,5, 2, 4, 0,25 oder 0,125 ms Vorlauf |
| 18–20 | Drei weitere Werte für das Zeitstempelfenster von Port 4 |
| 21–25 | Vorbefüllung, ClearOnSync, 256fs oder früher DAC-Reset mit und ohne Vorbefüllung |
| 26–28 | Reihenfolge von AllAvOn und Activate aus 6921, Auswahl des Ports im Taktregister |
| 29–31 | Digitale PLL mit drei Referenzen. Profil 31 nutzt die H03-CSP-Werte und einen frühen DAC-Reset bei aktiver Stummschaltung. |

Der Befehl `Y` kombiniert jeden der 18 Portmodi mit jeder der sechs
Vorlaufzeiten. Die Profilnummer ist `32 + 6 × Portmodus + Zeitindex`.
Die Ausgabe nennt den Portmodus und die DMA-Nummer. Der Zeitindex ist
die DMA-Nummer minus neun. Das Profil 134 verwendet Portmodus 17 mit
1 ms Vorlauf und entspricht Profil 31 der Standardreihe. Profil 142
ist ab Build 13:30 nach einem Neustart voreingestellt. Es verwendet
250 µs für das erste und 2 ms Vorlauf für die folgenden Pakete.

Die Firmware misst für jedes Profil 300 ms lang, prüft die Anzahl der
Stereoframes pro Sekunde nach 50 ms Vorlauf und vergleicht die ersten Wörter im FIFO
mit der Quelle. Nur bei stabilem Gleichlauf und freigegebenem DAC ist
ein Profil wählbar. Nach einem weiteren Start mit Profil 0 und erneuter
GPIO-Messung gilt die Auswahl im RAM bis zum nächsten Test oder Neustart.
`G` prüft die in 11:03 erfolgreichen Portmodi mit unterschiedlichen
Vorlaufzeiten für das erste und für die folgenden Pakete. Ein Versuch
mit kurzzeitigem Gleichlauf kann nach 300 ms enden. Für die endgültige
Auswahl müssen I²S und DAC am Stück zwei Sekunden ohne beobachteten
Verlust bereit sein, bei laufender Stummschaltung. `S` prüft das zuletzt
gewählte Profil einzeln. Eine Eingabe wie `@102,250,750` mit Wagenrücklauf
testet Profil 102 mit 250 µs Startvorlauf und 750 µs Folgevorlauf.
Ergebnisse und Einstellungen bleiben im RAM.

Ein viertes Feld wählt ab Build 12:15 auch das I²S-Format. Zum Beispiel
prüft `@102,250,2000,1` die alternative Wordstrobe-Ausrichtung bei
24 Bit. Die Taktteiler bleiben gleich. `TEST selected format=` bestätigt
das Format nach der stummen Langprüfung. Ohne viertes Feld verwendet
die Prüfreihe Format 0. Bei einem fehlgeschlagenen Test setzt sie das
Standardprofil zurück. `v` meldet den aktuellen Gain, den Zeitstempelfehler
am AV-Port und den FIFO-Abgleich nach einem Pegel- oder Präzisionswechsel.

| Format | AV4-Formatfeld | Wortbreite | Wordstrobe | Kanalphase |
|---|---|---:|---|---|
| 0 | `0x22` | 24 | verzögert | 6921 |
| 1 | `0x02` | 24 | Standard | 6921 |
| 2 | `0x32` | 24 | verzögert | invertiert |
| 3 | `0x12` | 24 | Standard | invertiert |
| 4 | `0x20` | 16 | verzögert | 6921 |
| 5 | `0x00` | 16 | Standard | 6921 |
| 6 | `0x30` | 16 | verzögert | invertiert |
| 7 | `0x10` | 16 | Standard | invertiert |

Ab Build 12:35 wählt ein fünftes Feld außerdem die Verzögerung des
Wordstrobe-Signals. `@102,250,2000,0,1` hält Profil und Format fest
und prüft Verzögerungsstufe 1. Die Stufen 0, 1, 2, 3, 4, 5 und 6
schreiben `0xfc`, `0xfa`, `0xfe`, `0xf8`, `0xf7`, `0xff` und `0x00`
in das Registerfeld. Die 6921-Einstellung `0xfc` bleibt die Vorgabe.
Der Mikrofonvergleich wertet nach der stummen Langprüfung die
Grundschwingung und Oberwellen bei zwei Eingangspegeln aus.

Build 13:05 ergänzt die Verzögerungsstufen 7, 8 und 9 mit `0x04`,
`0x08` und `0x10`, bei unveränderten Taktteilern. Die Formate 8 und 9
entsprechen 0 und 1 mit dem zusätzlichen HAL-Bit `TrailEdgeSmpl`.
Die Profile 140 und 141 verwenden den 180-Byte-FIFO des Originals
mit derselben Zeitsteuerung und den Portmodi von 102 beziehungsweise
120. Sie bieten pro Durchlauf höchstens zwei vollständige Pakete an.

Profil 142 verwendet die unter TerraTec 6921 bei laufendem Player
gemessene AV4-Takt-Route `0x1140` mit dem stabilen offenen DCO-Pfad.
Bei Profil 143 kommen die gemessenen CSP-Filterwerte hinzu. Sie werden
nach PLL-Lock mit gehaltenem Akkumulator gesetzt. Profil 142 stellt
am Projektgerät den hörbaren Pegelabstand wieder her und wird in der
Langprüfung zuerst geprüft.

`Q` spielt nach bestandener Langprüfung einen leisen 441-Hz-Ton
für eine Sekunde. Nach der DAC-Freigabe liefert der Treiber zunächst
500 ms Stille. Beim Abbruch meldet UART den Grund, den unmittelbar
gelesenen Portzustand und den größten Abstand zwischen zwei Prüfungen.
`x` oder ein Tastendruck am Radio beendet den laufenden Test.

Vom Projektverzeichnis aus prüft der folgende Befehl das Hauptmenü mit
LAN-Adresse, startet die Testreihe und protokolliert J1. Die Option
`--sweep` wählt die erweiterte Reihe. Für den Hörversuch mit Groove
Salad bei −40 dB verlangt `--play` eine bestandene Langprüfung.
`--seconds` legt fest, wie lange das Werkzeug die Wiedergabe misst.
`--station` wählt einen anderen Sender aus dem Radiomenü. Bei einer
vorhandenen HTTP-Quelle im Testnetz setzt `--url` über J1 eine
temporäre Adresse in der Firmware. Die Auswahl im Menü bleibt sichtbar.
`--timing 102:250:2000:1` wählt und bestätigt das vierte Feld über J1.
`--timing 102:250:2000:0:1` bestätigt zusätzlich die Verzögerungsstufe.

```sh
python3 -B tools/noxon_uart_test.py --qualify --play --seconds 60 --log /tmp/noxon-test.log
```

### Laufende WLAN-Wiedergabe über J1 prüfen

Nach Beginn der PCM-Ausgabe im Projektstamm ausführen. Dafür muss
der serielle Anschluss frei sein.

```sh
python3 tools/noxon_wlan_monitor.py --channel 1 --seconds 120
python3 tools/test_noxon_wlan_monitor.py
```

Der Monitor fragt mit `V`, `J` und `v` den Netzwerkpfad, den Kanal und
den Audiostatus ab. Er ändert weder Sender noch Lautstärke oder
Netzwerkmodus. Er erwartet fortlaufendes PCM mit 44,1 kHz, zunehmende
MP3-Daten über das Messintervall, `lan=0 wifi=4` und fehlerfreie
AV-Zähler seit dem Start der Wiedergabe. Die Ausgabe enthält nur
Messwerte. Wenn sich die erste PHY-Meldung mit der Statuszeile
überschneidet, wiederholt der Monitor die Abfrage einmal.

### Manuelle WLAN-Zugangspunktwahl über J1 prüfen

Stoppe die Wiedergabe mit `x`. `V` meldet bei aktivem WLAN und gestopptem
Player `player=0 test=0 lan=0 wifi=4`. Öffne **Zugangspunkte** mit `e`,
Enter, `s`, `s`, Enter. `?` liest die acht LCD-Zeilen. Erst ein weiteres
Enter bestätigt **Suche starten**. Mit `w` und `s` bewegst du die Auswahl,
mit Enter bestätigst du sie und mit `a` gehst du zurück. Nach dem Wechsel
bestätigen die markierte BSSID und die IPv4-Zuweisung den tatsächlich
verbundenen Zugangspunkt. `J` meldet den Funkkanal.

Der Testbuild `openNoxon-test-manual-ap` fand zwei Zugangspunkte und
kehrte nach fehlgeschlagenen Wechseln zur zuvor genutzten BSSID zurück.
Die Anmeldung am zweiten Zugangspunkt brach vor der IP-Zuweisung ab.
Der lokale MP3-Dauerlauf mit 128 kbit/s auf dem ursprünglichen
Zugangspunkt hatte in rund 193 Sekunden vier PCM-Lücken. [Geräteabnahme](../../../docs/wlan-zugangspunkte-test.md)

### Zifferneingabe über J1

Im Texteditor verarbeitet der Gerätebuild ab 07:45 die UART-Bytes
`0` bis `9` wie Ziffern der [Fernbedienung](../README.md#wlan-eingabe-mit-der-fernbedienung).
Ab 08:35 liegt `abc` fest auf `2`, die Satzzeichen auf `1`.
`+` wechselt die Großschreibung, `d` geht nach rechts,
Backspace löscht, `p` übernimmt das Feld und `x` verwirft es.
`?` liefert die maskierte Anzeige. Die Rohprotokolle der IR- und
Fronttasten sind im Editor abgeschaltet. Für den Test nur einen
Beispieltext verwenden und mit `h` den Entwurf verwerfen.

`test-keys` prüft am gelinkten ARM926-Image die NEC-Frames, das
Verhalten bei Gedrückthalten, rasche neue Tastendrücke sowie die
getrennte Anzeige auf LCD und UART.

Der Handsender am Projektgerät sendete pro kurzem Druck zwei bis drei
vollständige NEC-Rahmen im Abstand von etwa 0,1 Sekunden. Seit 08:25
zählt eine gleichartige Wiederholung im Editor erst nach mindestens
135 ms seit dem letzten Rahmen als neuer Druck. Eine andere Taste
wirkt sofort. Das Ein-Sekunden-Fenster für die Buchstabenwahl beginnt
bei einem neuen Druck erneut.

Der Empfänger misst den Abstand zweier fallender Flanken für jedes
Datenbit. Er prüft zusätzlich die Markierungen, die Adresse und das
Komplement des Kommandos. Beim Lesen und Prüfen eines WLAN-Pakets
wird der IR-Eingang in Abschnitten von 64 Bytes abgefragt. Für
Vergleichsmessungen im Tastentest nur die J1-Ausgaben mitlesen und
`?` und `V` erst nach der Tastenserie senden. `V` zählt neben dem
Drücken auch Loslassen und Langdruck.

### UART und Bootloader 6856

Ab 10:30 erkennt der Gerätebuild an J1 bei 115200 Baud die exakte
Zeichenfolge `!BOOT6856` ohne Zeilenende innerhalb von drei Sekunden.
Der Befehl wird nur ohne aktiven Wiedergabeauftrag angenommen. Bei
laufendem Stream zuerst mit `x` stoppen und den Zustand mit `?` prüfen.
Der [Neustart](reboot.c) hinterlegt die einmalige Anforderung im ITCM
und startet den Watchdog. Es findet kein Flash-Schreibvorgang statt.
Für die eigentliche Installation ist weiterhin der Bestätigungsdialog
des Bootloaders erforderlich.

Der Test `test-reboot` modelliert das in Unicorn fehlende ARM926-Register
für die ITCM-Zuordnung und prüft Adresse, Größe, Reihenfolge der fünf
Wörter und die Timerregister. Der kurze Reset am Gerät bleibt als
Rückweg verfügbar, falls die Firmware vor der UART-Schleife hängen bleibt.
