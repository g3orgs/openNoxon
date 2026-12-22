# PCM-Ausgabe

Der Audiokern puffert 1.024 Stereo-Abtastwerte pro Kanal. Er nimmt
vorzeichenbehaftetes PCM mit 16 Bit und 32, 44,1 oder 48 kHz an.
Bei 44,1 kHz entspricht ein voller Puffer etwa 23 ms. Der Dekoder
liefert die Samples abwechselnd für links und rechts. Das Audiogerät
holt die Samples blockweise aus der Ereignisschleife ab.

Der von `nx_pcm_begin` zurückgegebene Wert gehört zum aktuellen
Wiedergabeauftrag. Ein Stop verwirft den Puffer und beendet den Auftrag.
Vor einem weiteren Start oder nach `nx_pcm_flush` benötigt der Dekoder
den neuen Wert. Dadurch gelangen verspätete Samples eines alten
Streams weder in die Warteschlange noch in die Ausgabe. Die Ausgabe
füllt fehlende Samples mit Nullen und zählt bei laufender Wiedergabe
die betroffenen Sample-Paare und Blöcke.

Die Skalierung nutzt ganzzahlige Faktoren für −60 bis −15 dB. Bei
Stummschaltung liefert sie Nullen. Der eingestellte Pegel gilt beim
Auslesen für den bis dahin aufgebauten Puffer. Für die Wiedergabe am
Radio braucht die Anwendung zusätzlich einen MP3-Dekoder und einen
Treiber für den Audioausgang.

## MP3 bis PCM

Der [Pipeline-Prototyp](pipeline.h) verbindet den MP3-Rahmendekoder
mit der PCM-Ausgabe. Er puffert fragmentierte Daten, gibt Teilblöcke
mit Platz im Ring weiter und beendet bei Stop auch frühere Aufträge.
Mono wird auf beide Ausgänge gelegt. Ein Abtastratenwechsel im
laufenden Auftrag wird als Fehler gemeldet. In zwei lokalen
Teststreams entsprechen PCM-Werte bei −20 dB bis auf Rundung der
FFmpeg-Referenz. Stummschaltung liefert für die gleiche Dauer Nullen.

```sh
make -C firmware/open test-codec
```

Diese Prüfung benötigt FFmpeg und einen nativen C-Compiler. Der
[ARM926-Decoder-Vergleich](../codec/README.md) misst zusätzlich den
Rechenaufwand. Für die spätere Geräteausgabe stehen Audio-Treiber,
Pufferabstimmung und die Wahl der Dekodiermethode aus.

## PCM separat testen

Im Verzeichnis `firmware/open/audio` ausführen.

```sh
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -fsanitize=undefined \
  pcm.c test_pcm.c -lm -o /tmp/openNoxon-pcm-test
/tmp/openNoxon-pcm-test
```

Entwicklertest auf ARM926 mit LLVM 21.

```sh
clang-21 --target=arm-none-eabi -mcpu=arm926ej-s -marm -Os \
  -ffreestanding -fno-builtin -Wall -Wextra -Wpedantic -Werror \
  -c pcm.c -o /tmp/openNoxon-pcm-arm.o
llvm-nm-21 -u /tmp/openNoxon-pcm-arm.o
```

Die letzte Zeile bleibt leer, sofern die Übersetzung keine Symbole
aus einer Laufzeitbibliothek voraussetzt.
