# libKMaudio

libKMaudio stellt Mikrofon und Lautsprecher als zwei lokale UDP-Endpunkte bereit. Die Bibliothek arbeitet in einem eigenen Thread. LiquidDSP wandelt die Abtastrate jeder Richtung unabhängig zwischen der von der Soundkarte ausgehandelten Rate und 12.000 Samples/s um. Die Audioschnittstelle und die UDP-Nutzdaten sind mono. miniaudio übernimmt die Geräteanbindung, unter Linux unter anderem über PulseAudio bzw. PipeWire mit PulseAudio-Schnittstelle oder ALSA und unter Windows über WASAPI.

## Linux

Auf Debian, Ubuntu und Linux Mint im Projektverzeichnis ausführen:

```bash
./scripts/install-deps-linux.sh
./scripts/build-linux.sh
./dist/linux/bin/kmaudio-loopback
```

Der Build installiert `libKMaudio.so` mit den versionierten Symlinks, die Header und das CMake-Paket unter `dist/linux`. Für einen Build ohne Qt kann man `-DKMAUDIO_BUILD_GUI=OFF` an das Build-Skript übergeben. Der GUI-Build akzeptiert Qt 6 und Qt 5.15.

## Windows (x64)

1. [MSYS2 installieren](https://www.msys2.org/#installation) und **MSYS2 UCRT64** öffnen.
2. `pacman -Syu` ausführen. Falls MSYS2 einen Neustart der Shell verlangt, die UCRT64-Shell erneut öffnen und den Befehl wiederholen.
3. In der UCRT64-Shell ins Projektverzeichnis wechseln, zum Beispiel mit `cd /c/Projekte/audio`, und Folgendes ausführen:

   ```bash
   bash scripts/install-deps-windows.sh
   bash scripts/build-windows.sh
   ./dist/windows/bin/kmaudio-loopback.exe
   ```

`dist/windows/bin` enthält `libKMaudio.dll`, `dist/windows/lib` die Importbibliothek `libKMaudio.dll.a`. In der UCRT64-Shell sind die Qt- und MinGW-Laufzeit-DLLs über den Suchpfad verfügbar. C++-Programme, die die DLL einbinden, sollten mit derselben MinGW/UCRT64-Toolchain gebaut werden. Zum Start außerhalb der Shell muss das Verzeichnis `ucrt64/bin` der MSYS2-Installation im `PATH` liegen oder die benötigten Laufzeitdateien müssen mit der Anwendung verteilt werden.

Beide Build-Skripte laden standardmäßig den aktuellen LiquidDSP-Stand des GitHub-Branches `master` und bauen ihn aus dem Quellcode in die Bibliothek ein. Für reproduzierbare Builds kann ein bestimmter Commit mit `-DKMAUDIO_LIQUID_REF=<commit>` vorgegeben werden. Die Skripte akzeptieren `KMAUDIO_BUILD_DIR` und `KMAUDIO_INSTALL_DIR` als Umgebungsvariablen für abweichende Verzeichnisse.

## Qt-Loopback

Aufnahme- und Wiedergabegerät auswählen und auf **Start** klicken. Das GUI lauscht am Aufnahmeport und leitet jedes Paket unverändert an den Wiedergabeport weiter. **Stopp** gibt die Geräte und Ports wieder frei. Für den Hörtest empfiehlt sich ein Kopfhörer, damit das Mikrofon das Lautsprechersignal nicht erneut aufnimmt.

## UDP-Protokoll

| Richtung | Verhalten der Bibliothek | Verhalten der Anwendung |
| --- | --- | --- |
| Aufnahme | Sendet an `127.0.0.1:47120` | Bindet den Aufnahmeport und liest Datagramme |
| Wiedergabe | Lauscht an `127.0.0.1:47121` | Sendet PCM an den Wiedergabeport |
| Spektrum | Sendet optional an einen eigenen IPv4-Loopback-Port | Bindet den Spektrum-Port und liest KMSP-Datagramme |

Die PCM-Ports haben einstellbare Standardwerte. Das Audioformat ist **12.000 Samples/s, mono, vorzeichenbehaftetes 16-Bit-PCM in Little-Endian-Reihenfolge**. Ein Audio-Datagramm enthält PCM-Samples ohne Header. Die Aufnahme sendet 120 Samples (240 Byte, 10 ms) pro Datagramm. Die Wiedergabe akzeptiert 1 bis 600 Samples pro Datagramm, empfohlen sind 120 Samples alle 10 ms. Die Wiedergabe puffert zu Beginn etwa 60 ms. Bei leerem Puffer gibt sie Stille aus und füllt den Puffer wieder. Bei dauerhafter Überlast werden weitere Pakete verworfen.

### Steuerung für austauschbare Oberflächen

Das Hauptprogramm bindet zuerst seinen Empfangsport und startet dann eine Instanz von libKMaudio mit `kmaudio::AudioInterface::startUdpControl()`. Der Aufruf wartet, bis der Steuerport gebunden ist. Anschließend empfängt und verarbeitet der Audiothread selbst die UDP-Befehle. Er verarbeitet im selben Thread auch das PCM und berechnet das Spektrum. Er ist auch bei gestopptem PCM erreichbar. Beim Zerstören der Bibliotheksinstanz wird der Thread beendet.

| Richtung | UDP-Ziel | Inhalt |
| --- | --- | --- |
| GUI → Audio | `127.0.0.1:47126` | `KMA1`-Befehle |
| Audio → GUI | `127.0.0.1:47127` | `KMA1`-Antworten, `KME1`-Ereignisse und `KMSP`-Spektrum |
| Audio → Modem | `127.0.0.1:47120` (Standard) | Aufnahme-PCM |
| Modem → Audio | `127.0.0.1:47121` (Standard) | Wiedergabe-PCM und Sitzungsmarkierungen |

Die GUI sendet von ihrem gebundenen Port 47127. Alle Antworten, Ereignisse und FFT-Daten kommen von Port 47126. Die ersten vier Bytes identifizieren die Nachrichtenformate. Jedes Datagramm enthält genau eine Nachricht.

Ein Befehl hat die Form `KMA1 <id> <BEFEHL> [Argumente]`, mit einzelnen ASCII-Leerzeichen und ohne abschließenden Zeilenumbruch. Die ID ist eine dezimale Zahl von 1 bis 4294967295. Die GUI sendet jeweils einen Befehl und wartet auf die passende Antwort. Sie erhöht die ID pro neuem Befehl. Bei einem Timeout kann sie dasselbe Datagramm mit derselben ID erneut senden. Der Dienst hält die letzte Antwort für Wiederholungen vor. Kleinere IDs werden ignoriert.

Erfolg wird mit `KMA1 <id> OK` bestätigt, bei Bedarf gefolgt von LF und UTF-8-Nutzdaten. Ein Fehler besteht aus `KMA1 <id> ERR`, gefolgt von LF und dem Fehlertext. Ein Befehl ist höchstens 512 Byte, eine Antwort höchstens 32768 Byte groß.

| Befehl | Argumente | Wirkung und Antwortdaten |
| --- | --- | --- |
| `DEVICES` | | Im Stoppzustand Geräte auflisten. Je Gerät eine LF-terminierte Zeile `C<TAB>ID<TAB>Name` für Aufnahme oder `P<TAB>ID<TAB>Name` für Wiedergabe. Namen sind UTF-8. `%`, Tab, CR und LF werden als `%25`, `%09`, `%0D` und `%0A` kodiert. IDs gelten für die jeweilige Richtung und Prozessinstanz. |
| `CHECK` | `capture playback` | Im Stoppzustand die Gerätekombination prüfen. |
| `START` | `capture playback pcmOut pcmIn audioSession modemSession resolution level [averaging]` | Geräte und PCM-Ports konfigurieren und den Audiothread starten. Die Antwort enthält die neue Spektrumgeneration als Dezimalzahl. `OK` bestätigt, dass die Audiogeräte geöffnet und gestartet sind. |
| `START_FILE` | wie `START`, mit `capture playback` gleich `-1 -1` | Die mit `prepareReplay(path)` geöffnete WAV-Datei abspielen. Die Antwort enthält die neue Spektrumgeneration. |
| `MODE` | `modemSession resolution [averaging]` | Bei laufendem Audio die Wiedergabesitzung und Spektrumanalyse wechseln. Die Antwort enthält die neue Spektrumgeneration als Dezimalzahl. |
| `SPECTRUM` | `resolution [averaging]` | Bei laufendem Audio die Spektrumanalyse neu einstellen. Die Wiedergabesitzung läuft weiter. Die Antwort enthält die neue Spektrumgeneration als Dezimalzahl. |
| `LEVEL` | `percent` | Softwarepegel für Wiedergabe-PCM setzen. |
| `GAIN` | `percent` | Systempegel der laufenden Aufnahme setzen. Das Ergebnis folgt als `KME1`-Ereignis. |
| `STOP` | | Audiothread stoppen, Geräte und PCM-Ports freigeben. Der Bibliotheksthread bleibt am Steuerport erreichbar. |

Geräte-ID `0` wählt den Systemstandard, `-1` deaktiviert eine Richtung. Mindestens eine Richtung muss aktiv sein. Die PCM-Ports liegen zwischen 1 und 65535 und unterscheiden sich voneinander sowie von beiden GUI-Steuerports. `audioSession` muss als vorzeichenlose 32-Bit-Zahl ungleich null sein. `modemSession` ist ebenfalls eine vorzeichenlose 32-Bit-Zahl. `0` aktiviert die eigenständige Wiedergabe ohne Modemmarkierungen. Für `resolution` steht `0` für Standard, `1` für Schmalband und `2` für Wasserfalltext. `averaging` schaltet die Kombination zweier aufeinanderfolgender FFTs ein (`1`) oder aus (`0`). Standardmäßig ist sie bei Standard und Schmalband an und bei Wasserfalltext aus. Der lineare Wiedergabepegel in `START` und `LEVEL` reicht von 0 bis 250.
`GAIN` für den Aufnahmepegel bleibt auf 0 bis 100 begrenzt.

`KME1`-Audioereignisse tragen die `audioSession` aus `START` oder `START_FILE`. Relevante Ereignisnummern sind 1 (bereit), 2 (Fehler, Text), 8 (RX-Systempegel, Wert in Prozent und Gerätename als Text), 9 (Mixerfehler, Text), 10 (Aufnahmefehler, Text) und 11 (WAV-Wiedergabe beendet, bei Fehler mit Text). `KMSP` enthält die aktuelle Spektrumgeneration und wird gesendet, solange Empfangsaudio von einem Gerät oder einer WAV-Datei anliegt.

Beispiel für zwei Befehle nach dem Start des Bibliotheksthreads, mit Standardgeräten und Standardauflösung.

```text
GUI → Audio   KMA1 1 START 0 0 47120 47121 1 0 0 100
Audio → GUI   KMA1 1 OK
              1
GUI → Audio   KMA1 2 STOP
Audio → GUI   KMA1 2 OK
```

### Spektrum

`setSpectrumUdpPort(port)` konfiguriert vor dem Start ein optionales UDP-Ziel. Port 0 deaktiviert die Analyse. Der Audio-Worker verwendet die gleichen 12-kHz-Samples, die er als Aufnahme-PCM sendet. Er gibt die dBFS-Pegel für Standard und Schmalband alle 80 ms aus. Wasserfalltext verwendet ein 64-ms-Hann-Fenster und liefert alle 20 ms eine Zeile. `setSpectrumResolution()` kann während der Aufnahme das Analysefenster zurücksetzen und liefert die Generation für die anschließenden Datagramme.

Ein KMSP-Datagramm der Version 1 enthält eine vollständige Einheit für die Anzeige.

| Byteoffset | Inhalt |
| --- | --- |
| 0–3 | ASCII-Kennung `KMSP` |
| 4 | Version `1` |
| 5 | Auflösung `0` für Standard, `1` für Schmalband, `2` für Wasserfalltext |
| 6–7 | Reserviert, jeweils `0` |
| 8–11 | Generation als vorzeichenlose 32-Bit-Zahl in Little Endian |
| ab 12 | 2049 dBFS-Werte als IEEE-754-Float32 in Little Endian, ab 0 Hz |
| ab 8208 | Optional weitere 4097 Float32-Werte für den Schmalband-Wasserfall nach dem Füllen des Analysefensters |

Die Werte reichen von 0 Hz bis 6 kHz. Bei Standard und Wasserfalltext dient derselbe Satz Werte auch als Wasserfallzeile. In C++ dekodiert `decodeSpectrumDatagram()` aus `<KMaudio/SpectrumDatagram.hpp>` das Paket.

## In ein C++-Programm einbinden

Im CMake-Projekt:

```cmake
find_package(KMaudio 1.5 CONFIG REQUIRED)
target_link_libraries(meine_anwendung PRIVATE KMaudio::KMaudio)
```

Beim Konfigurieren `-DCMAKE_PREFIX_PATH=/pfad/zum/audio/dist/linux` bzw. den Windows-Installationspfad angeben. Unter Windows liegt die KMaudio-DLL zur Laufzeit neben der Anwendung oder in einem Verzeichnis aus `PATH`.

```cpp
#include <KMaudio/KMaudio.hpp>

kmaudio::AudioInterface audio;
const auto soundkarten = audio.devices();
// soundkarten.capture und soundkarten.playback enthalten Namen und IDs fürs GUI.
audio.setDevices(kmaudio::AudioInterface::defaultDevice,
                 kmaudio::AudioInterface::defaultDevice);
audio.setUdpPorts(47120, 47121);
// Zuerst den UDP-Empfänger der Anwendung an 127.0.0.1:47120 binden.
audio.start();
audio.setTransmitLevel(50); // Aufnahme mit halber Amplitude senden.
// Hier liest und sendet die Anwendung ausschließlich über ihre UDP-Sockets.
audio.stop();
```

Für eine konkrete Soundkarte setzt man die ID aus der jeweiligen Liste ein. Die IDs gelten innerhalb derselben `AudioInterface`-Instanz. Mit `disabledDevice` kann man eine Richtung abschalten. `devices()`, `setDevices()` und `setUdpPorts()` sind im gestoppten Zustand aufrufbar. `start()` wartet auf Geräte und Sockets und meldet Startfehler als C++-Ausnahme. Bei einem späteren Abbruch liefert `isRunning()` den Wert `false` und `lastError()` die Fehlermeldung. Der Destruktor ruft `stop()` automatisch auf.

`setTransmitLevel(int percent)` stellt die Amplitude der gesendeten Aufnahme linear ein. `100` ist der Standardpegel, `50` halbiert die Amplitude und `0` sendet weiterhin UDP-Pakete mit Stille. Die Einstellung kann vor dem Start und während der Aufnahme gesetzt werden und bleibt beim Neustart des Audiothreads erhalten. Werte außerhalb von 0 bis 100 lösen `std::invalid_argument` aus.

`startRecording(path)` schreibt bei laufendem Aufnahmegerät die übertragenen PCM-Samples in eine WAV-Datei. `stopRecording()` schließt die Datei. Im UDP-Steuermodus öffnet `prepareReplay(path)` eine WAV-Datei mit denselben PCM-Parametern für den nächsten `START_FILE`-Befehl. Die Samples werden in Echtzeit an die Empfangsschnittstellen und die Spektrumanalyse weitergegeben. Nach dem Dateiende bleibt die Audiositzung bis `STOP` ohne Eingangssignal aktiv.


`setPlaybackLevel(int percent)` stellt den linearen Wiedergabepegel von 0 bis 250 % ein.
Werte über 100 % werden nach dem Resampling im Gleitkomma-Wiedergabestrom angewandt.
Die 16-Bit-UDP-Samples behalten ihr Format. Verstärkung über 100 % setzt Pegelreserve
im nachfolgenden Audioweg voraus. Bei `setPlaybackEnabled(false)` verwirft der Audio-Worker Wiedergabepakete. `finishPlayback()` übernimmt beim normalen Sendeende noch wartende Datagramme und schließt anschließend den Eingang. Die Wiedergabe ist ab Werk freigegeben.

### Status, Systempegel und Wiedergabemarkierungen

`setStatusUdpPort(port, session)` legt den optionalen Statusport vor dem Start fest. Das Modul meldet Bereitschaft und Laufzeitfehler. Bei aktiver Aufnahme meldet es außerdem den gelesenen RX-Systempegel und Mixerfehler. `setCaptureSystemGain(percent)` übergibt einen Benutzerwert an den Mixer-Worker. Auf Linux benötigt diese Funktion die PulseAudio-Entwicklungsbibliothek beim Build. Unter Windows verwendet sie WASAPI.

`setPlaybackSession(session)` aktiviert die UDP-gesteuerte Wiedergabe für eine Modemsitzung. Das Modem schickt eine Startmarkierung vor dem ersten PCM-Datagramm und eine Ende- oder Abbruchmarkierung nach dem letzten Datagramm. Beide Markierungen und das PCM benutzen denselben Sendesocket und den bestehenden Wiedergabeport. `libKMaudio` nimmt in dieser Betriebsart PCM von der durch die Startmarkierung identifizierten Quelle an. Sitzungsnummer 0 wählt die eigenständige Wiedergabe.

Das gemeinsame Ereignisformat in `<lwkit/ModuleEvent.hpp>` besteht aus einem 13-Byte-Header und optionalem Text. Die ersten vier Bytes sind `KME1`, gefolgt von einem Ereignisbyte und zwei Little-Endian-32-Bit-Zahlen für Sitzungsnummer und Wert. Wiedergabemarkierungen bestehen nur aus dem Header. Durch die ungerade Länge unterscheiden sie sich von 16-Bit-PCM.
