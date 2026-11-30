# KMmmbake

Empfangsmodul für die QO‑100-Multimedia-Bake im Schmalbandtransponder.
Es dekodiert 8APSK mit 2400 Symbolen/s und 7200 bit/s, prüft FEC und CRC
und gibt CW-Skimmer, DX-Cluster und geprüfte Bulletins über UDP aus.

Der Empfänger und die Kanalparser stammen aus HS-STV
(`external/qo100-rx/src/rx_probe.cpp` und `src/receive/`).
Die Streaming-Anpassung verwendet den vorhandenen Pilotdetektor,
Symboltracker und Reed–Solomon-Decoder von `lwkit/hsmodem`.
Bulletins werden im Speicher entpackt und als Klartext ausgegeben.
Für HTML-Bulletins verwendet das Modul libxml2, damit die Konvertierung
auch ohne Qt-GUI-Anwendung funktioniert.

## Bauen und starten

Benötigt werden CMake, ein C++17-Compiler, Qt Core (5 oder 6),
die Entwicklungsdateien für zlib und libxml2 sowie LiquidDSP aus lwkit.

```sh
cmake -S mmbake -B /tmp/kmmmbake-build -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/kmmmbake-build
cmake --install /tmp/kmmmbake-build --prefix /tmp/kmmmbake-install
```

CMake stellt `KMmmbake::KMmmbake` bereit. Der Host bindet den GUI-Port
und startet den Modulthread mit `kmmmbake::MmBakeInterface::start()`.
`stop()` und der Destruktor beenden den Thread und geben die Ports frei.

## UDP-Protokoll

Alle Ports sind auf `127.0.0.1`. Das Modul startet mit geöffnetem
Steuerport und wartet auf `ENABLE`.

| Richtung | Port | Inhalt |
| --- | --- | --- |
| GUI → Modul | Quelle 47136, Ziel 47135 | Steuerbefehle `KMM1` |
| libKMaudio → Modul | Ziel aus `ENABLE`, üblich 47120 | Mono-PCM mit 12 kS/s, S16LE, gewöhnlich 120 Samples pro Datagramm ohne Header |
| Modul → GUI | Quelle 47135, Ziel 47136 | Antworten, Texte, I/Q-Punkte und `KME1`-Ereignisse |

Ein Beispielablauf mit der Sitzung 42 und Standard-Audioport.

```text
KMM1 1 ENABLE 47120 42
KMM1 2 DISABLE
```

Die Antwort lautet jeweils `KMM1 <id> OK` oder
`KMM1 <id> ERR\n<Fehlertext>`. Anfragen verwenden aufsteigende positive
32-Bit-IDs. Die zuletzt beantwortete ID kann bei Paketverlust wiederholt
werden. Die Sitzungsnummer ist eine positive 32-Bit-Zahl und erscheint in
Texten und Ereignissen. Der Decoder meldet `ready` beim Aktivieren und
`failed` bei einem Laufzeitfehler. Sitzungsnummer 0 kennzeichnet einen
Fehler des Steuerthreads. `DISABLE` schließt den PCM-Port.

Ein Datagramm pro CW- oder DX-Meldung. Hinter dem Header und einem LF folgt
der UTF-8-Text ohne NUL-Abschluss.

```text
KMM1 TEXT <session> CW_SKIMMER\n<text>
KMM1 TEXT <session> DX_CLUSTER\n<text>
KMM1 TEXT <session> BULLETIN <id> <teil> <anzahl>\n<textbytes>
```

Bei Bulletins beginnt der Text mit Titel oder Dateiname, gefolgt vom
Inhalt. Die GUI setzt die Teile nach Sitzung und Bulletin-ID zusammen.
Teilnummern beginnen bei 1. Die UTF-8-Bytes werden erst nach dem
Zusammensetzen dekodiert, da eine Teilgrenze innerhalb eines Zeichens liegen
kann. Die maximale Datagrammgröße beträgt 8192 Byte. Jedes Teil
enthält bis zu 8064 Textbytes. Ein vollständiger Bulletin-Text kann bis zu
16 MiB umfassen. Die Anzeige übernimmt ein Bulletin erst mit allen Teilen.

Für die 8APSK-Konstellation sendet der Decoder pro 100 ms PCM ein
`KMMI`-Datagramm. Alle mehrbytigen Felder sind Little Endian.

| Offset | Feld |
| --- | --- |
| 0 | Vier ASCII-Bytes `KMMI` |
| 4 | Sitzungsnummer als unsignierte 32-Bit-Zahl |
| 8 | Synchronisiert (`1`) oder Signalsuche (`0`) |
| 9 | Bis zu 96 Paare `I, Q` als vorzeichenbehaftete 16-Bit-Zahlen, je durch 4096 zu teilen |

Ein Datagramm darf ohne Punkte eintreffen. Synchronisation setzt gültige
FEC-/CRC-Rahmen voraus.

Für den Empfang USB-Audio mit ausreichend breitem Durchlass verwenden.
Die nominellen Audiofrequenzen sind 100 Hz für den Piloten und 1500 Hz
für die 8APSK-Datenmitte. Das Datenband reicht ungefähr von 60 bis 2940 Hz.
Der Decoder sucht den Piloten automatisch im Bereich 20 bis 900 Hz.
