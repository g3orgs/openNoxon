# Prüfnotiz zur manuellen WLAN-Zugangspunktwahl

Am NOXON 90elf wurde `openNoxon-test-manual-ap`, Build `2026-12-28T11:00:00`, per LAN installiert. Der Bootloader bestätigte den vollständigen Upload und die Prüfsummen vor dem einmaligen Schreibvorgang. UART und Geräte-API bestätigten den neuen Build sowie die vorhandenen Sender, Alarme und WLAN-Einstellungen. Bei einer späteren Prüfung wurde das Radio über LAN erfolgreich auf **v0.1.2** zurückgesetzt. Sender, Alarme und Netzwerkprofile blieben erhalten. [Rückkehr zur stabilen Firmware](update.md#von-der-wlan-vorabversion-zu-v012-zurückkehren)

## Testbuild installieren

Lade das passende Installationspaket für **v0.1.3-manual-ap.1** und prüfe seinen SHA-256-Wert anhand der Prüfsummen im Release. Das Kit erzeugt mit deinem TerraTec-Originalpaket 6921 lokal die bytegleiche getestete BCD und prüft deren SHA-256. [Vorabversion und Prüfsummen](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.3-manual-ap.1)

Sichere die Einstellungen und folge den LAN-Update-Schritten ab Abschnitt 3 der Installationsanleitung. Prüfe vor **Ok** im Bootloader **New Firmware Date** auf **2026-12-28 11:00:00**. Nach dem Neustart zeigt **Einstellungen → About** den Build `openNoxon-test-manual-ap`. Die regulären Downloads in der Installationsanleitung gehören zum stabilen Release **v0.1.2**. [Einstellungen sichern](update.md#vor-einem-update-von-opennoxon) · [LAN-Update öffnen](update.md#3-die-update-seite-des-radios-öffnen) · [Stabiler Release v0.1.2](https://github.com/g3orgs/openNoxon/releases/tag/v0.1.2)

BCD SHA-256 `b3b03b07762d0bf6818b56859bdeeb8034ae8bf32a39227f077b5f3e351c2e10`, Header-CRC `A1A054B6`, Anwendungs-CRC `BBA86A6F`.

## Suche, Auswahl und Rückkehr

**Zurück** vor der Suchbestätigung ließ die Verbindung bestehen. Die bestätigte Suche zeigte zwei Zugangspunkte desselben gespeicherten WLANs. A auf Kanal 6 wurde nach der Wiederanmeldung als aktiv markiert. B erschien getrennt auf Kanal 1. Das WLAN-Profil blieb gleich. [Bedienung der Zugangspunktwahl](bedienung.md#im-selben-wlan-den-zugangspunkt-wechseln)

| Versuch mit Standard-Funkprofil | Letzter beobachteter Schritt auf B | Rückkehr zu A |
| --- | --- | ---: |
| 1 | Zielbeacon gefunden. Bei der 802.11-Authentifizierung wurde kein Funk-ACK empfangen. | 2,045 s |
| 2 | Neuer Scan, gleicher Zielbeacon und gleicher Fehlschlag. | 3,232 s |
| 3 | Neuer Scan, gleicher Zielbeacon und gleicher Fehlschlag. | 1,986 s |

In allen drei Versuchen zeigte das LCD **Altes WLAN wieder da** und markierte den ursprünglichen Zugangspunkt A. UART bestätigte dessen erneute WPA2-Anmeldung und die Adresszuteilung per DHCP. Die Zugangspunkte blieben während der Versuche unverändert.

Mit der vorübergehend aktivierten CCK-Diagnose bestätigte B beim automatischen Anlauf die Authentifizierung. Der Versuch scheiterte danach vor Abschluss der Assoziation. Bei der manuellen Auswahl unter derselben Diagnoseeinstellung gelangen Authentifizierung und Assoziation. Das Radio empfing die erste WPA2-Nachricht (EAPOL-M1), dann blieb eine Funkbestätigung aus. WPA2-M3 und DHCP wurden auf B in keinem der Versuche erreicht. Das Radio kehrte nach der manuellen Auswahl in 2,421 s zu A zurück. Die Messung zeigt die Phase des Fehlschlags. Die Ursache der fehlenden Funkbestätigungen bleibt offen.

## MP3-Wiedergabe

| Firmware und Wiedergabepfad | Gerätezeit | Ergebnis |
| --- | ---: | --- |
| AP-Testbuild, WLAN über A | 192,987 s | Vier PCM-Lücken in den letzten rund 22 s, insgesamt 361.056 Füllframes bzw. rund 8,32 s Stille. Player und WLAN blieben aktiv. DMA-Unterläufe, Stillstände und Fehler blieben bei null. |
| AP-Testbuild, WLAN über B | — | Wiedergabe mangels vollständiger Verbindung nicht gestartet. |
| Früherer v0.1.2-Build, separater Testzugangspunkt auf Kanal 6 | 192,992 s | Keine PCM-Lücken. Separater Wiedergabetest ohne manuelle Zugangspunktwahl. |

Auf A bestätigte TCP im Mittel 14.394 B/s. Der Sender übertrug 365.684 TCP-Nutzbytes erneut. Der komprimierte Vorpuffer war am letzten Messpunkt leer. Die CCK-Einstellung wurde anschließend zurückgesetzt. Am Ende dieser Messreihe lief noch der Testbuild. Das Radio war wieder mit A verbunden, die Uhransicht aktiv, der Player gestoppt und die temporäre Test-URL gelöscht. [Hintergrund zu WLAN-Audio](wlan-audio.md)

Die offenen WLAN-Befunde werden in den Issues weiterverfolgt. [MP3-Aussetzer #7](https://github.com/g3orgs/openNoxon/issues/7) · [AP-Anmeldung #8](https://github.com/g3orgs/openNoxon/issues/8) · [AAC-Wiedergabe #1](https://github.com/g3orgs/openNoxon/issues/1)

## Test wiederholen

1. Für einen vollständigen Wechseltest zwei kontrollierte 2,4-GHz-Zugangspunkte mit demselben WLAN-Namen und derselben WPA2-Personal-Konfiguration mit AES-CCMP bereitstellen. Für den Gleichkanaltest beide auf denselben Kanal setzen. Bei gestoppter Wiedergabe die Suche starten, beide Einträge prüfen und A → B → A wählen. Die Aktivmarkierung nach jedem Wechsel kontrollieren und WPA2 sowie Adresszuteilung im UART-Status prüfen.
2. Auf jedem erfolgreich verbundenen Zugangspunkt dieselbe lokale, mindestens 282 s lange synthetische MP3-Datei mit 128 kbit/s CBR, 44,1 kHz und Stereo per HTTP/1.0 abspielen. Die ersten 160 KiB ohne zusätzliche Pause senden, danach jeweils 4 KiB im Abstand von rund 250 ms (16.400 B/s). Die gemessene Datei hatte SHA-256 `196597af9a070e50b1f172469f0ebad653d12bda5d29233ef2416be943385d52`. Pufferprofil und Audioeinstellungen für vergleichbare Läufe gleich halten.
3. Nach Beginn der PCM-Ausgabe mindestens 185 s Gerätezeit messen. Über UART zusammengehörende `V`- und `v`-Abfragen für Transport, Streambytes, PCM und DMA erfassen. Mit `J` Funkkanal und Profil prüfen. Anschließend den Player stoppen und die ursprüngliche Verbindung prüfen. Nur anonymisierte Ergebnisse in die Prüfnotiz übernehmen. [Gerätetest über UART](../firmware/open/standalone/README.md#manuelle-wlan-zugangspunktwahl-über-j1-prüfen), [MP3-Auswertung](../tools/analyze_wlan_mp3.py)

Die erfolgreiche Hin- und Rückwahl mit zwei erreichbaren Zugangspunkten sowie der Dauertest auf B stehen am Gerät aus. Der Fall zweier Zugangspunkte auf demselben Kanal wurde im ARM926-Emulator geprüft.

Für einen neuen Vergleich lässt sich ein geeignetes lokales Testsignal erzeugen. Innerhalb des Vergleichs dieselbe erzeugte Datei verwenden.

```sh
ffmpeg -f lavfi -i 'sine=frequency=997:sample_rate=44100:duration=282' \
  -ac 2 -c:a libmp3lame -b:a 128k test-mp3-128.mp3
```

## Ergänzende Regressionstests

- `make -C firmware/open test` prüfte die native Bedienung und LCD-Ausgabe sowie 75 Simulator- und Pakettests. Hinzu kamen 11 HTTP- und 3 MQTT-Tests. [Bedienungstests](../firmware/open/ui/test_noxon_ui.c), [LCD-Tests](../firmware/open/platform/test_lcd_view.c)
- `make -C firmware/open test-wpa2` prüfte gezielte Auswahl, Abbruch, DHCP-Zeitlimit und Rückkehr. [WPA2-Testaufbau](../firmware/open/network/WPA2.md#nachbaubarer-modelltest), [Zielauswahl](../firmware/open/standalone/test_wlan_link.c), [Verbindungsabläufe](../firmware/open/standalone/test_wifi_retry.c)
- `test-wlan-station` prüfte im gelinkten ARM926-Build zwei Zugangspunkte mit gleicher SSID auf Kanal 6. Ein wiederholtes Beacon erzeugte keinen zweiten Eintrag. Ein Frame mit fehlerhafter Prüfsumme wurde verworfen. Die Probe bestand auch mit dem optionalen Live-Scan. Der vollständige ARM-Build bestand außerdem die vorhandenen Boot-, LCD-, Funk-, Web- und Audio-Modelle. [ARM-Bau- und Testanleitung](../firmware/open/standalone/README.md#bauen-und-prüfen), [WLAN-Stationsemulator](../firmware/open/standalone/test_wlan_station.py)
