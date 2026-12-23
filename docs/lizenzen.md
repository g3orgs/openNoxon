# Lizenzen und Quellcode

Der eigene openNoxon-Code steht unter der **GNU General Public License, Version 2** (`GPL-2.0-only`). Für eingebundene Fremdkomponenten gelten ihre jeweiligen Lizenz- und Urheberrechtshinweise. [Projektlizenz](../LICENSE)

| Komponente | Lizenz und Quellherkunft |
| --- | --- |
| lwIP 2.2.1 | BSD-3-Clause. [Lizenz](../licenses/lwIP.txt) · [Quellstand](https://github.com/lwip-tcpip/lwip/tree/STABLE-2_2_1_RELEASE) |
| libmad 0.16.4 | GPL-2.0-or-later. Das Buildskript ergänzt Aufrufe für die Geräteschleife beim ARM-Bau. [Lizenzhinweis](../licenses/libmad.txt) · [Buildskript](../firmware/open/codec/build_libmad.py) · [Quellpaket](https://packages.debian.org/source/sid/libmad) |
| FAAD2 2.11.4 | GPL-2.0-or-later. AAC-Builds verwenden den Festkommabuild für AAC-LC und SBR. Code from FAAD2 is copyright (c) Nero AG, www.nero.com. [Lizenzhinweis](../licenses/FAAD2.txt) · [Buildskript](../firmware/open/codec/build_faad.py) · [Quellarchiv](https://github.com/knik0/faad2/tree/2.11.4) |
| Opus 1.5.2 | BSD-3-Clause. Opus-Builds verwenden den Festkommadecoder mit kurzen Aufrufen für Audioausgabe und Tastenabfrage. [Lizenzhinweis](../licenses/Opus.txt) · [Buildskript](../firmware/open/codec/build_opus.py) · [Quellarchiv](https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz) |
| minimp3 | CC0-1.0. Der Header für den Referenzdecoder ist im Quellbaum enthalten. [Lizenz](../firmware/open/codec/vendor/LICENSE) · [Quellstand](https://github.com/lieff/minimp3/tree/8e80fbdd10970cdb93afc9d0f7ce6631537ee787) |
| BearSSL 0.6 | MIT. [Lizenz](../licenses/BearSSL.txt) · [Quellarchiv](https://www.bearssl.org/bearssl-0.6.tar.gz) |
| OpenFWWF 5.2 | GPL-2.0-only. Für die passive Suche passt openNoxon den geladenen Mikrocode im Arbeitsspeicher an. [Lizenzhinweis](../licenses/OpenFWWF.txt) · [Quellarchiv](https://src.fedoraproject.org/repo/pkgs/b43-openfwwf/openfwwf-5.2.tar.gz/e045a135453274e439ae183f8498b0fa/openfwwf-5.2.tar.gz) |
| Linux b43 | Die Empfängertabellen und Teile der Registerinitialisierung beziehen sich auf Linux b43. [Lizenzhinweise](../licenses/Linux-b43.txt) · [Linux v6.12](https://github.com/torvalds/linux/tree/v6.12/drivers/net/wireless/broadcom/b43) |
| GCC ARM-EABI-Laufzeit (`libgcc`) | GPL mit GCC Runtime Library Exception für die Laufzeitbibliothek. [GPL-3.0](../licenses/GPL-3.0.txt) · [Runtime Library Exception](../licenses/GCC-COPYING.RUNTIME.txt) · [GCC-Quellen](https://gcc.gnu.org/releases.html) |

Die Quellen und Buildskripte zur jeweiligen veröffentlichten BCD werden unter dem zugehörigen Release bereitgestellt. Die TerraTec-Original-Firmware und die auf dem Gerät vorhandenen Herstellerdaten gehören zum jeweiligen Herstellerpaket. [Releases](https://github.com/g3orgs/openNoxon/releases)

## Windows-Installationspaket

Das Windows-ZIP enthält das unveränderte eingebettete **CPython 3.14.11 (32 Bit)**. Die PSF-Lizenz und die Lizenzhinweise der enthaltenen Komponenten liegen im ZIP unter `runtime/LICENSE.txt`. [Python-Release und Quellarchiv](https://www.python.org/downloads/release/python-31411/) · [Python-Lizenz](https://docs.python.org/3.14/license.html) · [Paketierungswerkzeug](../tools/build-windows-kit.py)
