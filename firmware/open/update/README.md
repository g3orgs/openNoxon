# Update und Rückkehr zur TerraTec-Firmware

## Ablauf für Besitzer eines NOXON 90elf

Dieser Ablauf setzt einen NOXON 90elf mit Hardware 13063.2 und
Bootloader 2.6856 voraus. Für die Rückkehr wird die ausgepackte
`TerraTec_NOXON_90elf_Firmware_6921.bcd` benötigt. Die Einstellungen
des Radios können verloren gehen. Das Originalpaket und die
vorhandenen Prüfsummen gehören zum Rückweg.

1. Das Radio mit einem LAN-Kabel am Router anschließen. Am laufenden
   Originalgerät erreicht man den Bootloader über die Update-Funktion
   im Webinterface. Zur eigenständigen openNoxon-Anwendung soll dieselbe
   Funktion im Menü „Einstellungen → Firmware“ führen.
2. Auch bei einer nicht startenden Anwendung ist die Recovery möglich.
   Beim ausgeschalteten Radio Reset halten, einschalten und Reset nach
   etwa einer Sekunde loslassen. Die vom Router vergebene IP ermitteln.
   Der Bootloader verwendet Ethernet und DHCP. Der
   belegte Recovery-Einstieg
   zeigt den beobachteten Ablauf.
3. Im Browser `http://<IP>/1000/bl_firmware_update.asp` aufrufen.
   Für ein Update ist hier die freigegebene openNoxon-BCD vorgesehen.
   Für den Rückweg das entpackte Originalpaket auswählen.
   Die Versions- und Dateianzeige vor der Bestätigung kontrollieren.
   Auf 100 Prozent und den automatischen Neustart warten.
   Für diese Zeit die Stromversorgung beibehalten.
4. Nach dem Neustart die erwartete Version prüfen. Beim Rückweg zeigt
   das Original-Webinterface 3.8.36.6921. Falls der Assistent erscheint,
   Sprache und Netz neu einrichten. Der Wechsel vom Bootloader zur
   6921 wurde auf dem Projektgerät
   vollständig getestet.

Nach einer Unterbrechung kann die Anwendung unvollständig sein. Der
Recovery-Einstieg erlaubt einen erneuten Upload, solange der Bootloader
und Ethernet funktionieren. Der Simulator bildet einen einzelnen
Anwendungsbereich und den erneuten Upload ab. Der direkte Übergang
aus der eigenständigen Anwendung in die Bootloader-Recovery muss noch
am Gerät nachgewiesen werden.

## Prüfen ohne Zugriff auf das Radio

Aus dem Projektstamm mit Python ausführen.

```sh
python3 firmware/open/update/recovery.py firmware/original/TerraTec_NOXON_90elf_Firmware_6921.zip
python3 firmware/open/update/recovery.py --test-t08 firmware/uart-smoke/build/noxon/openNoxon-6921-T08.bcd
PYTHONPATH=firmware/open python3 -m unittest -v update.test_recovery
```

Die Prüfung liest eine BCD oder die einzelne BCD in einem ZIP. Ausgegeben
werden Format, Gerätefamilie, Build, Zeitstempel, SHA-256 und Zielsektoren.
Ein freigegebenes Projektpaket kann von einem vertrauenswürdigen Build-Manifest
über seinen SHA-256-Wert zugelassen werden. CRC32 erkennt beschädigte
Datenteile. Die SHA-256-Liste bestimmt, welche Artefakte dieser Prüfer
kennt. Der abgeleitete Bereich ist auf S20–S72 für die Anwendung, S2
für die Werkskonfiguration und S100–S110 für die Ressourcen festgelegt.
In der BCD kodiert der CnE-Abschnitt den Wert 0. Die Zuordnung zu S2
stammt aus dem Flash-Abgleich.
Der serielle Modus Download Image Only
lässt CnE aus. Die Simulation modelliert für die Browser-Recovery einen
Vorgang einschließlich Konfiguration, um möglichen Einstellungsverlust
abzubilden.

Das Modell nutzt 8 MiB im Arbeitsspeicher. Es prüft Löschgrenzen,
Programmierung auf gelöschten Bytes, Rücklesen und die Integrität der
separaten Bootsektoren. Es unterbricht einen Restore nach jedem
modellierten Schritt und prüft, dass der Upload erneut ausgeführt werden
kann. Die NOR-Vorspänne und die Abfolge Verify/Commit dienen nur der
Simulation. Sie bilden keine zugesicherten internen Schritte des
Hersteller-Bootloaders ab. Für ein eigenständiges neues
Anwendungsimage bleiben Akzeptanz und Gerätestart zu prüfen.

## BCD-Aufbau im Speicher

`build_bcd` in [package.py](package.py) übernimmt den geprüften
6921-Header, CnE und Ressourcen aus dem Originalpaket. Es ersetzt die
Anwendung, setzt Build und Zeitstempel, berechnet Dateioffsets und
CRC32-Prüfsummen und füllt das Ende mit FF-Bytes auf ein Vielfaches
von 1.024 Bytes. Die Anwendung braucht eine positive, durch vier
teilbare Länge und muss in S20–S72 passen. Der Aufbau liefert Bytes
im Speicher und prüft sie mit demselben BCD-Leser.

```sh
PYTHONPATH=firmware/open python3 -m unittest -v update.test_package
```

Der Rundlauf reproduziert die Original-BCD bytegenau. Weitere
Tests verwenden Nullbytes als synthetische Anwendungsdaten und
prüfen den ersten und letzten zulässigen Anwendungssektor.
Die Layoutprüfung bewertet Container, Partitionen und Prüfsummen.
Das reale Bootloader-Verhalten, der Einstieg in die Anwendung und
ihr Zugriff auf die Hardware erfordern getrennte Nachweise.
