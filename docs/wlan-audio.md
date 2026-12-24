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

## Dauertest mit niedrigen Bitraten auf portable.9

Ein NOXON 90elf V1.4 spielte über echtes WPA2-WLAN je einen lokalen AAC-LC- und Ogg-Opus-Teststream in 48-kHz-Stereo ab. Beide Fassungen enthielten dasselbe vorhandene Sprach- und Testtonmaterial. Das LAN-Kabel blieb gesteckt und die Firmware verwendete für beide Streams ausschließlich WLAN. Der Server lieferte die Daten per HTTP.

| Variante | Messdauer | PCM-Aussetzer | DMA-Neustarts |
| --- | ---: | ---: | ---: |
| Ogg Opus 24 kbit/s | 5 Minuten | 0 | 26 |
| AAC-LC 48 kbit/s | 5 Minuten | 0 | 0 |

Opus hatte an allen Messpunkten mindestens 138 KiB komprimierte Daten in Reserve. Die DMA-Zähler für Unterläufe und Zeitversatz erfassten dieselben 26 Neustarts. Diese Messung weist auf ein Problem der Ausgabezeit hin. Ob jeder Neustart hörbar war, wurde nicht gemessen. Niedrigere Opus-Bitraten können den Decoder je nach Modus und Paketdauer weiterhin stark beanspruchen.

AAC nahm im Schnitt 43,9 kbit/s an, bei einer Quelldatenrate von 47,8 kbit/s. Der komprimierte Vorrat fiel von rund 117 KiB auf null und blieb auch beim letzten Messpunkt leer. Die PCM-Ausgabe lief im Messfenster ohne gezählte Fehler.

AAC 48 hatte in diesem Vergleich wenig Empfangsreserve. Bei Opus 24 traten die DMA-Neustarts trotz gefülltem Puffer auf.

## HTTPS-Live-Streams auf portable.10

Die beiden offiziellen Deutschlandfunk-Streams liefen am NOXON 90elf V1.4 jeweils fünf Minuten über WPA2-WLAN. Das LAN-Kabel blieb gesteckt. UART und die Debug-Ansicht bestätigten WLAN als Datenpfad und HTTPS als Transport. Beide Streams lieferten 48 kHz am Eingang und 44,1 kHz am Audioausgang.

| Deutschlandfunk-Livestream | Erhaltene Debug-Abfragen | PCM-Aussetzer | DMA-Unterläufe |
| --- | ---: | ---: | ---: |
| AAC 48 kbit/s | 61 von 61 | 0 | 0 |
| Ogg Opus 24 kbit/s | 58 von 61 | 0 | 0 |

Bei AAC nahm das Radio im Mittel 47,18 kbit/s an. Der komprimierte Puffer lag bei rund 126–131 kB. Vor dem erfolgreichen Lauf zeigte die Weboberfläche kurz einen Streamfehler. Die Ursache dafür ist offen. [AAC-Messprotokoll](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8029386177)

Bei Opus lag der Puffer bei rund 126–133 kB. Die Audioverarbeitung beanspruchte 71–78 % der gemessenen Zeit. Die abschließende UART-Abfrage lief in ein Timeout. Die obigen Opus-Zähler stammen aus den erhaltenen Debug-Abfragen. [Opus-Messprotokoll](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8029626914)

Bei einem gesonderten Tastentest auf portable.10 erkannte die Firmware unter laufendem Opus-Stream die IR-Pulsfolgen von **Setup** und **i** zeitweise nicht als gültige Befehle. Bei gestoppter Wiedergabe funktionierten beide Tasten im selben WLAN. [IR-Test auf portable.10](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8029805874)

**Für WLAN zuerst AAC 48 manuell ausprobieren.** Opus 24 steht als manuelle Alternative zur Verfügung. Für die DLF-Varianten mit höherer Bitrate empfiehlt sich LAN.

## IR-Abfragepausen im Diagnosebuild

Die zusätzliche Abfrage des IR-Eingangs im SILK- und Hybrid-Decoder verkürzte die längste Opus-Pause im selben laufenden Opus-24-Stream von 3,45 auf 0,61 ms. Die Debug-Ansicht meldete in beiden Messfenstern null PCM-Aussetzer und null DMA-Unterläufe. Die Änderung ist im Quellcode über `--silk-service` verfügbar. [A/B-Vergleich am Radio](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8033358407) · [Build-Anleitung](../firmware/open/codec/README.md#zusätzliche-abfragen-in-silk-und-hybrid-messen)

Im anschließenden 45-Sekunden-Nachtest mit aktiver Korrektur öffnete **Setup** das Menü und **i** zeigte die Uhr. UART empfing beide NEC-Codes. Die Audiozähler standen auf null. Die WLAN-Pausen verteilten sich während der Wiedergabe wie folgt.

| WLAN-Pfad | Längste IR-Abfragepause | Pausen über 0,5 ms |
| --- | ---: | ---: |
| Empfang | 0,19 ms | 0 |
| Frame-Verarbeitung | 0,92 ms | 1.725 |
| Senden | 0,77 ms | 3 |
| Übrige WLAN-Steuerlogik | 0,21 ms | 0 |

Die Frame-Verarbeitung umfasst die WPA2-Verarbeitung empfangener Frames und die Vorbereitung ausgehender Frames. In welchem Schritt darin die Pausen entstehen, bleibt offen. Beim Start erreichte TLS rund 344 ms. Während der Wiedergabe lag TLS in diesem Nachtest unter 0,5 ms. Ein einzelner erfolgreicher Tastentest zeigt die Reaktion in diesem Messfenster. Issue #1 bleibt offen und die Untersuchung pausiert auf diesem Stand. [Nachtest mit getrennten WLAN-Phasen](https://github.com/g3orgs/openNoxon/issues/1#issuecomment-8035404592)
