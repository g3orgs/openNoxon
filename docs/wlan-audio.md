# Deutschlandfunk über WLAN

Auf dem NOXON 90elf V1.4 wurden Deutschlandfunk AAC mit 192 kbit/s und Ogg Opus mit 64 kbit/s in beiden Netzwerkmodi geprüft. Beide Streams liefern 48 kHz. Die Firmware rechnet auf die 44,1 kHz des Audioausgangs um. Die Aussetzer über WLAN und die verzögerte Fernbedienung bei Opus sind in [Issue #1](https://github.com/g3orgs/openNoxon/issues/1) erfasst.

## Messung am Radio mit portable.8

In einem WLAN-Lauf mit vergrößertem Empfangspuffer enthielt der Puffer beim ersten protokollierten Opus-Aussetzer noch rund 75 kB komprimierte Daten. Bei AAC waren es rund 65 kB. In beiden Momentaufnahmen meldete die Audioausgabe keinen DMA-Unterlauf. Der Aussetzerzähler für fehlende dekodierte Samples stieg trotzdem. Die Firmware kann bei leerem PCM-Puffer Stille ausgeben und dadurch den DMA weiter versorgen.

Die Opus-Dekodierung brauchte im Mittel rund 54 ms und in der Spitze 60 ms für ein Paket mit 60 ms Audio. Bei AAC waren es im Mittel rund 18 ms für einen Block mit gut 21 ms Audio. WLAN, TCP, TLS und Bedienung teilen sich die verbleibende Prozessorzeit. Ein größerer Empfangspuffer allein konnte die Aussetzer deshalb nicht verhindern. Im selben Opus-Lauf meldete der IR-Empfänger auch einzelne Folgen von Flanken, die er keinem Befehl zuordnen konnte.

## Änderung im Quellcode

Bei 48-kHz-Wiedergabe über WLAN zieht die Hauptschleife einen Audioblock vor, wenn wenig dekodiertes PCM und mindestens 32 KiB komprimierte Daten bereitliegen. Das Netzwerk kommt zwischen den beiden Audioaufrufen an die Reihe. Die Firmware verarbeitet bereits erkannte Tastenereignisse zwischen den Aufrufen für WLAN, TCP und Audio. Dadurch kann das Display früher reagieren. Die Erfassung und Dekodierung der IR-Flanken selbst bleibt gleich.

## Offline-Test

Der Test erzeugt lokal zwei Stereo-Streams mit FFmpeg und speist sie wie Netzwerkdaten in den Puffer der Firmware. Er verwendet die produktiven AAC- und Opus-Decoder, den Resampler und die PCM-Warteschlange. Die Zeit und der DMA-Verbrauch werden simuliert. Der Test benötigt weder ein Radio noch eine Netzwerkverbindung.

Für den Test brauchst du FFmpeg mit libopus und die für den Host gebauten Bibliotheken [FAAD2 und Opus](../firmware/open/codec/README.md).

```sh
make -C firmware/open test-wifi-stream \
  FAAD_HOST_DIR=/pfad/zum/faad-host-build OPUS_HOST_DIR=/pfad/zum/opus-host-build
```

| Szenario | AAC und Opus |
| --- | --- |
| Gleichmäßige Datenzufuhr oder gebündelte Anlieferung im Sekundentakt | In beiden Fällen 37 Sekunden Testlauf ohne gezählte Aussetzer. Die ersten 400.000 ausgegebenen PCM-Frames stimmen überein. |
| 22 Sekunden ohne neue Streamdaten | Je ein Aussetzer bei leerem Empfangspuffer. Die Wiedergabe setzt selbstständig wieder ein. |
| 3 Sekunden ohne Dekodierung bei weiterlaufendem Empfang | Je ein Aussetzer trotz mehr als 128 KiB im Empfangspuffer. Die Wiedergabe setzt selbstständig wieder ein. |

Ein zusätzlicher Test der Hauptschleife prüft für beide Formate, dass die Firmware bei knapper PCM-Reserve und 32 bis 48 KiB Eingangsdaten zuerst PCM nachfüllt. Unter 32 KiB hat WLAN-Empfang Vorrang. Die Firmware verarbeitet die simulierten, bereits erkannten Tasten **Setup** und **i** jeweils am Ende eines Netzwerkaufrufs vor dem nächsten Arbeitsschritt. Die 10 und 15 ms für die Netzwerkaufrufe gibt das Modell vor.

WLAN-Chip, Funkbedingungen, TCP/TLS und elektrische IR-Signale am GPIO sind in diesem Audiotest nicht abgebildet. Die Ergebnisse können daher die Wiedergabe im heimischen WLAN nicht am Radio bestätigen. Für die beiden Deutschlandfunk-Varianten bleibt LAN der am Gerät geprüfte Wiedergabeweg.
