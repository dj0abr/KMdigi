# libKMhsmodem

Bildmodem für **8APSK.6000bps** (2.000 Symbole/s) und **QPSK.4410bps**
(2.205 Symbole/s). Das Modul sendet und empfängt Bilder im HS-Modem-Funkformat
(Dateityp 2). Es übernimmt Modulation, Rahmenkodierung und Pilotnachführung
aus hs-stv. Der Datenkanal liegt nominell bei 1.500 Hz, der Pilot bei 100 Hz.

Ein Worker verarbeitet Steuerbefehle, Empfangs-PCM und den zeitgesteuerten
Sende-PCM-Strom. Der Audioweg entspricht libKMaudio. Das Modul lässt sich ohne
Qt bauen. Anwendung und Audiomodul übernehmen Bildaufbereitung, Soundkarte
und Funkgerätesteuerung.

## Bauen und einbinden

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix dist
```

Der Build benötigt CMake, einen C- und einen C++17-Compiler sowie
`../common/include` aus lwkit. Er lädt LiquidDSP 1.8.3 mit festgelegter
Prüfsumme und linkt es statisch. Für einen Offline-Build können
`KMHSMODEM_LIQUID_INCLUDE_DIR`, `KMHSMODEM_LIQUID_LIBRARY` und
`KMHSMODEM_LIQUID_LICENSE` auf den passenden Header-Ordner,
das statische Archiv und die Lizenz einer vorhandenen LiquidDSP-Installation
zeigen. CTest führt den UDP-Test aus, wenn Python 3 verfügbar ist.

CMake-Verbraucher verwenden `find_package(KMhsmodem 1.4 CONFIG REQUIRED)` und
linken `KMhsmodem::KMhsmodem`. Die Anwendung bindet zuerst ihren UDP-Port.
Bei einem Socket, der mit Port 0 gebunden wurde, übergibt sie den vom
Betriebssystem zugeteilten Port als `guiPort`. Mit
`startUdpControl(guiPort, 0)` wählt das Betriebssystem auch den Steuerport.
Der Aufruf liefert den vom Modul gebundenen Steuerport zurück. Die bisherigen
Aufrufe ohne oder mit einem Argument verwenden Steuerport 47132 und ohne
Argument zusätzlich den GUI-Port 47133.

```cpp
#include <KMhsmodem/KMhsmodem.hpp>

// Die Instanz bleibt während der UDP-Kommunikation am Leben.
kmhsmodem::HsmodemInterface modem;
modem.startUdpControl();
```

Der Aufruf wartet auf den gebundenen Steuerport und meldet Bindefehler als
Exception. `isRunning()` ist während einer aktivierten Sitzung wahr.
`DISABLE` beendet die Sitzung und gibt den Aufnahmeport frei. `stop()`
beendet den Worker und gibt auch den Steuerport frei. Der Destruktor ruft
`stop()` auf. Nach erneutem `startUdpControl()` kann eine neue Befehlsfolge
bei ID 1 beginnen.

## UDP-Schnittstelle

Alle Verbindungen verwenden IPv4-Loopback (`127.0.0.1`).

| Port | Richtung | Inhalt |
| --- | --- | --- |
| Steuerport (Standard 47132) | GUI → HSmodem | Steuerbefehle `KMH1` |
| GUI-Port (Standard 47133) | HSmodem → GUI | Antworten `KMH1`, Status `KME1`, Empfangsbilder `HSM1`, I/Q-Punkte `HSIQ` |
| 47120 (üblich) | KMaudio → HSmodem | Aufnahme-PCM |
| 47121 (üblich) | HSmodem → KMaudio | Sende-PCM und Wiedergabemarkierungen `KME1` |

Das GUI verwendet denselben gebundenen Socket zum Senden und Empfangen.
HSmodem nimmt Befehle nur vom beim Start angegebenen GUI-Port an. Antworten,
Status, Empfangsbilder und I/Q-Punkte kommen vom Steuerport. Die beiden PCM-Ports werden
mit `ENABLE` gesetzt.

### Steuerbefehle

Ein Datagramm enthält `KMH1 <id> <BEFEHL> [Argumente]` mit einzelnen
ASCII-Leerzeichen. Es endet ohne Zeilenumbruch. Die dezimale ID reicht von
1 bis 4294967295 und steigt pro neuem Befehl. Ein Antwort-Datagramm enthält
`KMH1 <id> OK` oder `KMH1 <id> ERR`, gefolgt von einem LF und einer
Fehlermeldung. Bei Timeout kann das GUI die zuletzt gesendete Anfrage mit
derselben ID wiederholen. Das Modul gibt die gespeicherte Antwort zurück
und führt den Befehl einmal aus. Kleinere IDs werden ignoriert.
Asynchrone Status-, Bild- oder I/Q-Datagramme können vor der Antwort eintreffen.

| Befehl | Argumente | Wirkung |
| --- | --- | --- |
| `ENABLE` | `rxPcm txPcm session mode [BLOCKS] [IQ]` | Startet den Empfang. Mit `BLOCKS` sendet das Modul gültige Bildblöcke sofort an das GUI. `IQ` aktiviert zusätzlich I/Q-Datagramme. `rxPcm` liegt in 1–65535. `txPcm` liegt in 1–65535 oder ist 0 für reinen Empfang. Die beiden PCM-Ports müssen sich voneinander, vom Steuerport und vom GUI-Port unterscheiden. Die Sitzungsnummer liegt in 1–4294967295. |
| `RX_MODE` | `mode` | Wechselt den Empfangsmodus und beginnt mit neuer Synchronisation. Eine laufende Sendung behält ihren TX-Modus. |
| `TX_START` | `mode`, LF, UTF-8-Dateipfad | Lädt eine fertige JPEG-Datei mit höchstens 200.000 Bytes und sendet sie. Der Pfad reicht vom LF bis zum Datagrammende und darf Leerzeichen enthalten. `OK` bestätigt die erfolgreiche Vorbereitung. |
| `TX_STOP` | | Bricht eine laufende Sendung ab. Ist keine aktiv, antwortet das Modul mit `OK`. |
| `DISABLE` | | Beendet Empfang, Sendung und noch ausstehende Bilddatagramme und gibt den PCM-Eingang frei. Der Steuerport bleibt erreichbar. |

Modus `8` steht für **8APSK.6000bps**, Modus `4` für **QPSK.4410bps**.
Das GUI wählt RX und TX unabhängig. Eine JPEG-Datei kann vor dem Senden
im GUI skaliert oder komprimiert werden. Im Funkdateinamen werden Sonderzeichen
durch Unterstriche ersetzt, der Name wird auf insgesamt 50 ASCII-Bytes
einschließlich `.jpg` begrenzt.

Beispiel für den Start einer QPSK-Sendung nach `ENABLE 47120 47121 42 4`.

```text
KMH1 2 TX_START 4
/home/kurt/Bilder/HS-STV Test.jpg
```

### Status und Audio

`KME1` verwendet das gemeinsame lwkit-Format aus `lwkit/ModuleEvent.hpp`.
Auf die vier ASCII-Magic-Bytes folgen ein Ereignisbyte, die Sitzungsnummer
und ein Wert von 0 als je vier Bytes in Little Endian. Am Ende kann ein
Fehler- oder Hinweistext folgen.

| Ereignis | Bedeutung |
| --- | --- |
| 1 | Empfangs- und Steuerkonfiguration bereit |
| 2 | Workerfehler, laufende Sitzung beendet |
| 3 | Hinweis, etwa wenn die Bildausgabe überlastet ist |
| 4 | Sende-PCM startet |
| 5 | Sende-PCM vollständig an libKMaudio übergeben |
| 6 | Sendung abgebrochen |
| 7 | Sendefehler nach erfolgreichem `TX_START` |

Beide PCM-Richtungen verwenden **12.000 Samples/s, Mono, signed PCM16 Little
Endian** ohne Header. Der Aufnahmeport verarbeitet 1–600 Samples pro
Datagramm. Der Sender liefert 120 Samples alle 10 ms. Ein fester Gain pro Bild
normiert die gemessene Wellenform samt Pilot auf bis zu 96 % Vollaussteuerung.
Derselbe Socket
sendet an den Wiedergabeport vor dem ersten PCM-Paket den 13-Byte-Marker 4
und nach dem letzten Paket Marker 5. Bei Abbruch oder Sendefehler nach
Marker 4 folgt Marker 6. In libKMaudio die Wiedergabe-Sitzung auf denselben
Wert wie `session` setzen. Status 5 bezeichnet die UDP-Übergabe, der
Wiedergabepuffer der Soundkarte kann zu diesem Zeitpunkt noch Audio enthalten.

### Konstellation

Mit der Option `IQ` in `ENABLE` (ab libKMhsmodem 1.4) sendet der Decoder
pro 100 ms PCM ein Datagramm mit den empfangenen I/Q-Punkten. Ein Datagramm
kann ohne Symbole eintreffen. Synchronisation setzt gültige Funkrahmen voraus.

| Offset | Feld |
| --- | --- |
| 0–3 | ASCII-Magic `HSIQ` |
| 4–7 | Sitzungsnummer aus `ENABLE`, Little Endian |
| 8 | Empfangsmodus `8` für 8APSK oder `4` für QPSK |
| 9 | Synchronisiert (`1`) oder Signalsuche (`0`) |
| ab 10 | Bis zu 96 Paare `I, Q` als vorzeichenbehaftete 16-Bit-Zahlen in Little Endian, je durch 4096 zu teilen |

### Empfangsbilder

Mit `ENABLE … BLOCKS` (ab libKMhsmodem 1.1) sendet das Modul nach einem
gültigen Dateikopf `Begin` und leitet jeden gültigen Funkblock als
`Block` weiter. `End` meldet, ob das JPEG vollständig wurde. Es folgt nach
dem letzten Block, bei einem neuen Bild oder nach einer Empfangsunterbrechung.
Ein unvollständiges Bild kann das GUI aus den zusammenhängenden Bytes ab
Offset 0 als JPEG-Vorschau anzeigen. Empfangene spätere Blöcke bleiben anhand
ihres Offsets zuordenbar. Wenn das Modul bei einer erneuten Aussendung
fehlende Blöcke aus dem Empfangspuffer ergänzen kann, sendet es diese vor
dem vollständigen `End` nach.

Ein `ENABLE` ohne `BLOCKS` behält das bisherige Format bei. Das Modul sendet
ein vollständiges JPEG als `Begin`, `Data` und `End`. Für beide Formate
prüft `kmhsmodem::decodeImagePacket()` aus `KMhsmodem/ImagePacket.hpp`
die Datagramme.

| Byte | Inhalt |
| --- | --- |
| 0–3 | ASCII-Magic `HSM1` |
| 4 | Typ 1 Begin, 2 Data (bisheriges Format), 3 End, 4 Block |
| 5 | Modus 8 oder 4 |
| 6 | Bit 0 zeigt Übereinstimmung von JPEG-CRC16 und Datei-ID. Bit 1 kennzeichnet den Blockmodus. Bit 2 kennzeichnet im Blockmodus ein vollständiges End. Im Blockmodus werden Bit 0 und Bit 2 nur bei End gesetzt. |
| 7 | Reserviert, 0 |
| 8–11 | Sitzungsnummer aus `ENABLE`, Little Endian |
| 12–15 | Bildnummer, 32 Bit Little Endian, innerhalb einer Modulinstanz fortlaufend ab 1 |
| 16–19 | Gesamtlänge des JPEGs in Bytes, 32 Bit Little Endian |
| 20–23 | Byteposition im JPEG, 32 Bit Little Endian. Bei Begin 0, bei End die Gesamtlänge. |
| ab 24 | Begin enthält den ASCII-Dateinamen einschließlich `.jpg` ohne Nullbyte. Data und Block enthalten JPEG-Bytes. End enthält keine Nutzdaten. |

Data beginnt bei Vielfachen von 1.200 und enthält bis zu 1.200 Bytes.
Block beginnt bei 0, 164, 383, 602 usw. Der erste Block enthält maximal
164 Bytes, die folgenden maximal 219 Bytes. Nachfolgende Datagramme sind
über Sitzung, Bildnummer und Offset zuzuordnen. Für ein vollständiges Bild
müssen alle Positionen vorliegen. Bit 0 informiert zusätzlich über die
Konvention, die Datei-CRC als Datei-ID zu verwenden. Jede Gegenstelle kann
auch eine anders gebildete Datei-ID verwenden. Das Modul prüft
Reed-Solomon und Rahmen-CRC vor der Übernahme eines Blocks.

## Herkunft

Die TX- und Bildprotokollquellen wurden aus `/Daten/funk/sat/hs-stv`
(`412d431c12a95ce4d8a1a273668aa7e11b6c5fef`) übernommen. Die dort enthaltenen
RX-Bausteine aus QO100_TRX2 und DJ0ABRs HS-Modem bilden die Grundlage für
den Streaming-Empfänger. Der Reed-Solomon-Decoder verwendet die in hs-stv
enthaltenen Schifra-Header mit ihren Lizenzhinweisen. Die UDP-Socket-Hilfen
stammen aus dem KG-STV-Modul von lwkit. Die Lizenztexte liegen in
`LICENSE` und `third_party/LICENSE-KG-STV`.
