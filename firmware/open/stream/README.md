# HTTP-Antworten für Internetradio

Der Parser ist unabhängiger C-Code für HTTP/1.0, HTTP/1.1 und `ICY 200`.
Er akzeptiert für Audio den Medientyp `audio/mpeg`. Bei HTTP 301, 302,
303, 307 und 308 liefert er Status und `Location` an den Aufrufer.
Sunshine Live benötigt diese Weiterleitung.

`radio_http_feed` übernimmt Fragmente zwischen beliebigen Bytegrenzen.
Nach dem leeren Headerende bleiben alle folgenden Bytes im Eingabepuffer.
Bei `RADIO_HTTP_AUDIO` beginnt der zur Dekodierung bestimmte Teil bei
`input + used`. Ein vorhandenes `Content-Length` liefert die Länge für
den Aufrufer. Bei einem Redirect prüft der Aufrufer die Zieladresse,
begrenzt die Zahl der Weiterleitungen und öffnet die nächste Verbindung.
Der Antwortparser baut selbst keine Verbindung auf.

Der erste Netzwerkstand soll Anfragen ohne ICY-Metadaten stellen. Der
Parser behandelt Chunked-Übertragung, komprimierte Antworten und MP3
mit eingebetteten ICY-Metadaten als eigenes Fehlerergebnis. Verarbeitung
solcher Daten, TCP und die MP3-Dekodierung liegen außerhalb dieses
Moduls.

## Prüfen

```sh
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror \
  firmware/open/stream/radio_http.c firmware/open/stream/test_radio_http.c \
  -o /tmp/opennoxon-http-test
/tmp/opennoxon-http-test

clang-21 --target=arm-none-eabi -mcpu=arm926ej-s -std=c11 -Os \
  -ffreestanding -fno-builtin -c firmware/open/stream/radio_http.c \
  -o /tmp/opennoxon-http-arm.o
llvm-nm-21 --undefined-only /tmp/opennoxon-http-arm.o
```

Die ARM-Version benötigt keine externen Symbole. Die Tests laufen mit
HTTP-Text und MP3-Anfangsbytes im Arbeitsspeicher.

Mit LLVM 21 und Unicorn kann derselbe Parser als ARM926-Code ausgeführt
werden. Der Test prüft Audio über mehrere Eingabefragmente, einen
Redirect und die Ablehnung von Chunked-Übertragung.

```sh
python3 firmware/open/stream/test_arm_http.py
```
