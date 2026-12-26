# Audiodekoder

## AAC-LC und HE-AAC v1

Der optionale AAC-Build dekodiert ADTS-Streams aus `audio/aac`- und
`audio/aacp`-Antworten, auch nach Auflösen einer M3U-Liste. Für die Ausgabe
am NOXON verwendet die Audiokette 44,1 kHz. Überschreitet die SBR-Decodierung
das Zeitbudget, gibt der Decoder den AAC-Kern mit 22,05 kHz aus und die
Audiokette interpoliert ihn auf 44,1 kHz. Per UART schaltet `u` bei
gestoppter Wiedergabe zwischen automatischer Auswahl und AAC-Kern um.

Verwende das [FAAD2-Quellarchiv 2.11.4](https://codeload.github.com/knik0/faad2/tar.gz/refs/tags/2.11.4).
Das Buildskript prüft dessen SHA-256 und erzeugt die Festkommabibliothek.

```sh
python3 firmware/open/codec/build_faad.py --board-service \
  --archive "${FAAD_ARCHIVE:?}" --output "${FAAD_DIR:?}"
```

Gib `FAAD_DIR` beim Standalone-Build an. Für den nativen Pipeline-Test
erstelle mit `--host` anstelle von `--board-service` eine Bibliothek im
eigenen Verzeichnis und übergib es als `FAAD_HOST_DIR` an
`make -C firmware/open test-codec`. [Lizenzhinweis](../../../licenses/FAAD2.txt)

## Ogg Opus

Der Standalone-Build bindet den Festkomma-Decoder über `OPUS_DIR` ein.
Er liest Ogg-Opus-Streams in Mono und Stereo. Für ARM926 aktiviert
`--board-service` die Abfragen für die Audioausgabe und den IR-Empfänger
während der Dekodierung. Der portable Build nutzt zusätzlich
`--silk-service` für SILK- und Hybrid-Pakete. Das Buildskript prüft den
SHA-256-Wert des Quellarchivs. [Opus-Quellarchiv 1.5.2](https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz)

```sh
python3 firmware/open/codec/build_opus.py --board-service --silk-service \
  --archive "${OPUS_ARCHIVE:?}" --output "${OPUS_DIR:?}"
```

Bei einer separaten ARM-C-Bibliothek gib deren Header-Verzeichnis mit
`--headers` an. Für den nativen Pipeline-Test baue mit `--host` in ein
eigenes Ausgabeverzeichnis und übergib es als `OPUS_HOST_DIR` an
`make -C firmware/open test-codec`. [Lizenzhinweis](../../../licenses/Opus.txt)

### Zusätzliche Abfragen in SILK und Hybrid messen

Verwende den obigen Bibliotheksbuild und baue die Firmware mit `BOARD_IR_DIAG=1`,
`BOARD_KEYS=1` und `BOARD_AUDIO=1`. Die zusätzlichen SILK-Abfragen sind
beim Start aktiv. UART `}` schaltet sie aus, UART `{` schaltet sie ein.
`IRSILK enabled=0` bzw. `IRSILK enabled=1` bestätigt den Wechsel.

Vergleiche gleich lange Abschnitte desselben Streams nach dem Anlaufen
der PCM-Ausgabe. Setze vor jedem Abschnitt mit UART `^` die Messung
zurück und lies am Ende mit `|` die `IRGAP`-Zeile aus. `opus_max` ist
die längste gemessene Pause zwischen zwei IR-Abfragen, bei der
`opus_decode()` den größten Zeitanteil hatte. Der Wert steht in
Zählertakten bei der Frequenz `hz`. `opus_over` zählt die Pausen
über rund 0,5 ms. `opus_mixed` zählt davon die Pausen, die auch eine
andere Phase enthielten. [UART-Diagnose und Messphasen](../standalone/README.md)

## MP3

Der eigene Rahmen um minimp3 liest MPEG-1 Layer III mit den Abtastraten
32, 44,1 und 48 kHz. Die geprüfte Konfiguration für SomaFM und Sunshine
Live erwartet Stereo mit 44,1 kHz. Ein Aufruf liefert höchstens 1.152
PCM-Werte pro Kanal als verschachtelte vorzeichenbehaftete 16-Bit-Werte.
Die Abtastrate, Kanalzahl und Bitrate stehen pro Rahmen zur Verfügung.

Der Aufrufer puffert die Bytes hinter dem HTTP-Kopf und entfernt pro
Aufruf die gemeldete Zahl verbrauchter Bytes. Beim Aufbau prüft der
Dekoder zwei aufeinanderfolgende MP3-Köpfe. Vor einem vollständigen
Rahmen fordert er weitere Bytes an. Eingaben über 16 KiB oder ein
PCM-Puffer unter 2.304 Werten werden abgewiesen. Ein sauberer
Verbindungswechsel initialisiert den Zustand erneut.

Für den Offline-Build liegen der unveränderte
[minimp3-Header](https://github.com/lieff/minimp3/blob/8e80fbdd10970cdb93afc9d0f7ce6631537ee787/minimp3.h)
und die [CC0-1.0-Lizenz](vendor/LICENSE) vor. Der Commit ist
`8e80fbdd10970cdb93afc9d0f7ce6631537ee787`. Die
[SHA-256-Werte](vendor/SHA256SUMS) beziehen sich auf die Originaldateien.

## Prüfen

Der Test erzeugt zwei unterschiedlich hohe Sinustöne mit FFmpeg.
Er kodiert sie als Stereo-MP3 mit 44,1 kHz und 192 kbit/s.
Die native Prüfung vergleicht PCM mit FFmpeg und dekodiert dieselben
Frames mit teilweise gefüllten Puffern und zusätzlichen Daten am Rand.
Dazu kommen 32 kHz in Mono und 48 kHz in Stereo als Vergleichsfälle.

```sh
python3 firmware/open/codec/test_mp3.py
```

Mit LLVM 21, Unicorn und einem ARM-EABI-Soft-Float-`libgcc.a` kann der
Dekoder auf einem ARM926-Modell laufen. Bei installierter ARM-GNU-Toolchain
liefert der Compiler den Pfad zur richtigen Laufzeitbibliothek.

```sh
mp3_libgcc=$(arm-none-eabi-gcc -mcpu=arm926ej-s -mfloat-abi=soft -print-libgcc-file-name)
python3 firmware/open/codec/test_mp3.py --arm-libgcc "$mp3_libgcc"
```

Die ARM926-Testfassung ist ohne SIMD gebaut. Arithmetik mit
Gleitkommazahlen und Division kommen aus der ARM-EABI-Laufzeit. Vier
Speicherroutinen stellt [der Test](arm_test/memory.c) bereit. Der
Compiler meldet 17.200 Bytes Stack im Dekodieraufruf vor weiteren
Funktionsaufrufen. Das Modell reserviert 32 KiB Stack. Bei zwölf
simulierten ARM926-Rahmen entsprach PCM bytegenau dem nativen Decoder.
Der Median lag bei 5.397.887 Befehlen pro Rahmen.
Das sind hochgerechnet rund 207 Millionen Befehle pro Sekunde für
diese Datei. Die [Taktdiagnose](../../../docs/konsole-und-bcd.md#laufende-firmware)
des Radios zeigt rund 150 MHz. Der Vergleich motiviert einen getrennten
Test des Audio-DSP oder eines Festkommadekoders. Ein Echtzeitnachweis
erfordert die PCM-Ausgabe, Puffer und Wiedergabe echter Streams am Gerät.

## Vergleich mit Festkomma

Für einen separaten Versuch kam die Ubuntu-Quelle
[`libmad 0.16.4`](https://packages.ubuntu.com/resolute/libmad0) zum
Einsatz. Der Quellarchiveintrag `libmad_0.16.4.orig.tar.xz` hat den
SHA-256-Wert
`cd4c3aa4bf894c957b9b8662eca109927b43b19adafc4ff67eb5349d29d45198`.
Der Test verwendete LLVM 21 mit `--target=arm-none-eabi`, `-O2`,
`-mcpu=arm926ej-s`, `-marm` und `-mfloat-abi=soft`. Im libmad-Header
war `FPM_ARM` aktiv. Der Build verwendete `OPT_SPEED`,
`ASO_INTERLEAVE1`, `ASO_IMDCT` sowie `imdct_l_arm.S`.

Beide Versuche verarbeiteten dieselben 7.523 Eingabebytes als zwölf
Rahmen mit je 1.152 Samples pro Kanal. FFmpeg 8.0.1-3ubuntu2 erzeugte
dafür den SHA-256-Wert
`f69dda58bdc705f4880ba1f8afc75c355bc924f06e276177d314ef0befb3f51b`.
Bei libmad wurde die
Leerreserve von acht Bytes am Ende des Puffers ergänzt. Der Messbereich
umfasste pro Aufruf MP3-Dekodierung und Umrechnung in 16-Bit-PCM.
Der größte beobachtete Abstand zu FFmpeg betrug bei beiden
Implementierungen einen PCM-Schritt.

| Dekoder | Befehle pro Rahmen, Minimum | Median | Maximum | Aus Median hochgerechnete Befehle pro Sekunde |
|---|---:|---:|---:|---:|
| minimp3, Soft-Float | 4.730.309 | 5.397.887 | 5.431.260 | 206.637.862 |
| libmad, ARM-Festkomma | 443.573 | 458.820 | 494.543 | 17.564.203 |

Der Festkommaversuch benötigte im Median rund ein Zwölftel der Befehle.
Das ist eine CPU-Emulatormessung und enthält weder den Netzzugriff
noch die Weiterleitung des PCM-Stroms an die Hardware. libmad wurde
für die Vergleichsmessung in einem temporären Verzeichnis gebaut.
Die openNoxon-Codec-Prüfung verwendet den minimp3-Referenzdekoder.

## Optionaler Festkomma-Build für ARM926

`build_libmad.py` baut libmad aus dem lokalen Quellarchiv 0.16.4.
Das Skript prüft den oben angegebenen SHA-256-Wert. Der normale Build
und die Host-Tests verwenden weiterhin die mitgelieferte minimp3-Referenz.
libmad ist GPL-2.0-or-later. Bei Weitergabe einer damit gelinkten
Firmware sind die Lizenzbedingungen des kombinierten Builds zu erfüllen.
Das Archiv bleibt eine externe Build-Abhängigkeit.

```sh
python3 firmware/open/codec/build_libmad.py \
  --archive /pfad/zu/libmad_0.16.4.orig.tar.xz --output /tmp/openNoxon-libmad-arm

python3 firmware/open/codec/test_mp3.py \
  --arm-libgcc /pfad/zu/arm-eabi/libgcc.a --arm-libmad /tmp/openNoxon-libmad-arm
```

Jede Übersetzungseinheit, die den Decoderkontext sieht, braucht
`-DNOXON_MP3_LIBMAD -I/tmp/openNoxon-libmad-arm`, damit alle dieselbe
Strukturgröße verwenden. Die Linkerargumente schließen `libmad.a` und
die ARM-EABI-`libgcc.a` ein. Mit `--gc-sections` entfallen die
unbenutzten Bibliotheksfunktionen für menschenlesbare Timer-Ausgaben.

Der Wrapper stellt Bit-Reservoir und Überlappungszustand statisch bereit
und puffert acht Bytes Vorschau für libmad ein. Der ARM926-Test hat
die fragmentierte 192-kbit/s-Stereoquelle mit 44,1 kHz sowie 32 kHz
Mono und 48 kHz Stereo vollständig dekodiert. Bei 44,1 kHz lag der Median
über zwölf Frames bei 483.472 ARM-Befehlen pro Frame. Das entspricht
18,5 Millionen Befehlen pro Sekunde für den Dekoder samt PCM-Umrechnung.
