# libKMwaterfalltext

Das lwkit-Modul erzeugt aus Text ein Mehrtonsignal, das im Wasserfall als
Schrift sichtbar wird. Ein eigener Thread verarbeitet UDP-Befehle von KMdigi
und sendet das Audio per UDP an libKMaudio. Auf der C++-Schnittstelle liegen
Start und Stopp des Threads.

## Bauen und einbinden

Aus dem Verzeichnis `wftext` mit CMake ab Version 3.20 und einem C++17-Compiler
bauen und installieren. Der Build verwendet die Protokollheader aus den
Nachbarverzeichnissen `audio` und `common` sowie die UDP-Implementierung aus
`sstv/src`. Die Bibliothek wird ohne Qt, LiquidDSP und ohne Verlinkung mit
einem anderen lwkit-Modul gebaut.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --config Release --prefix ./dist
```

Im aufrufenden Projekt `CMAKE_PREFIX_PATH` auf den Installationspfad setzen.

```cmake
find_package(KMwaterfalltext 1 CONFIG REQUIRED)
target_link_libraries(meine_anwendung PRIVATE KMwaterfalltext::KMwaterfalltext)
```

```cpp
#include <KMwaterfalltext/KMwaterfalltext.hpp>

// Zuerst den UDP-Socket von KMdigi an 127.0.0.1:47131 binden.
kmwaterfalltext::WaterfallTextInterface waterfallText;
waterfallText.startUdpControl();

// Danach alle Befehle vom gebundenen Socket aus per UDP senden.
// stop() und der Destruktor beenden den Thread und geben Port 47130 frei.
```

`startUdpControl()` kehrt erst zurück, wenn der Thread seinen Steuerport
gebunden hat, und meldet Bindefehler als C++-Ausnahme. Die Lebenszyklusmethoden
gehören auf denselben Aufruferthread. Nach `stop()` kann dieselbe Instanz
neu gestartet werden.

## UDP-Schnittstelle für KMdigi

Alle Verbindungen verwenden IPv4-Loopback `127.0.0.1`.

| UDP-Zielport | Richtung | Inhalt |
| --- | --- | --- |
| `47130` | KMdigi → libKMwaterfalltext | Befehle, Einstellungen und Sendetext |
| `47131` | libKMwaterfalltext → KMdigi | Befehlsantworten und Status |
| `47121` (üblich) | libKMwaterfalltext → libKMaudio | Sende-PCM und Wiedergabemarkierungen |

KMdigi sendet von seinem gebundenen Port `47131` und prüft bei Antworten und
Status den Absender `127.0.0.1:47130`. Pro Datagramm gibt es genau eine Nachricht.
Ein Befehl umfasst höchstens 512 Byte. Sein ASCII-Header hat die Form
`KMW1 <id> <BEFEHL> [Argumente]`, mit einzelnen Leerzeichen und ohne
abschließenden Zeilenumbruch. Nur `TX_START` enthält nach dem Header ein
LF-Byte und unmittelbar danach den Sendetext.

Die Befehls-ID ist eine Dezimalzahl von `1` bis `4294967295`, ohne führende
Nullen schreiben. KMdigi wartet je Befehl auf `KMW1 <id> OK` oder auf
`KMW1 <id> ERR` mit einem LF-Byte und einer UTF-8-Fehlermeldung.
Bei einem Timeout kann KMdigi denselben Befehl mit derselben ID erneut
senden. Der Thread hält die letzte Antwort vor, führt deren Befehl bei
Wiederholung nicht erneut aus und ignoriert kleinere IDs. Die Nummerierung
läuft über `DISABLE` und `ENABLE` hinweg weiter und beginnt bei einem
Neustart des Threads erneut. Statusereignisse werden separat und jeweils
einmal gesendet.

| Befehl | Argumente | Wirkung |
| --- | --- | --- |
| `ENABLE` | `txPcm session` | Aktiviert das Modul und setzt die Standardwerte für Rasterdauer und Pegel. `txPcm` ist der UDP-Wiedergabeport von libKMaudio (`1` bis `65535`, außer `47130` und `47131`). `session` ist die Wiedergabesitzung (`1` bis `4294967295`). Zum Wechseln zuerst `DISABLE` senden. |
| `CONFIG` | `rowMs level` | Setzt die Dauer je Rasterzeile auf `100` bis `400` ms in 20-ms-Schritten und den PCM-Spitzenpegel auf `0` bis `100` Prozent. Standardwerte sind `100 100`. Die Einstellung gilt für den nächsten Sendestart. |
| `TX_START` | LF und Sendetext | Beginnt eine Sendung. Das Modul muss aktiviert sein. Solange eine Sendung läuft, wird ein weiterer Start mit `ERR` beantwortet. |
| `TX_STOP` | | Bricht die laufende Sendung ab. Im Leerlauf wird der Befehl mit `OK` bestätigt. Das Modul bleibt aktiviert. |
| `DISABLE` | | Bricht eine laufende Sendung ab, gibt den PCM-Sendesocket frei und deaktiviert das Modul. Der Steuerport bleibt erreichbar. |

Der Sendetext umfasst 1 bis 24 ASCII-Bytes. Erlaubt sind `A–Z`, `a–z`,
`0–9`, das Leerzeichen sowie `/`, `-`, `_`, `.`, `?` und `+`.
Kleinbuchstaben werden als Großbuchstaben gesendet. Leerzeichen am Anfang
und Ende werden nach der Längenprüfung entfernt, innere Leerzeichen bleiben
erhalten. Reine Leerzeichen und Zeichen außerhalb des Zeichensatzes ergeben
`ERR`. Das Datagramm endet mit dem letzten Textbyte.

### Beispiel einer Sendung

Bei laufendem libKMaudio zuerst mit `KMA1 <audioId> MODE 42 1` die
Wiedergabesitzung auf `42` und die Spektrumanzeige auf Schmalband stellen.
Alternativ lässt sich `42` schon als `modemSession` in `KMA1 START`
übergeben. Die Antwort von libKMaudio abwarten. Danach an Port `47130`
jeweils ein UDP-Datagramm senden und auf das zugehörige `OK` warten.

1. `KMW1 1 ENABLE 47121 42`
2. `KMW1 2 CONFIG 120 75`
3. Das folgende Datagramm mit genau einem LF zwischen Header und Text.

   ```text
   KMW1 3 TX_START
   DJ0ABR TEST
   ```

Danach endet die Sendung automatisch. `KMW1 4 TX_STOP` bricht sie bei Bedarf
vorher ab. Vor dem Wechsel zu einem anderen Modul kann KMdigi
`KMW1 5 DISABLE` senden und anschließend die Wiedergabesitzung in
libKMaudio umstellen.

### Status an KMdigi

Asynchroner Status verwendet das gemeinsame Binärformat `KME1` aus
`lwkit/ModuleEvent.hpp`. Nach dem 13-Byte-Header kann UTF-8-Text folgen.

| Byteoffset | Inhalt |
| --- | --- |
| `0–3` | ASCII `KME1` |
| `4` | Ereignisnummer |
| `5–8` | Sitzung aus `ENABLE`, unsigned 32 Bit Little Endian |
| `9–12` | Wert, unsigned 32 Bit Little Endian, hier immer `0` |
| ab `13` | Optionaler UTF-8-Fehlertext |

| Ereignisnummer | Bedeutung |
| --- | --- |
| `1` | Das Modul ist aktiviert und bereit. |
| `2` | Der UDP-Thread wurde wegen eines Laufzeitfehlers beendet. Die Sitzung ist `0`, falls das Modul gerade deaktiviert war. |
| `4` | Die Ausgabe beginnt. |
| `5` | Alle PCM-Pakete einschließlich der Schlusspause wurden gesendet. |
| `6` | Eine laufende Sendung wurde abgebrochen. |

`OK` bei `TX_START` bestätigt die Annahme. Ein reguläres Ende folgt als
Ereignis `5`. Bereits in libKMaudio gepuffertes PCM kann nach dem Sendeende
oder Abbruch noch kurz wiedergegeben werden.

### PCM an libKMaudio

Es werden alle 10 ms 120 Samples (240 Byte) mit 12.000 Samples/s, mono,
signed 16 Bit Little Endian, ohne PCM-Header gesendet. Die `KME1`-Markierungen
`4`, `5` und `6` gehen jeweils ohne Zusatztext aus demselben UDP-Socket
wie das PCM an den Wiedergabeport. libKMaudio ordnet Sendemarkierungen
und PCM anhand von Sitzung und Quellport einander zu. Die Sitzung muss
bei aktivierter Sitzungsprüfung zur `modemSession` in libKMaudio passen.

Ein Punktmarker aus fünf aktiven Rasterzeilen und einer Leerzeile bildet
den Vorlauf. Danach folgen sieben Rasterzeilen pro Zeichen, eine Leerzeile
zwischen zwei Zeichen und am Ende 300 ms Stille. In jeder Rasterzeile
liegen die Töne zwischen 525 und 2475 Hz. Die Spalten des 7×9-Zeichensatzes
werden nacheinander gesendet. Die Oberkante der Schrift liegt am
niederfrequenten Ende. Der Pegel in `CONFIG` wirkt auf die erzeugten
PCM-Samples, der Wiedergabepegel von libKMaudio zusätzlich auf die Ausgabe.

## Herkunft und Lizenz

Der Zeichensatz und der Senderkern wurden aus `hs-stv` übernommen
(Revision `412d431c12a95ce4d8a1a273668aa7e11b6c5fef`, Dateien
`src/core/waterfall_font.inc` und `src/core/waterfall_text.cpp`).
Raster, Tonkämme und Phasenverteilung gehen auf DJ0ABRs QO100_TRX2 zurück
(Revision `7af11b830ba83b7d497a89ca3f1492008b212cd9`).
Für lwkit wurde der Kern auf 12-kHz-PCM und zeitgesteuerte UDP-Ausgabe
angepasst. Das Modul steht unter GPL-3.0-or-later.
