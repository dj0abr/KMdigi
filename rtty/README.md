# libKMrtty

C++17-Modem für Amateurfunk-RTTY mit 45,45 Bd, 170 Hz Shift und ITA2 nach ITU-T S.1. Es verwendet AFSK mit 2125 Hz Mark und 2295 Hz Space, ein Startbit, fünf Datenbits (LSB zuerst) und 1,5 Stopbits. Separate RX- und TX-Threads verarbeiten die beiden Richtungen gleichzeitig. Alle Nutzdaten laufen über IPv4-Loopback.

Die Bibliothek verwendet intern LiquidDSP. Beim gemeinsamen Build wird dasselbe statische LiquidDSP-Archiv für beide Bibliotheken verwendet. Die Qt-Testanwendung und KMdigi koppeln `libKMrtty` und `libKMaudio` über die PCM-Ports. Der eigenständige Modembuild benötigt weder Qt noch KMaudio.

## Linux

Auf Debian, Ubuntu oder Linux Mint im RTTY-Projektverzeichnis ausführen.

```bash
./scripts/install-deps.sh
./scripts/build.sh
./dist/linux/bin/kmrtty-test
```

Der Build erwartet das Audio-Projekt im Nachbarverzeichnis `../audio`. Bei abweichender Lage `KMAUDIO_SOURCE_DIR=/pfad/zum/audio ./scripts/build.sh` verwenden. Die Installation unter `dist/linux` enthält `bin/kmrtty-test`, die versionierten `libKMaudio.so` und `libKMrtty.so` samt Symlinks sowie deren Header und CMake-Pakete.

Nur die Linux-Entwicklungs- und Laufzeitdateien für KMaudio erzeugen:

```bash
./scripts/build.sh --audio-only
```

Nur das eigenständige RTTY-Modem bauen:

```bash
./scripts/build.sh --rtty-only
```

## Windows x64

1. [MSYS2 installieren](https://www.msys2.org/) und die **UCRT64-Shell** öffnen.
2. `pacman -Syu` ausführen. Wenn MSYS2 einen Neustart der Shell verlangt, erneut UCRT64 öffnen und den Befehl wiederholen.
3. In der UCRT64-Shell ins RTTY-Projektverzeichnis wechseln und die Skripte ausführen.

   ```bash
   bash scripts/install-deps.sh
   bash scripts/build.sh
   ./dist/windows/bin/kmrtty-test.exe
   ```

`dist/windows/bin` enthält die Anwendung und beide DLLs. Unter `dist/windows/lib` stehen die MinGW-Importbibliotheken und CMake-Pakete, unter `dist/windows/include` die Header. C++-Aufrufer verwenden dieselbe UCRT64-Toolchain. Zum Start außerhalb der UCRT64-Shell kann das Verzeichnis `C:\msys64\ucrt64\bin` in den Windows-`PATH` aufgenommen werden, damit die Anwendung Qt und die MinGW-Laufzeit findet. Die Optionen `--audio-only` und `--rtty-only` sind auch unter Windows verfügbar.

Beide Plattformen laden beim ersten Build die Quellabhängigkeiten über Git. Der Build verwendet standardmäßig LiquidDSP 1.8.3. Mit `KMRTTY_LIQUID_REF` kann ein anderer Git-Stand angegeben werden. `KMRTTY_BUILD_DIR` und `KMRTTY_INSTALL_DIR` ändern die Ausgabeorte. Zusätzliche CMake-Optionen gehen an den ausgewählten Build. Bei bereits vorhandenen LiquidDSP- und miniaudio-Quellbäumen kann man sie im Audio-Build mit `--audio-only -DFETCHCONTENT_SOURCE_DIR_KMAUDIO_LIQUID=… -DFETCHCONTENT_SOURCE_DIR_KMAUDIO_MINIAUDIO=…` angeben und danach den gemeinsamen Build aus demselben Build-Verzeichnis starten.

## Qt-Testanwendung

Audioeingang und Audioausgang wählen und **Start** klicken. Die Auswahl übernimmt Geräte und IDs direkt aus `libKMaudio`. Eingefügte und getippte Zeichen im Sendefeld werden sofort per UDP übergeben. Der Empfangstext erscheint im oberen Feld. **Stopp** gibt beide Threads, die Soundkarten und die Ports frei. Für einen akustischen Testton kann der Wiedergabeausgang mit dem Aufnahmegerät verbunden oder ein virtuelles Audiogerät mit Monitor-Eingang verwendet werden. Die beiden Modemrichtungen bleiben dabei unabhängig.

## UDP-Schnittstelle

### Steuerung aus KMdigi und anderen Oberflächen

Das GUI bindet `127.0.0.1:47123` und startet eine Instanz von libKMrtty mit `kmrtty::RttyInterface::startUdpControl()`. Der Aufruf wartet, bis der RTTY-Thread Port 47122 gebunden hat. Der Thread verarbeitet Befehle und erzeugt das Sende-PCM. Für die Decodierung des Empfangs-PCM startet libKMrtty bei `ENABLE` seinen RX-Thread.

| UDP-Ziel auf 127.0.0.1 | Richtung | Inhalt |
| --- | --- | --- |
| `47122` | GUI → libKMrtty | Befehle und Sendetext |
| `47123` | libKMrtty → GUI | Antworten, Empfangstext und Status |
| `47120` (Standard) | libKMaudio → libKMrtty | Empfangs-PCM |
| `47121` (Standard) | libKMrtty → libKMaudio | Sende-PCM und Wiedergabemarkierungen |

Das GUI sendet von Port 47123. Antworten, Status und Empfangstext kommen von Port 47122. Jedes Datagramm enthält genau eine Nachricht und ist höchstens 1024 Byte groß.

Befehle haben die Form `KMR1 <id> <BEFEHL> [Argumente]` mit einzelnen ASCII-Leerzeichen und ohne abschließenden Zeilenumbruch. Die ID ist eine dezimale Zahl von 1 bis 4294967295. Für jeden neuen Befehl erhöht das GUI die ID und wartet auf die dazugehörige Antwort. `KMR1 <id> OK` bestätigt den Befehl. Bei `KMR1 <id> ERR` folgen ein LF-Byte und eine UTF-8-Fehlermeldung. Bei einem Timeout kann das GUI dasselbe Datagramm mit derselben ID erneut senden. libKMrtty speichert die letzte Antwort und ignoriert IDs, die kleiner als die zuletzt verarbeitete ID sind.

| Befehl | Argumente | Wirkung |
| --- | --- | --- |
| `ENABLE` | `rxPcm txPcm session` | Empfangs- und Sende-PCM konfigurieren und das Modem aktivieren. Die Sitzungsnummer ist eine von null verschiedene vorzeichenlose 32-Bit-Zahl. Die beiden PCM-Ports müssen voneinander und von den GUI-Ports verschieden sein. |
| `TX_START` | | Sendung beginnen. Bei leerer Warteschlange sendet das Modul Leerlaufzeichen. |
| `TX_STOP` | | Sendung abbrechen, ungesendeten Text verwerfen und Empfang fortsetzen. |
| `DISABLE` | | Modem deaktivieren und PCM-Ports freigeben. Der Steuerport bleibt bis zum Zerstören der Bibliotheksinstanz erreichbar. |

Sende- und Empfangstext haben die Form `KMR1 TEXT <session>`, gefolgt von einem LF-Byte und 1 bis 512 Byte UTF-8. Das erste LF trennt den Header vom Text. Weitere LF-Bytes gehören zum Text. Textdatagramme werden der aktiven Sitzung zugeordnet. Das Modem nimmt Sendetext während einer aktiven oder gerade angeforderten Sendung an.

Status verwendet das gemeinsame Binärformat `KME1` mit der Sitzungsnummer aus `ENABLE`. Der 13-Byte-Header enthält die vier ASCII-Bytes `KME1`, ein Ereignisbyte sowie Sitzungsnummer und Wert als vorzeichenlose 32-Bit-Zahlen in Little Endian. Danach kann UTF-8-Text folgen. RTTY meldet 1 (bereit), 2 (Fehler), 3 (Hinweis, etwa voller Puffer), 4 (Sendestart) und 6 (Sendeabbruch). Die Wiedergabemarkierungen 4 und 6 gehen im selben UDP-Strom wie das Sende-PCM direkt an libKMaudio.

### Eigenständiger Betrieb mit der C++-Schnittstelle

Alle Ports verwenden `127.0.0.1` und lassen sich vor dem Start einstellen.

| Datenstrom | Standardport | Absender → Empfänger |
| --- | --- | --- |
| RX-Audio | `47120` | KMaudio-Aufnahme → KMrtty |
| TX-Audio | `47121` | KMrtty → KMaudio-Wiedergabe |
| TX-Text | `47122` | Hauptprogramm → KMrtty |
| RX-Text | `47123` | KMrtty → Hauptprogramm |

- Audio besteht aus vorzeichenbehaftetem 16-Bit-Little-Endian-PCM mit 12.000 Samples/s, mono, ohne Header. KMrtty sendet von Start bis Stopp 120 Samples (240 Byte) je 10 ms. Der TX-Strom beginnt mit rund 1,06 s Mark für den Audioanlauf. Bei leerer Sendewarteschlange folgt ITA2-LTRS (`0x1F`) als fortlaufendes Leerlaufzeichen (Diddle). Nutztext beginnt nach dem laufenden Zeichen. Empfangene LTRS-Zeichen schalten auf Buchstaben um und erzeugen keine Textausgabe. RX akzeptiert 1 bis 600 vollständige Samples pro Datagramm.
- TX-Text besteht aus UTF-8. Pro Datagramm sind bis zu 512 Byte möglich. Nach dem Umsetzen in ITA2 werden maximal 2048 Codes zwischengespeichert. Ein Datagramm, das diese Grenze überschreiten würde, wird verworfen. Kleinschreibung wird in Großschreibung, Umlaute werden in AE/OE/UE und ß in SS umgesetzt. Ein eigenständiges LF wird als CR/LF gesendet, andere nicht darstellbare Druckzeichen als Fragezeichen.
- RX-Text enthält dekodierte Zeichen als ASCII und damit gültiges UTF-8. CR und LF werden wie empfangen ausgegeben. Datagrammgrenzen folgen der Dekodierung und können Zeichen oder Zeilen beliebig aufteilen.
- UDP-Datagramme enthalten reine Nutzdaten ohne Terminator. Beim Stoppen endet der TX-Strom und die Sendewarteschlange wird verworfen.

## In ein C++-Programm einbinden

```cmake
find_package(KMrtty 1.2 CONFIG REQUIRED)
target_link_libraries(meine_anwendung PRIVATE KMrtty::KMrtty)
```

Bei der CMake-Konfiguration `-DCMAKE_PREFIX_PATH=/pfad/zum/rtty/dist/linux` bzw. den Windows-Installationspfad angeben. Beide Bibliotheken können über ihre jeweiligen CMake-Targets separat eingebunden werden.

```cpp
#include <KMrtty/KMrtty.hpp>

// Zuerst den UDP-Empfänger der Anwendung an 127.0.0.1:47123 binden.
kmrtty::RttyInterface rtty;
rtty.setUdpPorts(47120, 47121, 47122, 47123);
rtty.start();

// Ab hier Texte über UDP senden und empfangen.
// stop() ist auch über den Destruktor sichergestellt.
rtty.stop();
```

`start()` bindet die Ports synchron und meldet Startfehler als C++-Ausnahme. Bei einem späteren Fehler liefert `isRunning()` den Wert `false` und `lastError()` die Ursache. Nach `stop()` können die Ports für den nächsten Start neu gesetzt werden.

### Audioports zwischen Modulen wechseln

Das Hauptprogramm kann `libKMrtty` mit `rtty.setEnabled(true)` aktivieren und mit `rtty.setEnabled(false)` deaktivieren. Die Portkonfiguration bleibt für die nächste Aktivierung gespeichert. Die Deaktivierung wartet auf beide RTTY-Threads, verwirft ausstehenden Sendetext und schließt die UDP-Sockets. Sobald der Aufruf zurückkehrt, kann das nächste Modul den Aufnahmeport binden und an denselben Wiedergabeport senden. `libKMaudio` kann dabei weiterlaufen. Bereits gepuffertes Audio kann noch kurz ausgegeben werden.

Der Build führt einen UDP-Test ohne Soundkarte aus. Er prüft gleichzeitiges Senden und Empfangen, die TX-Töne und das ITA2-Timing gegen eine unabhängige Referenz, LTRS-Leerlauf mit erneutem Wechsel zu Ziffern, den RX-Empfang bei Rauschen und Frequenzversatz sowie die Übergabe der Audioports nach dem Deaktivieren.

### Explizite Sendesteuerung

`setEventUdpPort(port, session)` aktiviert den UDP-Status und expliziten Sendebetrieb. `startTransmission()` startet den TX-Worker-Abschnitt. Das Hauptprogramm sendet den UTF-8-Text an den konfigurierten Text-UDP-Port. `stopTransmission()` verwirft wartenden Text und Symbole. Der RX-Thread bleibt aktiv. Das Modul meldet Sendestatus und Pufferfehler per UDP und sendet die Wiedergabemarkierungen direkt im PCM-UDP-Strom. Ohne konfigurierten Ereignisport gilt der eigenständige Modus mit fortlaufenden Leerlauftönen.
