# WPA2-Personal im 2,4-GHz-Stationsbetrieb

`wlan_wpa2.c` arbeitet mit bereits auf FCS geprüften 802.11-Frames ohne PLCP und
FCS. Eine passende SSID, derselbe Empfangskanal und ein unterstütztes
RSN-Element sind Voraussetzung. Der Client wählt PSK und CCMP-128. Auf die
802.11-Authentifizierung „Open System“ und die Assoziation folgt der
Vier-Wege-Schlüsselaustausch. Erst nach geprüfter Nachricht 3, erzeugter
Nachricht 4 und deren Sendebestätigung durch den Treiber darf DHCP starten.

Die Gegenstelle muss CCMP für Gruppenverkehr anbieten. Ein Übergangsnetz kann
weitere Verfahren anbieten, wenn PSK und CCMP wählbar sind. Reine
SAE-/WPA3-Netze, verpflichtendes Management Frame Protection, TKIP, WEP,
802.1X und offene Netze sind ausgeschlossen. Es gibt keinen Rückfall auf eine
ungeschützte Verbindung. Die Station sendet ohne QoS. Sie empfängt einzelne
Datenframes mit oder ohne QoS, einschließlich verschlüsseltem Broadcast.
Fragmentierung, A-MSDU, Roaming und eine erneute Aushandlung des
Paar-Schlüssels im laufenden Betrieb sind nicht implementiert.
Beim GTK-Wechsel wird ein aktueller Gruppenschlüssel gehalten.

## Einbindung

Der Aufrufer muss pro Verbindungsversuch eine neue kryptografische SNonce
bereitstellen. `nx_wpa2_nonce_step` leitet aus einem geheimen 32-Byte-Startwert
die SNonce und den nächsten Startwert mit getrennten HMAC-SHA256-Labels ab.
Den Folgewert vor dem Senden dauerhaft und gegen Rücksetzen abgesichert
speichern. Bei unbekanntem Zustand einen neuen Zufallswert beschaffen.
Ein alter Startwert darf nach Neustart oder Profilimport nicht erneut zum
Einsatz kommen. Die Funktion selbst speichert nichts. Schlüssel, Startwerte
und entschlüsselte Schlüsseldaten dürfen weder in Protokolle noch in
Statusantworten gelangen.

Die Anwendung verwaltet Zeitlimits und Sendebestätigungen. Für den
Ereigniszyklus kann `nx_wpa2_set_service` die Audio- und Tastenabfrage
einbinden. Der Callback darf während der Verarbeitung keine Pakete ändern
oder weitere Netzwerkfunktionen aufrufen. Die CCM-Berechnung arbeitet
dafür in Abschnitten von höchstens 128 Byte. Für Ein- und Ausgabe getrennte
Puffer verwenden. Die Ausgabe von `nx_wpa2_receive` benötigt mindestens
`NX_WPA2_FRAME` Byte. Beim Schließen der Verbindung `nx_wpa2_clear` aufrufen.

## Nachbaubarer Modelltest

Die folgenden Befehle gelten im Verzeichnis `firmware/open/network`.
`build_bearssl.py` unterstützt mit `--archive` eine lokale Kopie von
`bearssl-0.6.tar.gz`. Ohne diese Option lädt es das offizielle Quellarchiv.
Das Zielverzeichnis darf noch nicht existieren.

```sh
work=$(mktemp -d)
python3 -B build_bearssl.py --destination "$work/host"
make -C .. test-wpa2 BEARSSL_HOST_DIR="$work/host"
```

Der Test nutzt ausschließlich synthetische Frames. Für das Netz `IEEE` und die
Beispielpassphrase `password` prüft er den bekannten PMK. AES Key Unwrap und
CCM werden zusätzlich mit den Beispielen aus
[RFC 3394, Abschnitt 4.1](https://www.rfc-editor.org/rfc/rfc3394#section-4.1)
und [RFC 3610, Paket 1](https://www.rfc-editor.org/rfc/rfc3610#section-8)
verglichen. Die übrigen Referenzpakete stammen aus einer unabhängigen
Berechnung mit Python `hmac` und `cryptography`. Der DHCP-Test führt den
UDP- und DHCP-Code des Projekts mit Gruppen- und Einzeladressierung aus.
Der Test der Sendewarteschlange prüft die Freigabe nach Nachricht 4,
Wiederholungen und die gemeldeten Sequenznummern. Der Test der
Netzwerkauswahl prüft den zweiten Zugangspunkt, den Speicherschutz
für die SNonce und den Rückweg zu LAN. Das separate Ziel
`make -C .. test-c` enthält das PIO-Modell für den D11-Sendekopf.
Dieses Modell prüft weder die physische Funkverbindung noch die Sendeleistung
oder die Laufzeit bei Audiowiedergabe am Gerät.

Für die ARM-Bibliothek benötigt Clang die C-Header für ARM-EABI.

```sh
python3 -B build_bearssl.py --arm --headers "$ARM_C_HEADERS" --destination "$work/arm"
```

Das erzeugte Verzeichnis ist der Wert für `BEARSSL_DIR` beim Firmwarebau.

## Bibliothek und Quellen

Die lokale Implementierung verwendet HMAC, SHA-1, SHA-256, AES-CT und CCM aus
[BearSSL 0.6](https://www.bearssl.org/). SHA-1 dient ausschließlich den von
WPA2-PSK vorgegebenen HMAC-Verfahren. Der Build prüft das
[Quellarchiv](https://www.bearssl.org/bearssl-0.6.tar.gz) auf SHA-256
`6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14`.
Das Skript legt die originale MIT-Lizenz von Thomas Pornin als
`LICENSE.txt` neben der Bibliothek ab. Bei Verteilung einer damit gebauten
Firmware diese Datei mitliefern.

Als technische Referenzen dienten die
[RSN-Zustandsmaschine von wpa_supplicant](https://w1.fi/hostapd/devel/src_2rsn__supp_2wpa_8c_source.html)
und die [CCMP-Verarbeitung in mac80211](https://codebrowser.dev/linux/linux/net/mac80211/wpa.c.html).
