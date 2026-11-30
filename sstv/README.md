# libKMsstv

C++17-Bibliothek für Martin 1, Martin 2, Scottie 1 und Scottie 2. Zwei unabhängige
Threads verarbeiten Empfang und Sendung gleichzeitig. Der Empfang erkennt den
Modus automatisch anhand des VIS-Headers (Vertical Interval Signaling) oder
steigt bei einem bereits laufenden Bild über die Zeilensynchronisation ein.
Alle vier Modi verwenden ein RGB-Raster mit 320 × 256 Pixeln.

## Linux

Auf Debian, Ubuntu oder Linux Mint im SSTV-Projektverzeichnis ausführen.

```bash
./scripts/install-deps.sh
./scripts/build.sh
./dist/linux/bin/kmsstv-test
```

Das Build-Skript verwendet standardmäßig das benachbarte KMaudio-Projekt
`../audio` und linkt dasselbe statische LiquidDSP-Archiv in beide Bibliotheken.
Unter `dist/linux` liegen die Testanwendung, die versionierte `libKMsstv.so`
mit Symlinks, Header und CMake-Paket sowie die entsprechenden KMaudio-Dateien.
Die Testanwendung akzeptiert Qt 6 oder Qt 5.15.

Für den unabhängigen Bibliotheksbuild können beide Skripte mit
`--library-only` aufgerufen werden. Damit entfallen KMaudio und Qt.
Für ein separates Installationsverzeichnis `KMSSTV_INSTALL_DIR` setzen.

## Windows x64

1. [MSYS2 installieren](https://www.msys2.org/) und die **UCRT64-Shell** öffnen.
2. Mit `pacman -Syu` aktualisieren. Falls MSYS2 einen Neustart der Shell
   verlangt, erneut UCRT64 öffnen und den Befehl wiederholen.
3. Im SSTV-Projektverzeichnis ausführen.

   ```bash
   bash scripts/install-deps.sh
   bash scripts/build.sh
   ./dist/windows/bin/kmsstv-test.exe
   ```

`dist/windows/bin` enthält `libKMsstv.dll`, die Testanwendung und beim
gemeinsamen Build `libKMaudio.dll`. In `dist/windows/lib` liegen
`libKMsstv.dll.a` und das CMake-Paket. `--library-only` ist auch hier für
beide Skripte verfügbar. C++-Aufrufer verwenden dieselbe MinGW/UCRT64-Toolchain.
Die UCRT64-Shell stellt die Qt- und Compiler-Laufzeit-DLLs über den Suchpfad
bereit. Zum Start außerhalb der Shell kann man für einen lokalen Test
`C:\msys64\ucrt64\bin` in den Windows-`PATH` aufnehmen.

Die Standardskripte verwenden LiquidDSP 1.8.3 aus einer festen Revision.
Beim ersten Build können Git-Downloads nötig sein. Für andere Verzeichnisse
stehen `KMSSTV_BUILD_DIR`, `KMSSTV_INSTALL_DIR` und `KMAUDIO_SOURCE_DIR`
bereit. `KMAUDIO_PREFIX` verweist alternativ auf eine bestehende
KMaudio-Installation für den GUI-Build. Diese Installation muss dann auch zur
Laufzeit erreichbar sein. Ein vorhandenes, zur Toolchain passendes statisches
LiquidDSP-Archiv kann über `KMSSTV_LIQUID_BUILD_DIR` (mit `libliquid.a` und
`liquid/liquid.h`) sowie `KMSSTV_LIQUID_LICENSE` wiederverwendet werden.
Beim KMaudio-Quellbuild lassen sich vorhandene Quellverzeichnisse über
`KMAUDIO_LIQUID_SOURCE_DIR` und `KMAUDIO_MINIAUDIO_SOURCE_DIR` angeben.
Weitere Argumente an `build.sh` werden an die SSTV-CMake-Konfiguration
weitergegeben.

## Qt-Testanwendung

Audioeingang und Audioausgang auswählen und **Audio starten** klicken. Bei
aktiviertem Kontrollkästchen **SSTV aktiv** starten beide Bibliotheken.
Empfangene Bildzeilen erscheinen laufend in der Vorschau. Zum Senden den Modus
und eine PNG-, JPEG- oder BMP-Datei wählen und **Senden** klicken. **Senden
stoppen** lässt den Empfang weiterlaufen. Das Kontrollkästchen **SSTV aktiv**
gibt bei Bedarf die Audio-UDP-Ports für ein anderes Modul frei, während
libKMaudio weiterläuft.

Für den akustischen Rundlauf einen Audioausgang mit dem gewünschten
Aufnahmeeingang verbinden oder den Monitor eines virtuellen Audiogeräts
auswählen. Für die automatischen Tests wird keine Soundkarte benötigt.

## In ein C++-Programm einbinden

```cmake
find_package(KMsstv 1.3 CONFIG REQUIRED)
target_link_libraries(meine_anwendung PRIVATE KMsstv::KMsstv)
```

`CMAKE_PREFIX_PATH` beim Konfigurieren auf das passende Installationsverzeichnis
setzen. Linux-Anwendungen müssen die `libKMsstv.so.1` zur Laufzeit finden,
etwa über den Installationspfad oder einen relativen RPATH. Unter Windows gehört
`libKMsstv.dll` neben die Anwendung oder in den DLL-Suchpfad.

```cpp
#include <KMsstv/KMsstv.hpp>
#include <KMsstv/UdpImage.hpp>

// Zuerst den eigenen Bild-UDP-Socket an 127.0.0.1:47124 binden.
kmsstv::SstvInterface sstv;
sstv.setImageUdpPort(47124);
sstv.start();

// Optional senden. Der Empfang läuft dabei weiter.
sstv.setTxMode(kmsstv::Mode::martin1);
sstv.setImageFile("/pfad/zum/bild.png");
sstv.startTransmission();

// Optional für ein anderes Audiomodul freigeben.
sstv.setEnabled(false);
```

Die Empfangsanwendung kann den Zielport vor `start()` mit
`setImageUdpPort()` ändern. Für eigene Audioportnummern gibt es
`setUdpPorts(captureListen, playbackDestination, imageDestination)`.
In der Audiobibliothek müssen die beiden Audioportnummern dazu passen. Den
Audioaufnahmeport zunächst mit dem SSTV-Worker binden und dann die Audioaufnahme
starten. Aufrufe zur Konfiguration und Steuerung gehören auf einen Kontrollthread.
`start()` bindet den Aufnahmeport synchron und meldet Bindefehler als Ausnahme.
Bei einem späteren Workerfehler liefern `isRunning()` und `lastError()` den
Status. `stop()` oder `setEnabled(false)` warten auf beide Threads und schließen
die Sockets. `setEnabled(true)` verwendet erneut die gespeicherten Einstellungen.

`setImageFile()` lädt die Datei mit einem nativen Dateisystempfad, passt sie
proportional ein und ergänzt weiße Ränder. Transparenz wird auf Weiß
zusammengesetzt. Eine neue Datei oder Moduswahl gilt für den nächsten
Sendestart. `stopTransmission()` beendet die Ausgabe weiterer TX-Datagramme.
Bereits in der Audiobibliothek gepufferte Samples können noch kurz ausgegeben
werden. Bei regulärem Sendeschluss folgen ungefähr 200 ms Stille.

## UDP-Protokoll

### Steuerung aus KMdigi und anderen Oberflächen

Das GUI bindet seinen Empfangsport `127.0.0.1:47124` und startet den
Bibliotheksthread mit `kmsstv::SstvInterface::startUdpControl()`. Der
Aufruf wartet auf das Binden des Steuerports. libKMsstv verarbeitet
anschließend die UDP-Befehle im eigenen Steuerthread. RX-Decodierung und
Bildvorbereitung für TX laufen in den vorhandenen Modem-Threads.

| UDP-Ziel auf 127.0.0.1 | Richtung | Inhalt |
| --- | --- | --- |
| `47128` | GUI → libKMsstv | Befehle |
| `47124` | libKMsstv → GUI | Antworten, Status und Bilddatagramme |
| `47120` (Standard) | libKMaudio → libKMsstv | Empfangs-PCM |
| `47121` (Standard) | libKMsstv → libKMaudio | Sende-PCM und Wiedergabemarkierungen |

Das GUI sendet von Port 47124. Antworten, Status und Bilddatagramme
kommen von Port 47128. Ein Datagramm enthält genau eine Nachricht.
Befehle beginnen mit `KMS1 <id> <BEFEHL>` mit einzelnen ASCII-Leerzeichen.
Die ID ist eine Dezimalzahl von 1 bis 4294967295. Das GUI wartet auf
`KMS1 <id> OK` oder `KMS1 <id> ERR`, bei Fehlern gefolgt von LF und
UTF-8-Fehlertext. Bei einem Timeout kann das GUI denselben Befehl mit
derselben ID erneut senden. Der Worker speichert die letzte Antwort und
ignoriert kleinere IDs. Eine neue Anfrage erhält eine höhere ID.
Befehle sind bis zu 65507 Byte, Antworten bis zu 1024 Byte groß.

| Befehl | Argumente | Wirkung |
| --- | --- | --- |
| `ENABLE` | `rxPcm txPcm session` | PCM-Eingang binden und das Modem starten. Sitzungsnummer von 1 bis 4294967295. Die PCM-Ports müssen verschieden sein und dürfen 47124 oder 47128 nicht verwenden. |
| `TX_START` | `vis`, LF, UTF-8-Dateipfad | Bild laden und im gewählten Modus senden. `OK` bestätigt die Annahme. Ladefehler folgen als Statusereignis. |
| `TX_STOP` | | Vorbereitung oder Sendung abbrechen. RX läuft weiter. |
| `DISABLE` | | Modem stoppen und PCM-Ports freigeben. Der Steuerport bleibt bis zum Zerstören der Bibliotheksinstanz erreichbar. |

Bei `TX_START` beginnt der Dateipfad direkt hinter dem ersten LF und
reicht bis zum Ende des Datagramms. Leerzeichen sind Teil des Pfads.
Die VIS-Werte stehen in der Tabelle zum Bildformat. Ein Beispiel mit
absolutem Dateipfad und Martin 2.

```text
KMS1 2 TX_START 40
/home/user/Bilder/SSTV Test.png
```

Asynchroner Status verwendet das 13-Byte-Format `KME1`. Auf die vier
ASCII-Bytes folgen ein Ereignisbyte, die Sitzungsnummer und der Wert
als vorzeichenlose 32-Bit-Zahlen in Little Endian. Anschließend kann
UTF-8-Text folgen. SSTV meldet 1 (bereit), 2 (Workerfehler), 4
(Sendestart), 5 (Sendeende), 6 (Abbruch) und 7 (Fehler beim Vorbereiten).
Die PCM-Wiedergabemarkierungen 4, 5 und 6 gehen aus demselben Socket wie
das Sende-PCM direkt an libKMaudio.

### PCM und Bilddatagramme

Im eigenständigen C++-Modus sind 47120, 47121 und 47124 die voreingestellten
Ports für RX-PCM, TX-PCM und Bilddaten.

Audio ist 12.000 Samples/s, mono, signed PCM 16-Bit Little-Endian ohne
Header. RX akzeptiert 1 bis 600 Samples je Paket. TX sendet während einer
Sendung 120 Samples alle 10 ms. Bleiben gültige RX-Audiopakete mindestens
eine Sekunde aus, wird ein laufendes Bild beendet und der Decoder wartet
wieder auf VIS oder Zeilensync.

Bilddatagramme beginnen mit einem 20-Byte-Header. Mehrbytefelder sind
Little-Endian. Die Header-Funktion `kmsstv::decodeImagePacket()` prüft
und liest das Format lokal. Ein UDP-Paket entspricht genau einer Nachricht.

| Offset | Größe | Inhalt |
| --- | --- | --- |
| 0 | 4 | ASCII `KSST` |
| 4 | 1 | Protokollversion `1` |
| 5 | 1 | `1` Bildbeginn, `2` Zeile, `3` Bildende |
| 6 | 1 | VIS ohne Parität. Martin 1 = 44, Martin 2 = 40, Scottie 1 = 60, Scottie 2 = 56 |
| 7 | 1 | Flags. `0x01` Einstieg über Zeilensync ohne VIS. `0x02` Sync dieser Zeile erkannt. `0x04` Bild vollständig dekodiert |
| 8 | 8 | Bild-ID ab 1, innerhalb einer Bibliotheksinstanz monoton steigend |
| 16 | 2 | Zeilenindex 0 bis 255 bei Typ 2, sonst 0 |
| 18 | 2 | Reserviert, 0 |
| 20 | 960 | Nur bei Typ 2. 320 RGB-Pixel mit je 8 Bit für R, G und B |

Bildbeginn wird unmittelbar nach erfolgreicher VIS-Erkennung oder nach
Einstieg über Zeilensync gesendet. Bei Teilempfang beziehen sich die
Zeilenindizes auf den Einstiegspunkt. Vollständig bezieht sich auf die
dekodierten Audiodaten. Die Anwendung kann anhand von Bild-ID und
Zeilenindex zusätzlich ihren eigenen UDP-Empfang auf Vollständigkeit prüfen.

## Herkunft und Tests

Encoder, Decoder, Timing und Referenztests stammen aus dem lokalen
`hs-stv`-Projekt (Revision `412d431c12a95ce4d8a1a273668aa7e11b6c5fef`).
Die Basisrevision des ursprünglichen Modemkerns steht in `src/core/SOURCE.json`.
Für KMsstv wurde das FIR-Filter des Decoders auf LiquidDSP umgestellt.
Die Moduswerte und Zeitprofile entsprechen den in hs-stv abgeglichenen
[QSSTV-Parametern](https://github.com/ON4QZ/QSSTV/blob/master/src/sstv/sstvparam.cpp)
und [PySSTV-Parametern](https://github.com/dnet/pySSTV/blob/master/pysstv/color.py).
Dateidekodierung verwendet stb_image aus Revision
`f0569113c93ad095470c54bf34a17b36646bbbb5`.
Der übernommene SSTV-Kern und KMsstv stehen unter GPL-3.0-or-later.

Der Build führt unabhängige Codec-Referenztests für alle vier Modi aus.
Der UDP-Test prüft paralleles Senden und Empfangen inklusive VIS, RGB,
vollständiger und unterbrochener Bilder, Sendestopp und Weitergabe des
Audio-Empfangsports.

### Asynchrones Senden und Status

`startTransmission(datei, modus)` übergibt die Datei an den SSTV-Sendeworker. Der Worker lädt und skaliert das Bild und startet anschließend die Übertragung. `setEventUdpPort(port, session)` legt die UDP-Adresse für Laufzeitstatus und Ladefehler fest. Start-, Ende- und Abbruchmarkierungen gehen zusätzlich direkt über den PCM-Socket an das Audiomodul.

