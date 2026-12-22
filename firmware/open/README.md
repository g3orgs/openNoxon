# openNoxon entwickeln

Der C-Bedienkern im Verzeichnis `ui/` wird auf dem Radio und im
Simulator verwendet. Der ARM926-Einstieg, die Laufzeitschleife und
die Gerätetreiber liegen unter `standalone/`. Die eingebettete
Weboberfläche und der lokale HTTP-Statusdienst liegen unter `web/`.

```sh
make -C firmware/open test
make -C firmware/open serve
```

Der [Simulator](http://127.0.0.1:8765/geraet) startet ohne
Herstellerdateien. Zum Nachspielen der Recovery im Flash-Modell
kann das eigene 6921-ZIP unter `firmware/original/` abgelegt werden.

[Bedienung](../../docs/bedienung.md) · [Firmware bauen](standalone/README.md) ·
[Installation und Wiederherstellung](../../docs/update.md)
