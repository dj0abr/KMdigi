# libKMkgstv

C++17-Modem für KG-STV System 0. Ein Worker liest PCM über IPv4-Loopback, synchronisiert auf jeden Rahmen, prüft Header und Nutzdaten per CRC und liefert gültige 16×16-RGB-Kacheln sofort per UDP. Das Raster eines Bildes umfasst 20×15 Kacheln (320×240 Pixel). Der Empfänger und der WAV-Sender unterstützen MSK und 4L-FSK bei 1.200 Baud, jeweils mit und ohne Faltungscode. Der UDP-Sender unterstützt beide Modulationen mit NORM-Codierung.

KMdigi verwendet den Encoder für Echtzeit-PCM in MSK/NORM. Das C++-Werkzeug `kmkgstv-encode` erzeugt WAV-Dateien.

Die Bibliothek verwendet LiquidDSP für das Hilbert-Filter. Qt und libKMaudio werden von der Testanwendung verwendet. Die Bibliothek tauscht das von libKMaudio dokumentierte PCM-Format direkt über UDP aus.

## Linux

Auf Debian, Ubuntu und Linux Mint in diesem Verzeichnis ausführen.

```bash
./scripts/install-deps.sh
./scripts/build.sh
./dist/linux/bin/kmkgstv-test
```

Für den eigenständigen Bibliotheksbuild `--library-only` an beide Skripte übergeben. Der Build installiert `libKMkgstv.so` mit Versions-Symlinks, Headern und CMake-Paket in `dist/linux`.

Der GUI-Build verwendet standardmäßig das installierte CMake-Paket aus `../audio/dist/linux`. Falls es fehlt, baut er die Quellen aus `../audio` mit abgeschalteter Audio-Testanwendung. `KMAUDIO_PREFIX` wählt ein anderes installiertes Paket, `KMAUDIO_SOURCE_DIR` einen anderen Quellbaum. Wenn der Build eine vorhandene KMaudio-Installation nutzt, bleibt diese der Laufzeitpfad für die Testanwendung.

## Windows x64

1. [MSYS2 installieren](https://www.msys2.org/) und die **UCRT64-Shell** öffnen.
2. `pacman -Syu` ausführen. Falls die Shell neu gestartet werden muss, UCRT64 erneut öffnen und denselben Befehl wiederholen.
3. In das KG-STV-Projektverzeichnis wechseln und ausführen.

   ```bash
   bash scripts/install-deps.sh
   bash scripts/build.sh
   ./dist/windows/bin/kmkgstv-test.exe
   ```

`dist/windows/bin` enthält `libKMkgstv.dll` sowie die Testanwendung und ihre Audio-DLL. Unter `dist/windows/lib` liegen die Importbibliothek `libKMkgstv.dll.a` und das CMake-Paket. C++-Aufrufer verwenden dieselbe MinGW/UCRT64-Toolchain. Außerhalb der UCRT64-Shell benötigt die Testanwendung das Verzeichnis `ucrt64/bin` im `PATH` oder eine Installation mit den passenden Qt-, MinGW- und Plattformplugin-Dateien, zum Beispiel über `windeployqt`.

Beim GUI-Build wird `../audio/dist/windows` analog zu Linux verwendet oder bei Bedarf aus den Quellen gebaut. Für den reinen Bibliotheksbuild gilt auch hier `--library-only`.

## Build-Optionen

`KMKGSTV_BUILD_DIR` und `KMKGSTV_INSTALL_DIR` ändern die Ausgabeverzeichnisse. Das Build-Skript übernimmt ein passendes statisches LiquidDSP-Archiv aus dem Audio-Build, wenn eines vorhanden ist. Alternativ lassen sich das Archivverzeichnis und die Lizenz über `KMKGSTV_LIQUID_BUILD_DIR` und `KMKGSTV_LIQUID_LICENSE` angeben. Unter Linux nutzt der Build sonst die installierte LiquidDSP-Bibliothek. Unter Windows lädt und baut er bei Bedarf einen festgelegten LiquidDSP-Quellstand. `KMKGSTV_LIQUID_REF` überschreibt diesen Stand.

## Bildsendung als WAV erzeugen

```bash
./dist/linux/bin/kmkgstv-encode bild.png bild.wav DL0TEST
./dist/linux/bin/kmkgstv-encode bild.png bild-4fsk-conv.wav DL0TEST 4fsk conv
```

Die optionalen Argumente sind `msk` oder `4fsk` für die Modulation und
`norm` oder `conv` für die Nutzdatencodierung. Standard ist MSK/NORM.
Präambel, Synchronwort und Header werden in allen Kombinationen in MSK
gesendet. Der Header verwendet immer den Faltungscode.

Das Werkzeug liest PNG, JPEG und BMP, schneidet das Bild mittig auf 4:3 zu und
skaliert es auf 320×240 Pixel. Es sendet das angegebene ASCII-Rufzeichen und
300 Bildkacheln bei Scale 1.0, gefolgt von drei END-Rahmen. Die WAV enthält
Mono-PCM mit 12.000 Hz und 16 Bit. Unter Windows liegt das Werkzeug als
`dist/windows/bin/kmkgstv-encode.exe` vor.

Zum Prüfen aller vier Kombinationen mit dem vorhandenen Empfänger unter Linux:

```bash
for mode in msk 4fsk; do
    for coding in norm conv; do
        output="bild-$mode-$coding"
        ./dist/linux/bin/kmkgstv-encode bild.png "$output.wav" DL0TEST "$mode" "$coding" &&
            ffmpeg -v error -i "$output.wav" -f s16le "$output.pcm" &&
            ./build/linux/kgstv/kmkgstv-udp-test "$output.pcm" "$mode" "$coding" || exit 1
    done
done
```

Der Test erwartet 300 eindeutige Kacheln, einen Bildbeginn und ein vollständiges
Bildende vor dem Stoppen des Empfängers. Das Werkzeug verwendet den im
Nachbarmodul `../sstv` enthaltenen Bildlader `stb_image`. Ein Build mit `-DKMKGSTV_BUILD_ENCODER=OFF` stellt den Empfänger bereit. Die Sendefunktion in KMdigi verwendet den Encoder des Standardbuilds.

## In ein Hauptprogramm einbinden

```cmake
find_package(KMkgstv 1.3 CONFIG REQUIRED)
target_link_libraries(meine_anwendung PRIVATE KMkgstv::KMkgstv)
```

CMake mit `-DCMAKE_PREFIX_PATH=/pfad/zu/kgstv/dist/linux` bzw. dem Windows-Installationspfad konfigurieren.

```cpp
#include <KMkgstv/KMkgstv.hpp>
#include <KMkgstv/UdpImage.hpp>

kmkgstv::KgstvInterface kgstv;
kgstv.setMode(kmkgstv::Mode::automatic);     // Standard, alternativ msk oder fsk4
kgstv.setUdpPorts(47120, 47125);            // Audio-Leseport, Bild-Zielport
// Das Hauptprogramm bindet zuerst 127.0.0.1:47125.
kgstv.start();

// Für jedes empfangene UDP-Datagramm parseImageDatagram(data, size, message) aufrufen.
// Bei tile RGB-Zeilen an Pixelposition (16 * message.x, 16 * message.y) kopieren.

kgstv.setEnabled(false);                   // Thread beendet, Audioport freigegeben
// Nach Bedarf wieder mit kgstv.setEnabled(true) aktivieren.
```

`setImageUdpPort()` ändert nur das Bildziel. Konfigurationsaufrufe erfolgen bei gestopptem Worker über einen Steuerthread. `start()` und `setEnabled(true)` warten auf den erfolgreichen UDP-Bind und melden Startfehler als C++-Ausnahme. `lastError()` liefert den letzten Workerfehler. Beim Wechsel zu einem anderen Funkmodul kann libKMaudio weiterlaufen, während der Decoder seinen Port abgibt.

## UDP-Schnittstelle

### Steuerung aus KMdigi und anderen Oberflächen

Das GUI bindet `127.0.0.1:47125` und startet den Steuer- und Empfangsthread mit
`kmkgstv::KgstvInterface::startUdpControl()`. Der Aufruf wartet, bis der
Steuerport gebunden ist. Derselbe Worker verarbeitet die Befehle und
dekodiert bei aktivem Empfang die PCM-Datagramme.

| UDP-Ziel auf 127.0.0.1 | Richtung | Inhalt |
| --- | --- | --- |
| `47129` | GUI → libKMkgstv | Konfiguration sowie Empfangs- und Sendesteuerung |
| `47125` | libKMkgstv → GUI | Antworten, Status und `KGST`-Bilddatagramme |
| `47120` (Standard) | libKMaudio → libKMkgstv | Empfangs-PCM |
| `47121` (Standard) | libKMkgstv → libKMaudio | Sende-PCM und Wiedergabemarkierungen |

Das GUI sendet von Port 47125. Alle Antworten, Bilddaten und
Statusmeldungen kommen von Port 47129. Der Sendethread bereitet das Bild vor und gibt das PCM in Echtzeit aus.

Ein Befehl beginnt mit `KMG1 <id> <BEFEHL> [Argumente]`.
Der ASCII-Header verwendet einzelne Leerzeichen. Ein Befehlsdatagramm
ist höchstens 65507 Byte groß. Bei `TX_START` trennt ein LF-Byte
den Header vom UTF-8-Dateipfad. Die ID ist eine
Dezimalzahl von 1 bis 4294967295. Ein neuer Befehl erhält eine höhere ID.
Bei einem Timeout kann das GUI den Befehl mit derselben ID wiederholen.
Der Worker speichert die letzte Antwort und ignoriert kleinere IDs.

Erfolg wird mit `KMG1 <id> OK` bestätigt. `KMG1 <id> ERR` wird bei
Fehlern von einem LF-Byte und UTF-8-Fehlertext gefolgt.

| Befehl | Argumente | Wirkung |
| --- | --- | --- |
| `ENABLE` | `rxPcm session mode [txPcm]` | Empfang starten und optional den PCM-Zielport für Sendungen konfigurieren. Die verwendeten PCM-Ports liegen zwischen 1 und 65535 und unterscheiden sich voneinander und von beiden GUI-Ports. Der optionale Wert 0 wählt reinen Empfang. Die Sitzung ist eine vorzeichenlose 32-Bit-Zahl ungleich null. RX-Modus 0 steht für Automatisch, 1 für MSK und 2 für 4L-FSK. |
| `RX_MODE` | `mode` | RX-Modulation im laufenden Empfang ändern. `0` steht für Automatisch, `1` für MSK und `2` für 4L-FSK. Ein Bild in einer ausgeschlossenen Modulation wird als unterbrochen abgeschlossen. |
| `TX_START` | `[txMode] callsign`, LF, UTF-8-Dateipfad | Bild mit NORM-Codierung senden. TX-Modus 1 steht für MSK und 2 für 4L-FSK. Wird der TX-Modus weggelassen, sendet der Worker wie bisher in MSK. Die RX-Einstellung ist davon unabhängig. `OK` bestätigt die Annahme. Fehler bei der Vorbereitung folgen als Statusereignis. |
| `TX_STOP` | | Laufende Sendung oder Vorbereitung beenden. |
| `DISABLE` | | Eine Sendung stoppen, ein offenes Empfangsbild abschließen und den PCM-Eingang freigeben. Der Steuerport bleibt bis zum Zerstören der Instanz erreichbar. |

Das Rufzeichen enthält 1 bis 510 sichtbare ASCII-Zeichen außer `>`.
Der Dateipfad reicht ab dem ersten LF bis zum Ende des Datagramms.
Er darf Leerzeichen enthalten. Ein Beispiel für einen Sendestart in 4L-FSK nach
`ENABLE` mit PCM-Sendeziel.

```text
KMG1 2 TX_START 2 DL0TEST
/home/user/Bilder/KG-STV Test.png
```

Im Statusformat `KME1` folgen auf die vier ASCII-Bytes ein Ereignisbyte,
die Sitzungsnummer und der Wert als vorzeichenlose 32-Bit-Zahlen in
Little Endian. Optional folgt UTF-8-Text. KG-STV meldet Ereignis 1
(bereit), 2 (Workerfehler), 4 (Sendestart), 5 (Sendeende), 6 (Abbruch)
und 7 (Sendefehler). Die Wiedergabemarkierungen 4, 5 und 6 gehen aus
demselben Socket wie bis zu 120 PCM-Samples je 10 ms an libKMaudio.
Der UDP-Sender nutzt bei MSK und 4L-FSK 93 % der PCM-Vollaussteuerung.
Das entspricht rund 3,1 dB mehr als bei 65 % und lässt Reserve für Spitzen
beim Resampling. Der WAV-Export verwendet 65 % Spitzenpegel.
Der Empfang läuft während einer Sendung weiter.

### PCM und Bilddatagramme

| Strom | Standardport | Format |
| --- | --- | --- |
| Audioeingang | `127.0.0.1:47120` | 12.000 Samples/s, Mono, 16-Bit-PCM, signed Little Endian, ohne Header |
| Bildausgang | `127.0.0.1:47125` | Datagramme mit Bild-ID, Typ, Status und optional einer RGB-Kachel |

Der Audioeingang akzeptiert pro Paket 1 bis 600 Samples. libKMaudio sendet standardmäßig 120 Samples pro Paket. In den Bilddatagrammen stehen Mehrbytezahlen in Netzwerk-Bytefolge. `decodeImagePacket()` prüft Format, Größe und Koordinaten anhand der empfangenen Bytes.

| Byte | Inhalt |
| --- | --- |
| 0–3 | ASCII-Kennung `KGST` |
| 4 | Formatversion `1` |
| 5 | Typ `1` Begin, `2` Tile, `3` End |
| 6 | Nutzdatenmodus `1` MSK, `2` 4L-FSK |
| 7 | Bit 0 Faltungscode, Bit 1 Abbruch, Bit 2 Unterbrechung, Bit 3 Wiederholungskachel |
| 8–11 | Bild-ID, innerhalb einer Decoderinstanz fortlaufend |
| 12–13 | Kachelspalte 0–19 und Kachelzeile 0–14. Bei Begin und End jeweils 0 |
| 14–15 | Zahl eindeutig dekodierter Kachelpositionen |
| 16–783 | Nur bei Tile. 16 Zeilen von je 16 RGB888-Pixeln, je Pixel R, G, B |

Begin wird vor der ersten gültigen Kachel gesendet, auch wenn der Funkempfang mitten im Bild einsetzt. End folgt bei KG-STV-Ende, Abbruch, Wechsel der erkannten Station, zehn Sekunden ohne weitere gültige Bildkachel oder beim Deaktivieren. Das Hauptprogramm sollte eigene Kachelpositionen mitzählen, da der Zähler im Header den Stand des Decoders vor der lokalen UDP-Übertragung angibt. Mehrfach empfangene Kacheln können an derselben Position überschrieben werden. Empfangene Reparaturkacheln einer zuordenbaren Station werden mit derselben Bild-ID weitergeleitet.

## Qt-Test und Referenzaufnahmen

In `kmkgstv-test` den Audioeingang und die Modulation wählen und **Start** anklicken. Die Testanwendung startet den KG-STV-Empfänger und die Aufnahme über libKMaudio. Jede eintreffende Kachel erscheint an ihrer Bildposition. Fehlende Kacheln bleiben schwarz. **Stopp** gibt die Soundkarte und den Aufnahmeport wieder frei.

Der Audio-Wasserfall zeigt 500 bis 2.500 Hz und rund sechs Sekunden Verlauf. Die neueste Zeile liegt oben. Zum Abstimmen im SSB-Empfänger die Signalmitte auf die gelbe **1.500-Hz-Marke** legen. Die äußeren Solltöne sind bei **1.200 und 1.800 Hz** markiert. Die Testanwendung zeigt den PCM-Strom von libKMaudio und leitet dieselben Datagramme an den Decoder weiter.

Der Build prüft mit CTest den UDP-Parser sowie Start, Stopp und Portübergabe. Für den Empfangstest mit sechs per SHA-256 geprüften Originalreferenzen aus dem öffentlichen Archiv steht ein separates Skript bereit.

```bash
./scripts/verify-recordings.sh
```

Das Skript aktiviert den Worker über den festen UDP-Steuerport und speist die Aufnahmen als dieselben UDP-PCM-Datagramme ein, die libKMaudio liefert. Es prüft die erste Kachel vor dem Übertragungsende, Begin/End, alle 300 Koordinaten und bei den fünf Aufnahmen mit verlustfreier Referenz die RGB-Werte. Die Tests verwenden Dateiaudio über Loopback. Die Empfangsqualität an einem Funkgerät hängt unter anderem von Abstimmung, Signalqualität und Audiotakt ab.

## Protokollquellen

Der lokale Entwurf `KG-STV_protocol_description_darft_v1a.pdf` von Baris Dinç bestätigt insbesondere Rahmenstruktur, Headerfelder, Whitening und CRC. Für die im Entwurf noch offenen Punkte zur Bildquantisierung und 4L-FSK nutzt die C++-Implementierung die anhand der Referenzaufnahmen überprüften Verfahren von Open KG-STV. Die Empfangsalgorithmen sind aus dem MIT-lizenzierten Repository portiert. Die Standard-JPEG-Tabellen entsprechen ITU-T T.81, Anhang K.

- [Open KG-STV, Stand des Ports](https://github.com/DH5DAX/open-kgstv/tree/2352664ec5f54e44124c46ceeff80de2e4335d3b)
- [Spezifikation mit späteren Messergebnissen](https://github.com/g0orx/multiplatform-KGSTV/blob/main/docs/protocol_spec.md)
- [Audio- und Bildreferenzen](https://github.com/barisdinc/multiplatform-KGSTV/tree/main/research/sampleaudio)
