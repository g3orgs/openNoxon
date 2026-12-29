# Deutschlandfunk über WLAN

Auf dem NOXON 90elf V1.4 wurden Deutschlandfunk AAC mit 192 kbit/s und Ogg Opus mit 64 kbit/s in beiden Netzwerkmodi geprüft. Beide Streams liefern 48 kHz. Die Firmware rechnet auf die 44,1 kHz des Audioausgangs um. Die Aussetzer über WLAN und die verzögerte Fernbedienung bei Opus sind in [Issue #1](https://github.com/g3orgs/openNoxon/issues/1) erfasst.

## Messung am Radio mit portable.8

In einem WLAN-Lauf mit vergrößertem Empfangspuffer enthielt der Puffer beim ersten protokollierten Opus-Aussetzer noch rund 75 kB komprimierte Daten. Bei AAC waren es rund 65 kB. In beiden Momentaufnahmen meldete die Audioausgabe keinen DMA-Unterlauf. Der Aussetzerzähler für fehlende dekodierte Samples stieg trotzdem. Die Firmware kann bei leerem PCM-Puffer Stille ausgeben und dadurch den DMA weiter versorgen.

Die Opus-Dekodierung brauchte im Mittel rund 54 ms und in der Spitze 60 ms für ein Paket mit 60 ms Audio. Bei AAC waren es im Mittel rund 18 ms für einen Block mit gut 21 ms Audio. WLAN, TCP, TLS und Bedienung teilen sich die verbleibende Prozessorzeit. Ein größerer Empfangspuffer allein konnte die Aussetzer deshalb nicht verhindern. Im selben Opus-Lauf meldete der IR-Empfänger auch einzelne Folgen von Flanken, die er keinem Befehl zuordnen konnte.

## Änderung im Quellcode

Bei 48-kHz-Wiedergabe über WLAN zieht die Hauptschleife einen Audioblock vor, wenn wenig dekodiertes PCM und mindestens 32 KiB komprimierte Daten bereitliegen. Das Netzwerk kommt zwischen den beiden Audioaufrufen an die Reihe. Die Firmware verarbeitet bereits erkannte Tastenereignisse zwischen den Aufrufen für WLAN, TCP und Audio. Dadurch kann das Display früher reagieren. Die Erfassung und Dekodierung der IR-Flanken selbst bleibt gleich.

Bei MP3 mit 128 kbit/s sank der dekodierte PCM-Puffer im Gerätetest trotz bis zu 147.450 Byte komprimierter Reserve. Die Dekodierung konnte zeitweise weniger PCM-Frames bereitstellen, als die Ausgabe verbrauchte. Bei weniger als 32.768 PCM-Frames und mindestens 64 KiB komprimiertem Vorrat holt die Firmware deshalb in Abständen von mindestens 100 ms höchstens zwei WLAN-Rahmen aus dem Empfangspuffer des Funkchips. WLAN-Senden und TCP werden weiterhin in jeder Schleifenrunde bedient. Sinkt der komprimierte Vorrat unter die Grenze oder erholt sich die PCM-Reserve, kehrt der Empfang zum normalen Takt zurück.

Der stabile MP3-Referenzlauf auf portable.5 dauerte nach einem Kaltstart ohne LAN-Kabel 60 Sekunden. Über HTTPS traten in dem Messfenster keine gemeldeten Lücken, Unterläufe oder Streamfehler auf. [Release portable.5](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.1-portable.5) · [MP3-Regression](https://github.com/g3orgs/openNoxon/issues/4)

## Offline-Test

Der Test erzeugt mit FFmpeg lokale Stereo-Testsignale für MP3, AAC und Ogg Opus und speist sie wie Netzwerkdaten in den Puffer der Firmware. Er verwendet die produktive Audiokette mit dem jeweiligen Decoder, dem Resampler und der PCM-Warteschlange. Zeit und DMA-Verbrauch werden simuliert. Der Test benötigt weder ein Radio noch eine Netzwerkverbindung.

Für den Test brauchst du FFmpeg mit libmp3lame und libopus sowie die für den Host gebauten Bibliotheken [FAAD2 und Opus](../firmware/open/codec/README.md).

```sh
make -C firmware/open test-wifi-stream \
  FAAD_HOST_DIR=/pfad/zum/faad-host-build OPUS_HOST_DIR=/pfad/zum/opus-host-build
```

| Szenario | Ergebnis |
| --- | --- |
| Gleichmäßige Datenzufuhr oder gebündelte Anlieferung im Sekundentakt | 37 Sekunden ohne gezählte Aussetzer bei MP3 128, AAC 48 und 192 sowie Opus 24 und 64 kbit/s. Die ersten 400.000 ausgegebenen PCM-Frames stimmen zwischen den beiden Anlieferungsarten überein. |
| 22 Sekunden ohne neue Streamdaten | Je ein Aussetzer bei leerem Empfangspuffer für MP3 128, AAC 192 und Opus 64 kbit/s. Die Wiedergabe setzt selbstständig wieder ein. |
| 3 Sekunden ohne Dekodierung bei weiterlaufendem Empfang | Je ein Aussetzer trotz mehr als 128 KiB im Empfangspuffer für dieselben Formate. Die Wiedergabe setzt selbstständig wieder ein. |

Ein Test der Hauptschleife prüft, dass die Firmware bei knapper PCM-Reserve zuerst dekodiert, sofern mindestens 64 KiB komprimierte Daten für MP3 mit 44,1 kHz bereitliegen. Bei den 48-kHz-Testsignalen von AAC und Opus liegt diese Grenze bei 32 KiB. Unterhalb der jeweiligen Grenze hat der WLAN-Empfang Vorrang. Die Firmware verarbeitet die simulierten, bereits erkannten Tasten **Setup** und **i** jeweils am Ende eines Netzwerkaufrufs vor dem nächsten Arbeitsschritt. Das Modell gibt 10 und 15 ms für die Netzwerkaufrufe vor.

Für die UART-Abnahme erfasst der Test während eines mindestens zweiminütigen MP3-Laufs zusammengehörende Abfragen mit `V` und `v`. Aus den Protokollen berechnet `tools/analyze_wlan_mp3.py` die Audio- und Dekodierraten, Pufferstände, die aus den DMA-Zählern abgeleitete Stille und die Anteile der Firmware-Laufzeit. Für einen isolierten 128-kbit/s-Lauf prüft `--require-seconds 120 --expect-kbps 128` zusätzlich Bitrate, fortlaufende Wiedergabe im WLAN sowie PCM- und DMA-Zähler.

Ein weiterer Test prüft die Empfangstaktung bei PCM-Knappheit für MP3, AAC und Opus. Er prüft die Rückkehr zum normalen Empfang an beiden Puffergrenzen und den 100-ms-Takt über den Überlauf der Gerätezeit hinweg.

WLAN-Chip, Funkbedingungen, TCP/TLS und elektrische IR-Signale am GPIO sind in diesem Audiotest nicht abgebildet. Die Ergebnisse können daher die Wiedergabe im heimischen WLAN nicht am Radio bestätigen. Für die beiden Deutschlandfunk-Varianten bleibt LAN der am Gerät geprüfte Wiedergabeweg.

## LAN-Kurztest der MP3-Korrektur

Auf dem Projektgerät liefen lokal erzeugte Testsignale über HTTP mit MP3 128 kbit/s, AAC 48 kbit/s und Ogg Opus 24 kbit/s. In den jeweils zwölf Sekunden langen UART-Messfenstern wurden PCM-Frames ausgegeben. Die Zähler für Lücken und DMA-Unterläufe blieben bei allen drei Formaten bei null.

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

## MP3 mit 128 kbit/s im LAN- und WLAN-Vergleich

Für den Vergleich spielte das Radio dieselbe lokale MP3-Datei mit unveränderter HTTP-Sendetaktung. Auf v0.1.2 lief MP3 im LAN 193 Sekunden ohne PCM-Lücke. Am bisherigen WLAN-Zugangspunkt stockte bei einem Versuch der TCP-Empfang bereits vor der ersten Audioausgabe. Ein separater, vorübergehender Testzugangspunkt auf demselben 2,4-GHz-Kanal lief mit derselben Firmware rund 193 Sekunden ohne PCM-Lücke.

Der spätere Testbuild mit manueller Zugangspunktwahl meldete am bisherigen Zugangspunkt in 193 Sekunden vier PCM-Lücken. Der komprimierte Vorpuffer war am Ende leer. Welcher Abschnitt des WLAN-Pfads die fehlenden Daten verursacht, bleibt offen. [Messwerte und Testablauf](wlan-zugangspunkte-test.md#mp3-wiedergabe)
