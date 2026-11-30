# KMpskbake

Empfangsmodul für die PSK-Bake im Schmalbandtransponder von QO-100. Es
verwendet den DSP- und FEC-Kern aus HS-STV für BPSK mit 400 Bit/s,
Manchester-Kodierung sowie CRC- und AO-40-FEC-Rahmen. Herkunft und Lizenz
stehen unter [third_party/qo100-psk](third_party/qo100-psk/ORIGIN.md).

```sh
cmake -S pskbake -B /tmp/kmpskbake-build -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/kmpskbake-build
cmake --install /tmp/kmpskbake-build --prefix /tmp/kmpskbake-install
```

CMake stellt das Ziel `KMpskbake::KMpskbake` bereit. Die Anwendung bindet
zunächst ihren Textempfangsport und ruft dann
`kmpskbake::PskBakeInterface::start()` auf. `stop()` oder die Zerstörung
der Instanz beendet den Thread und gibt den Audioport wieder frei.

| Richtung | IPv4-Loopback | Inhalt |
| --- | --- | --- |
| libKMaudio → Decoder | Zielport 47120 | 12 kS/s, Mono, S16LE. 120 Samples pro Datagramm ohne Header. |
| Decoder → GUI | Quellport 47120, Zielport 47134 | Ein Datagramm pro geprüftem Rahmen. Präfix `KMP1 TEXT `, gefolgt von ASCII-Text ohne NUL-Abschluss. |

Der Text beginnt mit einer Zeile mit Prüfergebnis und Audioträger. Danach
folgen die Bakenzeilen mit LF-Zeilenenden. Laufzeitfehler werden auf demselben
GUI-Port als `KME1`-Ereignis vom Typ `failed` mit Sitzung 0 gemeldet.

Der Modulstart braucht keine Konfiguration. `libKMaudio` sendet das
Empfangsaudio an seinen üblichen PCM-Zielport. Der Empfänger wird so
eingestellt, dass die Bake im USB-Audio etwa bei 1500 Hz liegt. Der
Decoder sucht den Träger zwischen etwa 1000 und 2000 Hz. Er prüft das erste
Fenster nach 20 Sekunden Audio und danach alle 10 Sekunden. Überlappende
Fenster unterdrücken Mehrfachmeldungen desselben Rahmens.
